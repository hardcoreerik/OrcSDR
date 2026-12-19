// Simulated receiver: real-time CU8 noise with one carrier 25 kHz above the tuned
// frequency. Lets the console, the live spectrum and the recorder run on any
// computer with no radio. The dashboards still say "simulated" with this back end.

import {
  IqRing,
  blankStatus,
  parseCommand,
  type ReceiverBackend,
  type ReceiverStatus,
} from './receiver-backend.ts';

export class SimBackend implements ReceiverBackend {
  readonly kind = 'sim' as const;
  readonly hasIq = true;
  private timer: NodeJS.Timeout | null = null;
  private readonly ring = new IqRing(4 * 1024 * 1024);
  private readonly listeners = new Set<(chunk: Buffer) => void>();
  private phase = 0;
  private seed = 0x2545f491;
  private lastTick = 0;
  private carry = 0;
  private st: ReceiverStatus = blankStatus({
    present: true, manufacturer: 'OrcSDR', product: 'Simulated receiver', serial: 'SIM', tuner: 'sim',
    frequency_hz: 162_475_000, sample_rate_sps: 240_000,
  });

  private readonly tickMs: number;
  private readonly now: () => number;

  constructor(tickMs = 20, now: () => number = Date.now) {
    this.tickMs = tickMs;
    this.now = now;
  }

  describe(): string {
    return 'simulated receiver';
  }

  start(): Promise<ReceiverStatus | null> {
    if (!this.timer) {
      this.lastTick = this.now();
      this.timer = setInterval(() => this.tick(), this.tickMs);
      this.timer.unref?.();
    }
    return Promise.resolve(this.status());
  }

  // Makes the samples that real time says are due since the last tick.
  tick(): void {
    const t = this.now();
    const exact = ((t - this.lastTick) / 1000) * this.st.sample_rate_sps + this.carry;
    this.lastTick = t;
    const samples = Math.floor(exact);
    this.carry = exact - samples;
    if (samples <= 0) return;
    const buf = this.generate(samples);
    this.st.samples_delivered += samples;
    this.ring.push(buf);
    for (const l of this.listeners) l(buf);
  }

  generate(samples: number): Buffer {
    const buf = Buffer.alloc(samples * 2);
    const step = (2 * Math.PI * 25_000) / this.st.sample_rate_sps;
    for (let i = 0; i < samples; i += 1) {
      this.phase += step;
      if (this.phase > Math.PI) this.phase -= 2 * Math.PI;
      buf[2 * i] = clamp(127.5 + 30 * Math.cos(this.phase) + this.noise());
      buf[2 * i + 1] = clamp(127.5 + 30 * Math.sin(this.phase) + this.noise());
    }
    return buf;
  }

  private noise(): number {
    // xorshift32, two draws summed for a rough bell shape, about +-8 counts.
    this.seed ^= this.seed << 13;
    this.seed ^= this.seed >>> 17;
    this.seed ^= this.seed << 5;
    const a = (this.seed >>> 0) / 4294967296;
    this.seed ^= this.seed << 13;
    this.seed ^= this.seed >>> 17;
    this.seed ^= this.seed << 5;
    const b = (this.seed >>> 0) / 4294967296;
    return (a + b - 1) * 8;
  }

  running(): boolean {
    return this.timer !== null;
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
    if (!c) return;
    const n = Number(c.value);
    if (c.key === 'tune' && n > 0) this.st.frequency_hz = Math.round(n);
    if (c.key === 'rate' && n >= 225_000 && n <= 3_200_000) this.st.sample_rate_sps = Math.round(n);
    if (c.key === 'gain' && n >= 0) this.st.gain_tenths_db = Math.round(n);
    if (c.key === 'gain_mode') this.st.gain_manual = c.value === 'manual';
    if (c.key === 'ppm' && Number.isInteger(n)) this.st.ppm = n;
    if (c.key === 'agc') this.st.agc = c.value === 'on';
  }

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
    if (this.timer) clearInterval(this.timer);
    this.timer = null;
  }
}

function clamp(v: number): number {
  return v < 0 ? 0 : v > 255 ? 255 : Math.round(v);
}
