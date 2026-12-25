// The live spectrum, shared by every page that is looking. The first viewer starts
// pulling IQ from the receiver and the pull stops a few seconds after the last one
// left, so an idle console costs the radio nothing. One FFT is made per new block
// of IQ, however many viewers ask.
//
// With no fresh IQ the frame is empty (all zero). It is never made up.

import { peakDecimateDbToUint8, ComplexFft } from './web/src/dsp/sdrEngine.ts';
import type { ReceiverBackend } from './receiver-backend.ts';

const FFT_SIZE = 2048;
const WINDOW_BYTES = FFT_SIZE * 2 * 2;  // two Welch windows of I/Q pairs
const PULL_MS = 50;
const MAX_PULL_BYTES = 256 * 1024;
const VIEWER_TIMEOUT_MS = 5000;
const STALE_IQ_MS = 3000;

type IqReceiver = Pick<ReceiverBackend, 'hasIq' | 'running' | 'status' | 'requestIq' | 'onIq'>;

export class LiveSpectrum {
  private readonly receiver: IqReceiver;
  private readonly now: () => number;
  private newest: Buffer = Buffer.alloc(0);
  private newestAt = -Infinity;
  private serial = 0;
  private viewedAt = -Infinity;
  private pump: NodeJS.Timeout | null = null;
  private cached: { key: string; bins: Uint8Array } | null = null;
  private readonly fft = new ComplexFft(FFT_SIZE);

  constructor(receiver: IqReceiver, now: () => number = Date.now) {
    this.receiver = receiver;
    this.now = now;
    receiver.onIq((chunk) => this.onIq(chunk));
  }

  private onIq(chunk: Buffer): void {
    if (this.pump === null) return;  // a recording is pulling and nobody is looking
    // The tail only, copied so the large chunk behind it can be freed.
    this.newest = chunk.length >= WINDOW_BYTES
      ? Buffer.from(chunk.subarray(chunk.length - WINDOW_BYTES))
      : Buffer.concat([this.newest, chunk]).subarray(-WINDOW_BYTES);
    this.newestAt = this.now();
    this.serial += 1;
  }

  private view(): void {
    this.viewedAt = this.now();
    if (this.pump !== null || !this.receiver.hasIq) return;
    this.pump = setInterval(() => {
      if (this.now() - this.viewedAt > VIEWER_TIMEOUT_MS) {
        this.stop();
        return;
      }
      if (!this.receiver.running()) return;
      // Twice real time, so the receiver's ring drains and the newest IQ is current.
      const rate = this.receiver.status()?.sample_rate_sps ?? 0;
      this.receiver.requestIq(Math.min(MAX_PULL_BYTES, Math.max(16 * 1024, Math.round(rate * 2 * 2 * (PULL_MS / 1000)))));
    }, PULL_MS);
    this.pump.unref?.();
  }

  pulling(): boolean {
    return this.pump !== null;
  }

  stop(): void {
    if (this.pump) clearInterval(this.pump);
    this.pump = null;
    this.newest = Buffer.alloc(0);
    this.newestAt = -Infinity;
    this.cached = null;
  }

  // The newest IQ window, or null when there is none less than a few seconds old.
  window(): Buffer | null {
    this.view();
    if (this.newest.length < WINDOW_BYTES || this.now() - this.newestAt > STALE_IQ_MS) return null;
    return this.newest;
  }

  bins(count: number, sampleRateSps: number, spanHz: number): Uint8Array {
    const iq = this.window();
    if (iq === null) return new Uint8Array(count);
    const key = `${this.serial}/${count}/${sampleRateSps}/${spanHz}`;
    if (this.cached?.key !== key) {
      const bins = new Uint8Array(count);
      peakDecimateDbToUint8(this.fft.computeCu8Spectrum(iq, 2).smoothDb, sampleRateSps, spanHz, count, -105, 95, bins);
      this.cached = { key, bins };
    }
    return this.cached.bins;
  }

  // Power of the whole received band, in dB below a full-scale tone; null with no IQ.
  levelDbfs(): number | null {
    const iq = this.window();
    if (iq === null) return null;
    let sum = 0;
    for (const v of iq) sum += (v - 127.5) ** 2;
    const power = sum / (iq.length / 2) / 127.5 ** 2;
    return Number((10 * Math.log10(Math.max(power, 1e-9))).toFixed(1));
  }
}
