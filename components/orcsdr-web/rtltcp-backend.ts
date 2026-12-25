// rtl_tcp client back end. Works with any rtl_tcp server: the stock rtl_tcp with a
// dongle on this computer, the Pi's rtl-tcp.service or bridge, or a Tab5.
//
// Protocol (osmocom rtl_tcp): the server sends a 12-byte header ("RTL0", tuner
// type u32 BE, gain count u32 BE), then raw unsigned 8-bit I/Q forever. The client
// sends 5-byte commands: one command byte and a u32 BE parameter.
//
// rtl_tcp reports nothing back, so the status here is what this client last set.
// Receive-only: command 0x0e (bias tee) is never sent; `bias=on` is refused.

import net from 'node:net';

import {
  IqRing,
  PairAligner,
  blankStatus,
  emptyRtlTcp,
  isSupportedRate,
  parseCommand,
  type ReceiverBackend,
  type ReceiverStatus,
} from './receiver-backend.ts';

export const RTLTCP_CMD = {
  frequency: 0x01,
  sampleRate: 0x02,
  gainMode: 0x03,
  gain: 0x04,
  ppm: 0x05,
  agc: 0x08,
} as const;

// Never sent. Listed so the tests can prove it.
export const RTLTCP_BIAS_TEE = 0x0e;

const TUNERS: Record<number, string> = {
  1: 'E4000', 2: 'FC0012', 3: 'FC0013', 4: 'FC2580', 5: 'R820T', 6: 'R828D',
};

export function encodeRtlTcpCommand(cmd: number, param: number): Buffer {
  if (cmd === RTLTCP_BIAS_TEE) throw new Error('bias tee command refused (receive-only)');
  const buf = Buffer.alloc(5);
  buf.writeUInt8(cmd, 0);
  buf.writeUInt32BE(param >>> 0, 1);
  return buf;
}

export interface RtlTcpHeader {
  tunerType: number;
  gainCount: number;
}

export function parseRtlTcpHeader(buf: Buffer): RtlTcpHeader | null {
  if (buf.length < 12) return null;
  if (buf.toString('latin1', 0, 4) !== 'RTL0') throw new Error('not an rtl_tcp server (no RTL0 header)');
  return { tunerType: buf.readUInt32BE(4), gainCount: buf.readUInt32BE(8) };
}

export class RtlTcpBackend implements ReceiverBackend {
  readonly kind = 'rtltcp' as const;
  readonly hasIq = true;
  private socket: net.Socket | null = null;
  private header: Buffer = Buffer.alloc(0);
  private gotHeader = false;
  private readonly aligner = new PairAligner();
  private readonly ring: IqRing;
  private readonly listeners = new Set<(chunk: Buffer) => void>();
  private st: ReceiverStatus;
  private readonly host: string;
  private readonly port: number;

  constructor(host: string, port: number, opts: { iqLimitBytes?: number } = {}) {
    this.host = host;
    this.port = port;
    this.ring = new IqRing(opts.iqLimitBytes ?? 4 * 1024 * 1024);
    this.st = blankStatus({
      manufacturer: 'rtl_tcp',
      product: `${host}:${port}`,
      rtl_tcp: { ...emptyRtlTcp(), state: 'client' },
    });
  }

  describe(): string {
    return `rtl_tcp ${this.host}:${this.port}`;
  }

  start(timeoutMs = 5000): Promise<ReceiverStatus | null> {
    if (this.socket) return Promise.resolve(this.status());
    return new Promise((resolve, reject) => {
      const socket = net.createConnection({ host: this.host, port: this.port });
      socket.setNoDelay(true);
      let settled = false;
      const finish = (err: Error | null) => {
        if (settled) return;
        settled = true;
        clearTimeout(timer);
        if (err) {
          socket.destroy();
          this.socket = null;
          reject(err);
        } else {
          resolve(this.status());
        }
      };
      const timer = setTimeout(() => finish(new Error(`no rtl_tcp header from ${this.describe()}`)), timeoutMs);
      this.socket = socket;
      this.header = Buffer.alloc(0);
      this.gotHeader = false;
      this.aligner.reset();
      socket.on('data', (chunk: Buffer) => {
        try {
          this.onData(chunk);
        } catch (err) {
          this.st.last_error = err instanceof Error ? err.message : String(err);
          finish(err instanceof Error ? err : new Error(String(err)));
          return;
        }
        if (this.gotHeader) finish(null);
      });
      socket.on('error', (err) => {
        this.st.last_error = err.message;
        finish(err);
      });
      socket.on('close', () => {
        if (this.socket === socket) this.socket = null;
        this.st.present = false;
      });
    });
  }

