// One receiver interface for the web console, with a back end per kind of radio:
//
//   bridge       the C++ orcsdr-pi-bridge on a Pi (or any Linux box with librtlsdr)
//   rtltcp       an rtl_tcp server: a dongle on this PC (stock rtl_tcp), a Pi, a Tab5
//   tab5-serial  a Tab5 over USB serial, status only (no IQ, no tuning, never flashes)
//   sim          simulated IQ, so the console and the recorder run with no hardware
//
// The dashboards and the recorder use this interface only. Commands are the
// bridge's own key=value lines (tune=, rate=, gain=, gain_mode=, ppm=, agc=);
// each back end maps them onto its radio or ignores what it cannot do.
// Receive-only everywhere: `bias=on` is refused by every back end.

export type ReceiverKind = 'bridge' | 'rtltcp' | 'tab5-serial' | 'sim';

export interface ReceiverStatus {
  present: boolean;
  product: string;
  manufacturer: string;
  serial: string;
  tuner: string;
  tuner_type: number;
  gain_count: number;
  frequency_hz: number;
  sample_rate_sps: number;
  ppm: number;
  gain_tenths_db: number;
  gain_manual: boolean;
  agc: boolean;
  bias_tee: boolean;
  rtl_tcp: {
    enabled: boolean;
    bind: string;
    port: number;
    state: string;
    client_active: boolean;
    clients_accepted: number;
    clients_refused: number;
    commands_unsupported: number;
    bytes_sent: number;
    iq_overrun_bytes: number;
  };
  samples_delivered: number;
  last_error: string;
}

export interface ReceiverBackend {
  readonly kind: ReceiverKind;
  // Whether this back end can deliver IQ (the recorder and live spectrum need it).
  readonly hasIq: boolean;
  // A short human description: "rtl_tcp 192.168.1.218:1234", "Tab5 on COM5".
  describe(): string;
  start(timeoutMs?: number): Promise<ReceiverStatus | null>;
  running(): boolean;
  status(): ReceiverStatus | null;
  refreshStatus(timeoutMs?: number): Promise<ReceiverStatus | null>;
  command(text: string): void;
  requestIq(maxBytes: number): void;
  onIq(listener: (chunk: Buffer) => void): () => void;
  readIq(maxBytes: number): Buffer;
  stop(): void;
}

export function emptyRtlTcp(): ReceiverStatus['rtl_tcp'] {
  return {
    enabled: false, bind: '', port: 0, state: 'n/a', client_active: false, clients_accepted: 0,
    clients_refused: 0, commands_unsupported: 0, bytes_sent: 0, iq_overrun_bytes: 0,
  };
}

export function blankStatus(patch: Partial<ReceiverStatus> = {}): ReceiverStatus {
  return {
    present: false, product: '', manufacturer: '', serial: '', tuner: '', tuner_type: 0, gain_count: 0,
    frequency_hz: 100_000_000, sample_rate_sps: 2_048_000, ppm: 0, gain_tenths_db: 0, gain_manual: false,
    agc: false, bias_tee: false, rtl_tcp: emptyRtlTcp(), samples_delivered: 0, last_error: '',
    ...patch,
  };
}

export interface ParsedCommand {
  key: 'tune' | 'rate' | 'gain' | 'gain_mode' | 'ppm' | 'agc' | 'bias' | 'rtl_tcp';
  value: string;
}

// Parses one of the bridge's key=value commands; null for anything else (the
// Tab5 action literals, which only the bridge understands).
export function parseCommand(text: string): ParsedCommand | null {
  const m = /^\s*(tune|rate|gain|gain_mode|ppm|agc|bias|rtl_tcp)\s*=\s*(\S+)\s*$/.exec(text);
  if (!m) return null;
  return { key: m[1] as ParsedCommand['key'], value: m[2] };
}

// The sample rates librtlsdr takes: 225,001 to 300,000 and 900,001 to 3,200,000.
// It refuses the gap between them, and a server that stays silent about the refusal
// would leave this side believing the wrong rate.
export function isSupportedRate(sps: number): boolean {
  return Number.isInteger(sps) && ((sps > 225_000 && sps <= 300_000) || (sps > 900_000 && sps <= 3_200_000));
}

