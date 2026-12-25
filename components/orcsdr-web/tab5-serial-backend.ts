// Tab5 over USB serial: status only.
//
// Without the PAIR/AUTH handshake the Tab5 answers status questions and refuses
// tuning (docs/API_SERIAL_CLI.md, "Auth model"), and serial has no live IQ stream.
// So this back end reports frequency, band, signal level and whether the dongle
// is attached, and nothing else. It never pairs, never tunes, never writes a
// setting and never flashes: it only sends the queries in READ_ONLY_QUERIES.
// For IQ from a Tab5, use its rtl_tcp server with the rtltcp back end.

import { spawn, type ChildProcess } from 'node:child_process';
import fs from 'node:fs';

import { blankStatus, type ReceiverBackend, type ReceiverStatus } from './receiver-backend.ts';

export const READ_ONLY_QUERIES = ['RTL_FREQ', 'RTL_STATUS', 'RTL_SIGNAL'] as const;

export interface LineTransport {
  writeLine(line: string): void;
  onLine(listener: (line: string) => void): void;
  close(): void;
}

// Parses `KEY a=1 b="two words"` into { a: '1', b: 'two words' }.
export function parseKeyValues(line: string): Record<string, string> {
  const out: Record<string, string> = {};
  const re = /(\w+)=("([^"]*)"|\S*)/g;
  let m: RegExpExecArray | null;
  while ((m = re.exec(line)) !== null) out[m[1]] = m[3] ?? m[2];
  return out;
}

export function isValidSerialPortName(name: string): boolean {
  return /^COM\d{1,3}$/i.test(name) || /^\/dev\/tty(ACM|USB)\d{1,3}$/.test(name) || /^\/dev\/cu\.[\w.-]+$/.test(name);
}

export class Tab5SerialBackend implements ReceiverBackend {
  readonly kind = 'tab5-serial' as const;
  readonly hasIq = false;
  private transport: LineTransport | null = null;
  private poll: NodeJS.Timeout | null = null;
  private lastAnswerMs = 0;
  private waiters: Array<() => void> = [];
  private st: ReceiverStatus = blankStatus({ manufacturer: 'M5Stack', product: 'Tab5', tuner: 'Tab5 RTL-SDR' });
  band = '';
  signalDbfs: number | null = null;

  private readonly portName: string;
  private readonly openTransport: (port: string) => LineTransport;
  private readonly pollMs: number;

  constructor(portName: string, openTransport: (port: string) => LineTransport = openSerialTransport, pollMs = 2000) {
    this.portName = portName;
    this.openTransport = openTransport;
    this.pollMs = pollMs;
    if (!isValidSerialPortName(portName)) throw new Error(`not a serial port name: '${portName}'`);
  }

  describe(): string {
    return `Tab5 on ${this.portName} (status only)`;
  }

  async start(timeoutMs = 5000): Promise<ReceiverStatus | null> {
    if (this.transport) return this.status();
    this.transport = this.openTransport(this.portName);
    this.transport.onLine((line) => this.onLine(line));
    this.ask();
    this.poll = setInterval(() => this.ask(), this.pollMs);
    this.poll.unref?.();
    return await this.refreshStatus(timeoutMs);
  }

  private ask(): void {
    for (const q of READ_ONLY_QUERIES) this.transport?.writeLine(q);
  }

  onLine(raw: string): void {
    const line = raw.trim();
    const kv = parseKeyValues(line);
    if (line.startsWith('RTL_FREQ_STATUS')) {
      const hz = Number(kv.frequency_hz);
      if (Number.isFinite(hz) && hz > 0) this.st.frequency_hz = hz;
      this.band = kv.band ?? this.band;
    } else if (line.startsWith('RTL_SDR_STATUS')) {
      this.st.present = kv.connected === '1' || kv.connected === 'true';
      this.st.serial = kv.serial ?? this.st.serial;
    } else if (line.startsWith('RTL_SIGNAL_STATUS')) {
      const db = Number(kv.signal_dbfs);
      this.signalDbfs = Number.isFinite(db) ? db : null;
    } else {
      return;
    }
    this.lastAnswerMs = Date.now();
    // The queries go out in order and the Tab5 answers in order: a round is
    // complete with the answer to the last one.
    if (!line.startsWith('RTL_SIGNAL_STATUS')) return;
    const w = this.waiters;
    this.waiters = [];
    for (const f of w) f();
  }

