// The live receiver behind the web server: the librtlsdr port in ../src, the
// dongle it holds, the IQ it streams, and the rtl_tcp server a client can take it
// over from.
//
// The C++ side owns the socket. This file owns the contract: it starts
// `orcsdr-pi-bridge --bridge-port N`, reads one JSON status line per poll, writes
// the commands the UI sends, and pulls IQ for the spectrum and the audio.
//
// Validated on the Pi 4 with the PI AIO V1 HAT (2026-12-18). One of the back ends
// behind receiver-backend.ts.

import net from 'node:net';
import { spawn, type ChildProcess } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

import type { ReceiverBackend, ReceiverStatus } from './receiver-backend.ts';

export const WEB_ROOT = path.dirname(fileURLToPath(import.meta.url));

// Where the bridge binary is: ORCSDR_PI_BRIDGE, else next to the server (the
// release tarball), else the Pi app's CMake build in a checkout.
export function bridgeBinaryCandidates(root = WEB_ROOT): string[] {
  return [
    path.join(root, 'bin', 'orcsdr-pi-bridge'),
    path.join(root, 'orcsdr-pi-bridge'),
    path.join(root, '..', '..', 'apps', 'orcsdr-pi', 'build', 'orcsdr-pi-bridge'),
  ];
}

export function findBridgeBinary(env: NodeJS.ProcessEnv = process.env, root = WEB_ROOT): string | null {
  if (env.ORCSDR_PI_BRIDGE) return env.ORCSDR_PI_BRIDGE;
  for (const c of bridgeBinaryCandidates(root)) {
    try {
      if (fs.statSync(c).isFile()) return c;
    } catch {
      // next
    }
  }
  return null;
}

export const BRIDGE_BINARY = findBridgeBinary() ?? bridgeBinaryCandidates()[2];
const BRIDGE_PORT_MIN = 47800;
const BRIDGE_PORT_SPAN = 100;

export type BridgeStatus = ReceiverStatus;

// A command is one line of plain text. The literals match the Tab5's
// POST /api/action contract; the key=value forms are the Pi's own, for the
// controls the Tab5 reaches through its serial CLI.
export function encodeBridgeCommand(text: string): string {
  return text.replace(/[\r\n\x00]/g, '') + '\n';
}

export class ReceiverBridge implements ReceiverBackend {
  readonly kind = 'bridge' as const;
  readonly hasIq = true;
  private socket: net.Socket | null = null;
  private child: ChildProcess | null = null;
  private lastStatus: BridgeStatus | null = null;
  private pending = '';
  private iqChunks: Buffer[] = [];
  private iqBytes = 0;
  private readonly iqLimit: number;
  private readonly bridgePort: number;
  private starting: Promise<BridgeStatus | null> | null = null;
  private lastStderr = '';
  private readonly leadingArgs: string[];
  private iqListeners = new Set<(chunk: Buffer) => void>();
  private statusWaiters: Array<(status: BridgeStatus | null) => void> = [];
  private extraArgs: string[] = [];

  // `leadingArgs` go before every flag; the tests run a script as the bridge with it.
  constructor(options: { port?: number; binary?: string; iqLimitBytes?: number; leadingArgs?: string[] } = {}) {
    this.leadingArgs = options.leadingArgs ?? [];
    this.bridgePort = options.port ?? BRIDGE_PORT_MIN + Math.floor(Math.random() * BRIDGE_PORT_SPAN);
    this.iqLimit = options.iqLimitBytes ?? 4 * 1024 * 1024;
    if (options.binary) process.env.ORCSDR_PI_BRIDGE = options.binary;
  }

  running(): boolean {
    return this.socket !== null && !this.socket.destroyed;
  }

  describe(): string {
    return `orcsdr-pi-bridge (${process.env.ORCSDR_PI_BRIDGE ?? BRIDGE_BINARY})`;
  }

  port(): number {
    return this.bridgePort;
  }

  // Starts the bridge and connects to it. Resolves with the first status line, or
  // rejects when the process exits or says nothing in time. Safe to call again
  // after that, or after the bridge went away: it starts a new one.
  start(timeoutMs = 8000): Promise<BridgeStatus | null> {
    if (this.starting) return this.starting;
    if (this.running() && this.lastStatus !== null) return Promise.resolve(this.lastStatus);
    this.starting = this.startOnce(timeoutMs).finally(() => {
      this.starting = null;
    });
    return this.starting;
  }