// The radio commands a page may send, in the bridge's own spelling; null for
// anything else, so nothing from the network reaches the bridge's line protocol
// unchecked. The rtl_tcp server has its own route, and the bias tee is not here.
export function radioCommand(text: string): string | null {
  const c = /^(tune|rate|gain|ppm)=(-?\d{1,10})$/.exec(text);
  if (c) {
    const n = Number(c[2]);
    const ok = c[1] === 'tune' ? n >= 24_000 && n <= 1_766_000_000
      : c[1] === 'rate' ? isSupportedRate(n)
        : c[1] === 'gain' ? n >= -100 && n <= 600
          : Math.abs(n) <= 200;
    return ok ? `${c[1]}=${n}` : null;
  }
  return /^(gain_mode=(manual|auto)|agc=(on|off))$/.test(text) ? text : null;
}

// Keeps I/Q pairs whole across chunks that arrive with an odd length (TCP and
// serial do that; the recorder drops an odd tail byte, which would swap I and Q
// for the rest of the file).
export class PairAligner {
  private carry: Buffer | null = null;

  push(chunk: Buffer): Buffer {
    let buf = chunk;
    if (this.carry) {
      buf = Buffer.concat([this.carry, chunk]);
      this.carry = null;
    }
    if (buf.length % 2 === 1) {
      this.carry = Buffer.from(buf.subarray(buf.length - 1));
      buf = buf.subarray(0, buf.length - 1);
    }
    return buf;
  }

  reset(): void {
    this.carry = null;
  }
}

// A bounded buffer of the newest IQ, read by the live spectrum.
export class IqRing {
  private chunks: Buffer[] = [];
  private bytes = 0;
  private readonly limit: number;

  constructor(limit: number) {
    this.limit = limit;
  }

  push(buf: Buffer): void {
    this.chunks.push(buf);
    this.bytes += buf.length;
    while (this.bytes > this.limit && this.chunks.length > 1) {
      this.bytes -= this.chunks[0].length;
      this.chunks.shift();
    }
  }

  read(maxBytes: number): Buffer {
    const out = Buffer.concat(this.chunks);
    this.chunks = [];
    this.bytes = 0;
    return out.length > maxBytes ? out.subarray(out.length - maxBytes) : out;
  }

  clear(): void {
    this.chunks = [];
    this.bytes = 0;
  }
}

export interface BackendConfig {
  kind: ReceiverKind | 'auto';
  rtltcp?: { host: string; port: number };
  tab5Port?: string;
  bridgeBinary?: string;
}

// Reads the back end choice from the environment:
//   ORCSDR_RECEIVER=bridge|rtltcp|tab5-serial|sim|auto   (default auto)
//   ORCSDR_RTLTCP=host:port                              (default 127.0.0.1:1234)
//   ORCSDR_TAB5_PORT=COM5 or /dev/ttyACM0
export function backendConfigFromEnv(env: NodeJS.ProcessEnv = process.env): BackendConfig {
  const raw = (env.ORCSDR_RECEIVER ?? 'auto').trim().toLowerCase();
  const allowed = ['bridge', 'rtltcp', 'tab5-serial', 'sim', 'auto'];
  if (!allowed.includes(raw)) {
    throw new Error(`ORCSDR_RECEIVER must be one of ${allowed.join(', ')}, not '${raw}'`);
  }
  const cfg: BackendConfig = { kind: raw as BackendConfig['kind'] };
  cfg.rtltcp = parseHostPort(env.ORCSDR_RTLTCP ?? '127.0.0.1:1234', 1234);
  if (env.ORCSDR_TAB5_PORT) cfg.tab5Port = env.ORCSDR_TAB5_PORT.trim();
  if (env.ORCSDR_PI_BRIDGE) cfg.bridgeBinary = env.ORCSDR_PI_BRIDGE;
  return cfg;
}

export function parseHostPort(text: string, defaultPort: number): { host: string; port: number } {
  const t = text.trim();
  const v6 = /^\[([^\]]+)\](?::(\d+))?$/.exec(t);
  if (v6) return { host: v6[1], port: v6[2] ? checkPort(Number(v6[2])) : defaultPort };
  const idx = t.lastIndexOf(':');
  if (idx > 0 && t.indexOf(':') === idx) {
    return { host: t.slice(0, idx), port: checkPort(Number(t.slice(idx + 1))) };
  }
  if (t.length === 0) throw new Error('empty host');
  return { host: t, port: defaultPort };
}

function checkPort(n: number): number {
  if (!Number.isInteger(n) || n < 1 || n > 65535) throw new Error(`bad port ${n}`);
  return n;
}