  running(): boolean {
    return this.transport !== null && Date.now() - this.lastAnswerMs < Math.max(10_000, this.pollMs * 3);
  }

  status(): ReceiverStatus | null {
    if (!this.running()) return null;
    return { ...this.st, rtl_tcp: { ...this.st.rtl_tcp } };
  }

  refreshStatus(timeoutMs = 2000): Promise<ReceiverStatus | null> {
    if (!this.transport) return Promise.resolve(null);
    return new Promise((resolve) => {
      const timer = setTimeout(() => resolve(this.status()), timeoutMs);
      this.waiters.push(() => {
        clearTimeout(timer);
        resolve(this.status());
      });
      this.ask();
    });
  }

  // Tuning a Tab5 needs pairing, which this back end never does.
  command(_text: string): void {
    this.st.rtl_tcp.commands_unsupported += 1;
  }

  requestIq(): void {}

  onIq(): () => void {
    return () => {};
  }

  readIq(): Buffer {
    return Buffer.alloc(0);
  }

  stop(): void {
    if (this.poll) clearInterval(this.poll);
    this.poll = null;
    this.transport?.close();
    this.transport = null;
  }
}

// Opens the port without touching DTR/RTS, so the Tab5 is not reset into its
// bootloader. Windows: a PowerShell child with System.IO.Ports (DtrEnable and
// RtsEnable false). Linux/macOS: the tty in raw mode through stty.
export function openSerialTransport(port: string): LineTransport {
  if (!isValidSerialPortName(port)) throw new Error(`not a serial port name: '${port}'`);
  return process.platform === 'win32' ? windowsTransport(port) : posixTransport(port);
}

function splitter(listener: (line: string) => void): (chunk: Buffer | string) => void {
  let pending = '';
  return (chunk) => {
    pending += chunk.toString();
    const lines = pending.split(/\r?\n/);
    pending = lines.pop() ?? '';
    if (pending.length > 64 * 1024) pending = '';
    for (const l of lines) listener(l);
  };
}

function windowsTransport(port: string): LineTransport {
  const script = [
    "$ErrorActionPreference='Stop'",
    `$p=New-Object System.IO.Ports.SerialPort '${port}',115200,'None',8,'One'`,
    '$p.DtrEnable=$false; $p.RtsEnable=$false; $p.NewLine="`n"; $p.ReadTimeout=200; $p.Open()',
    '$task=[Console]::In.ReadLineAsync()',
    'try { while ($true) {',
    '  while ($p.BytesToRead -gt 0) { [Console]::Out.Write($p.ReadExisting()); [Console]::Out.Flush() }',
    '  if ($task.IsCompleted) { $l=$task.Result; if ($l -eq $null) { break }; $p.WriteLine($l); $task=[Console]::In.ReadLineAsync() }',
    '  Start-Sleep -Milliseconds 20',
    '} } finally { $p.Close() }',
  ].join('\n');
  const child: ChildProcess = spawn('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command', script], {
    stdio: ['pipe', 'pipe', 'pipe'],
    windowsHide: true,
  });
  const listeners: Array<(line: string) => void> = [];
  const feed = splitter((l) => listeners.forEach((f) => f(l)));
  child.stdout?.on('data', feed);
  child.on('error', () => {});
  return {
    writeLine: (line) => child.stdin?.write(line.replace(/[\r\n]/g, '') + '\n'),
    onLine: (f) => listeners.push(f),
    close: () => {
      child.stdin?.end();
      child.kill();
    },
  };
}

function posixTransport(port: string): LineTransport {
  // -hupcl: do not drop DTR on close. raw/-echo: bytes as they are.
  const stty = process.platform === 'darwin' ? ['-f', port] : ['-F', port];
  try {
    spawn('stty', [...stty, '115200', 'raw', '-echo', '-hupcl'], { stdio: 'ignore' });
  } catch {
    // stty missing: the tty keeps its current mode.
  }
  const rd = fs.createReadStream(port);
  const wr = fs.createWriteStream(port, { flags: 'r+' });
  const listeners: Array<(line: string) => void> = [];
  rd.on('data', splitter((l) => listeners.forEach((f) => f(l))));
  rd.on('error', () => {});
  wr.on('error', () => {});
  return {
    writeLine: (line) => wr.write(line.replace(/[\r\n]/g, '') + '\n'),
    onLine: (f) => listeners.push(f),
    close: () => {
      rd.destroy();
      wr.destroy();
    },
  };
}