  private async startOnce(timeoutMs: number): Promise<BridgeStatus> {
    await this.stopChild();
    this.lastStatus = null;
    this.pending = '';
    this.lastStderr = '';
    const binary = process.env.ORCSDR_PI_BRIDGE ?? BRIDGE_BINARY;
    // Extra flags (bridge port, rtl_tcp, device) ride in ORCSDR_PI_BRIDGE_ARGS.
    // Settings the server owns (the rtl_tcp bind) come after, so they win.
    const extraArgs = (process.env.ORCSDR_PI_BRIDGE_ARGS ?? '')
      .split(/\s+/)
      .filter((part) => part.length > 0);
    const child = spawn(binary, [...this.leadingArgs, '--bridge-port', String(this.bridgePort), ...extraArgs, ...this.extraArgs], {
      detached: false,
      stdio: ['pipe', 'ignore', 'pipe'],
    });
    this.child = child;
    // Read stderr always: it says why the bridge gave up, and a full pipe would
    // block the bridge.
    let line = '';
    child.stderr?.setEncoding('utf8');
    child.stderr?.on('data', (text: string) => {
      const lines = (line + text).split('\n');
      line = (lines.pop() ?? '').slice(-1000);
      for (const l of lines.map((s) => s.trim()).filter((s) => s.length > 0)) {
        this.lastStderr = l;
        console.error(`[bridge] ${l}`);
      }
    });
    let gone: Error | null = null;
    const exited = new Promise<Error>((resolve) => {
      child.on('error', (err) => resolve((gone = new Error(`the bridge did not start: ${err.message}`))));
      child.on('exit', (code, signal) => {
        if (this.child === child) {
          this.child = null;
          this.dropSocket();
        }
        // A moment for the last stderr line to arrive.
        setTimeout(() => {
          const why = this.lastStderr ? `: ${this.lastStderr}` : '';
          resolve((gone ??= new Error(`the bridge exited (${signal ?? `code ${code}`})${why}`)));
        }, 50);
      });
    });
    try {
      // The bridge opens the dongle before it listens, so the first tries are
      // refused. Try until it answers, exits, or the time is up.
      const deadline = Date.now() + timeoutMs;
      while (gone === null && Date.now() < deadline) {
        const status = await Promise.race([this.connectOnce(deadline - Date.now()), exited.then(() => null)]);
        if (status !== null && gone === null) return status;
        await Promise.race([delay(250), exited]);
      }
      throw gone ?? new Error(`the bridge did not answer on port ${this.bridgePort}`);
    } catch (err) {
      await this.stopChild();
      throw err;
    }
  }

  // One connection try. Resolves with the bridge's first status line, or null when
  // the connection was refused, closed, or silent.
  private connectOnce(timeoutMs: number): Promise<BridgeStatus | null> {
    return new Promise((resolve) => {
      const socket = net.createConnection({ host: '127.0.0.1', port: this.bridgePort });
      socket.setNoDelay(true);
      const timer = setTimeout(() => socket.destroy(), Math.max(1, timeoutMs));
      socket.on('connect', () => {
        this.socket = socket;
      });
      socket.on('data', (chunk: Buffer) => {
        this.onData(chunk);
        if (this.lastStatus === null) return;
        clearTimeout(timer);
        resolve(this.lastStatus);
      });
      socket.on('error', () => {});  // 'close' follows
      socket.on('close', () => {
        clearTimeout(timer);
        if (this.socket === socket) this.dropSocket();
        resolve(null);
      });
    });
  }

  private dropSocket(): void {
    this.socket?.destroy();
    this.socket = null;
    // Whoever waits for a status learns now that none will come.
    const waiters = this.statusWaiters;
    this.statusWaiters = [];
    for (const waiter of waiters) waiter(null);
  }

  // Ends the bridge and waits for it, so the dongle and the port are free again.
  private async stopChild(): Promise<void> {
    const child = this.child;
    this.stop();
    if (!child || child.pid === undefined || child.exitCode !== null || child.signalCode !== null) return;
    const ended = new Promise<void>((resolve) => child.once('exit', () => resolve()));
    if (await Promise.race([ended.then(() => true), delay(3000).then(() => false)])) return;
    child.kill('SIGKILL');
    await Promise.race([ended, delay(1000)]);
  }