  private onData(chunk: Buffer): void {
    let data = chunk;
    if (!this.gotHeader) {
      this.header = Buffer.concat([this.header, chunk]);
      const parsed = parseRtlTcpHeader(this.header);
      if (!parsed) return;
      this.gotHeader = true;
      this.st.present = true;
      this.st.tuner_type = parsed.tunerType;
      this.st.tuner = TUNERS[parsed.tunerType] ?? `type ${parsed.tunerType}`;
      this.st.gain_count = parsed.gainCount;
      data = this.header.subarray(12);
      this.header = Buffer.alloc(0);
      // Put the receiver in a known state; the server may hold another client's.
      this.send(RTLTCP_CMD.sampleRate, this.st.sample_rate_sps);
      this.send(RTLTCP_CMD.frequency, this.st.frequency_hz);
      this.send(RTLTCP_CMD.gainMode, this.st.gain_manual ? 1 : 0);
      if (this.st.gain_manual) this.send(RTLTCP_CMD.gain, this.st.gain_tenths_db);
    }
    const iq = this.aligner.push(data);
    if (iq.length === 0) return;
    this.st.samples_delivered += iq.length / 2;
    this.ring.push(iq);
    for (const l of this.listeners) l(iq);
  }

  private send(cmd: number, param: number): void {
    if (!this.socket || this.socket.destroyed) return;
    this.socket.write(encodeRtlTcpCommand(cmd, param));
  }

  running(): boolean {
    return this.socket !== null && !this.socket.destroyed && this.gotHeader;
  }

  status(): ReceiverStatus | null {
    if (!this.running()) return null;
    return { ...this.st, rtl_tcp: { ...this.st.rtl_tcp } };
  }

  refreshStatus(): Promise<ReceiverStatus | null> {
    return Promise.resolve(this.status());
  }

  command(text: string): void {
    const c = parseCommand(text);
    if (!c) {
      this.st.rtl_tcp.commands_unsupported += 1;
      return;
    }
    const n = Number(c.value);
    switch (c.key) {
      case 'tune':
        if (Number.isFinite(n) && n > 0 && n < 4_294_967_296) {
          this.st.frequency_hz = Math.round(n);
          this.send(RTLTCP_CMD.frequency, this.st.frequency_hz);
        }
        break;
      case 'rate':
        if (isSupportedRate(n)) {
          this.st.sample_rate_sps = n;
          this.send(RTLTCP_CMD.sampleRate, n);
        } else {
          this.st.last_error = `sample rate ${c.value} is not one the RTL2832U takes`;
        }
        break;
      case 'gain_mode':
        this.st.gain_manual = c.value === 'manual';
        this.send(RTLTCP_CMD.gainMode, this.st.gain_manual ? 1 : 0);
        if (this.st.gain_manual) this.send(RTLTCP_CMD.gain, this.st.gain_tenths_db);
        break;
      case 'gain':
        if (Number.isFinite(n) && n >= 0 && n <= 600) {
          this.st.gain_tenths_db = Math.round(n);
          if (this.st.gain_manual) this.send(RTLTCP_CMD.gain, this.st.gain_tenths_db);
        }
        break;
      case 'ppm':
        if (Number.isInteger(n) && Math.abs(n) <= 1000) {
          this.st.ppm = n;
          this.send(RTLTCP_CMD.ppm, n >>> 0);
        }
        break;
      case 'agc':
        this.st.agc = c.value === 'on';
        this.send(RTLTCP_CMD.agc, this.st.agc ? 1 : 0);
        break;
      case 'bias':
        // Receive-only. Off needs no command (this client never turned it on).
        if (c.value !== 'off') this.st.last_error = 'bias tee refused (receive-only)';
        break;
      default:
        this.st.rtl_tcp.commands_unsupported += 1;
    }
  }

  // rtl_tcp streams without being asked; nothing to request.
  requestIq(): void {}

  onIq(listener: (chunk: Buffer) => void): () => void {
    this.listeners.add(listener);
    return () => {
      this.listeners.delete(listener);
    };
  }

  readIq(maxBytes: number): Buffer {
    return this.ring.read(maxBytes);
  }

  stop(): void {
    this.socket?.destroy();
    this.socket = null;
    this.gotHeader = false;
    this.ring.clear();
  }
}