  private onData(chunk: Buffer): void {
    const text = chunk.toString('utf8');
    this.pending += text;
    if (!/[\n\x00]/.test(text) && this.pending.length <= 8 * 1024 * 1024) return;  // the middle of a long line
    // The bridge's write_line ends a line with the string's NUL, not a newline
    // (status::json adds its own newline; an IQ line has only the NUL). Treat
    // either as the end of a line, or an IQ line swallows the status after it.
    const lines = this.pending.split(/[\n\x00]/);
    this.pending = lines.pop() ?? '';
    for (const line of lines) this.onLine(line);
    // An IQ line can be a few hundred KiB of base64 while a recording pulls; only
    // a runaway line with no newline at all is cut.
    if (this.pending.length > 8 * 1024 * 1024) this.pending = '';
  }

  private onLine(line: string): void {
    // The bridge's write_line appends a newline after the payload, and
    // status::json already ends with one, so status lines can arrive framed
    // with a NUL and a doubled newline. Trim the framing, not the text.
    const text = line.replace(/[\x00\r\n]/g, '').trim();
    if (text.length === 0) return;
    if (text.startsWith('IQ ')) {
      const base64 = text.slice(3);
      if (!/^[A-Za-z0-9+/=]+$/.test(base64)) return;
      const buf = Buffer.from(base64, 'base64');
      for (const listener of this.iqListeners) listener(buf);
      this.iqChunks.push(buf);
      this.iqBytes += buf.length;
      while (this.iqBytes > this.iqLimit && this.iqChunks.length > 1) {
        this.iqBytes -= this.iqChunks[0].length;
        this.iqChunks.shift();
      }
      return;
    }
    if (!text.startsWith('{')) return;
    try {
      this.lastStatus = JSON.parse(text) as BridgeStatus;
      const waiters = this.statusWaiters;
      this.statusWaiters = [];
      for (const waiter of waiters) waiter(this.lastStatus);
    } catch {
      // A line that is not JSON is a protocol error; keep the last good status.
    }
  }

  // The last status line the bridge sent.
  status(): BridgeStatus | null {
    return this.lastStatus;
  }

  // Asks for a fresh status line and resolves with it (null on timeout or with
  // no bridge).
  refreshStatus(timeoutMs = 2000): Promise<BridgeStatus | null> {
    if (!this.running()) return Promise.resolve(null);
    return new Promise((resolve) => {
      let done = false;
      const finish = (status: BridgeStatus | null) => {
        if (done) return;
        done = true;
        clearTimeout(timer);
        resolve(status);
      };
      const timer = setTimeout(() => {
        this.statusWaiters = this.statusWaiters.filter((w) => w !== finish);
        finish(null);
      }, timeoutMs);
      this.statusWaiters.push(finish);
      this.command('STATUS?');
    });
  }

  // Asks the bridge for up to maxBytes of IQ; it arrives on the IQ listeners and
  // in the readIq() buffer.
  requestIq(maxBytes: number): void {
    this.command(`IQ? ${Math.max(1, Math.floor(maxBytes))}`);
  }

  // Every IQ chunk as it arrives, before readIq() can drain it.
  onIq(listener: (chunk: Buffer) => void): () => void {
    this.iqListeners.add(listener);
    return () => {
      this.iqListeners.delete(listener);
    };
  }

  // Stops the bridge (releasing the dongle) and starts it again with new
  // server-owned flags.
  async restart(extraArgs: string[], timeoutMs = 8000): Promise<BridgeStatus | null> {
    this.extraArgs = [...extraArgs];
    while (this.starting) await this.starting.catch(() => null);
    this.stop();
    return await this.start(timeoutMs);
  }

  setExtraArgs(extraArgs: string[]): void {
    this.extraArgs = [...extraArgs];
  }

  command(text: string): void {
    if (this.socket === null || this.socket.destroyed) return;
    const line = encodeBridgeCommand(text);
    // Receive-only: the console never turns the bias tee on. The one bias command
    // that passes is the exact word for off; anything else could be read as on.
    if (/^\s*bias/i.test(line) && line !== 'bias=off\n') return;
    this.socket.write(line);
  }

  // IQ the bridge has delivered since the last call, capped at `maxBytes`.
  readIq(maxBytes: number): Buffer {
    const out = Buffer.concat(this.iqChunks);
    this.iqChunks = [];
    this.iqBytes = 0;
    return out.length > maxBytes ? out.subarray(0, maxBytes) : out;
  }

  stop(): void {
    this.dropSocket();
    this.child?.kill();
    this.child = null;
  }
}

function delay(ms: number): Promise<void> {
  return new Promise((resolve) => setTimeout(resolve, ms));
}
