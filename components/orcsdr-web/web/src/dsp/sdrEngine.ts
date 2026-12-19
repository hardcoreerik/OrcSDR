// Pure TypeScript browser-assisted SDR DSP engine (zero DOM dependencies).
// Runs identically inside sdrWorker.ts (browser Web Worker) and Node/tsx benchmarks.
// All IQ generated here is synthetic CU8 (unsigned 8-bit interleaved I/Q, 128-centered)
// for reproducible prototyping and verification without claiming live hardware IQ.

export type DemodMode = 'wbfm' | 'am' | 'none';

export interface SyntheticCarrier {
  id: string;
  label: string;
  offsetHz: number;
  kind: 'wbfm' | 'am' | 'cw';
  amplitude: number; // 0..1 relative to CU8 full scale (127)
  audioToneHz: number;
}

export interface SynthSceneConfig {
  sampleRateSps: number;
  noiseAmp: number; // 0..0.35
  carriers: SyntheticCarrier[];
}

export const DEFAULT_SYNTH_CARRIERS: SyntheticCarrier[] = [
  {
    id: 'fm-primary',
    label: 'Sim WBFM 89.7',
    offsetHz: 0,
    kind: 'wbfm',
    amplitude: 0.42,
    audioToneHz: 440,
  },
  {
    id: 'am-beacon',
    label: 'Sim AM +180k',
    offsetHz: 180_000,
    kind: 'am',
    amplitude: 0.24,
    audioToneHz: 880,
  },
  {
    id: 'cw-narrow',
    label: 'Narrow CW -240k',
    offsetHz: -240_000,
    kind: 'cw',
    amplitude: 0.16,
    audioToneHz: 0,
  },
  {
    id: 'fm-adjacent',
    label: 'Sim WBFM -360k',
    offsetHz: -360_000,
    kind: 'wbfm',
    amplitude: 0.28,
    audioToneHz: 587.33,
  },
];

// Deterministic xorshift32 PRNG for reproducible synthetic RF noise
export class DeterministicRng {
  private state: number;

  constructor(seed = 0x2468ace1) {
    this.state = seed >>> 0 || 1;
  }

  nextFloat(): number {
    let x = this.state;
    x ^= x << 13;
    x ^= x >>> 17;
    x ^= x << 5;
    this.state = x >>> 0;
    return (this.state / 0xffffffff) * 2 - 1;
  }
}

export class SyntheticCu8Generator {
  private rng = new DeterministicRng(0x0c5d1234);
  private carrierPhases: Float64Array;
  private modPhases: Float64Array;
  private fmIntegrators: Float64Array;
  private config: SynthSceneConfig;
  private sampleCounter = 0;

  constructor(config: SynthSceneConfig) {
    this.config = config;
    this.carrierPhases = new Float64Array(config.carriers.length);
    this.modPhases = new Float64Array(config.carriers.length);
    this.fmIntegrators = new Float64Array(config.carriers.length);
  }

  updateConfig(config: SynthSceneConfig): void {
    this.config = config;
    if (this.carrierPhases.length !== config.carriers.length) {
      this.carrierPhases = new Float64Array(config.carriers.length);
      this.modPhases = new Float64Array(config.carriers.length);
      this.fmIntegrators = new Float64Array(config.carriers.length);
    }
  }

  reset(): void {
    this.rng = new DeterministicRng(0x0c5d1234);
    this.carrierPhases.fill(0);
    this.modPhases.fill(0);
    this.fmIntegrators.fill(0);
    this.sampleCounter = 0;
  }

  // Fills `out` with `complexSamples` CU8 I/Q pairs (out.length >= complexSamples * 2)
  generate(out: Uint8Array, complexSamples: number): void {
    const fs = this.config.sampleRateSps;
    const twoPi = Math.PI * 2;
    const invFs = 1 / fs;
    const carriers = this.config.carriers;
    const nCarriers = carriers.length;
    const noiseAmp = this.config.noiseAmp;
    const maxDevHz = 55_000; // WBFM deviation

    const carrierStep = new Float64Array(nCarriers);
    const modStep = new Float64Array(nCarriers);
    for (let c = 0; c < nCarriers; c++) {
      const car = carriers[c];
      // Only include carriers inside Nyquist
      carrierStep[c] = Math.abs(car.offsetHz) < fs * 0.48 ? twoPi * car.offsetHz * invFs : NaN;
      modStep[c] = twoPi * car.audioToneHz * invFs;
    }

    for (let n = 0; n < complexSamples; n++) {
      let iSum = (this.rng.nextFloat() + this.rng.nextFloat()) * 0.5 * noiseAmp;
      let qSum = (this.rng.nextFloat() + this.rng.nextFloat()) * 0.5 * noiseAmp;

      for (let c = 0; c < nCarriers; c++) {
        const cStep = carrierStep[c];
        if (Number.isNaN(cStep)) continue;
        const car = carriers[c];
        let cPhase = this.carrierPhases[c] + cStep;
        if (cPhase > Math.PI) cPhase -= twoPi;
        else if (cPhase < -Math.PI) cPhase += twoPi;
        this.carrierPhases[c] = cPhase;

        if (car.kind === 'wbfm') {
          let mPhase = this.modPhases[c] + modStep[c];
          if (mPhase > twoPi) mPhase -= twoPi;
          this.modPhases[c] = mPhase;
          // Clean two-tone musical modulation (fundamental + gentle fifth) for unmistakable listening check
          const audio = 0.72 * Math.sin(mPhase) + 0.28 * Math.sin(mPhase * 1.5);
          let fmPhase = this.fmIntegrators[c] + twoPi * maxDevHz * audio * invFs;
          if (fmPhase > Math.PI) fmPhase -= twoPi;
          else if (fmPhase < -Math.PI) fmPhase += twoPi;
          this.fmIntegrators[c] = fmPhase;
          const totalPhase = cPhase + fmPhase;
          iSum += car.amplitude * Math.cos(totalPhase);
          qSum += car.amplitude * Math.sin(totalPhase);
        } else if (car.kind === 'am') {
          let mPhase = this.modPhases[c] + modStep[c];
          if (mPhase > twoPi) mPhase -= twoPi;
          this.modPhases[c] = mPhase;
          const env = car.amplitude * (0.58 + 0.42 * Math.sin(mPhase));
          iSum += env * Math.cos(cPhase);
          qSum += env * Math.sin(cPhase);
        } else {
          // Narrowband unmodulated CW carrier
          iSum += car.amplitude * Math.cos(cPhase);
          qSum += car.amplitude * Math.sin(cPhase);
        }
      }

      const qi = Math.round(128 + iSum * 127);
      const qq = Math.round(128 + qSum * 127);
      out[n * 2] = qi < 0 ? 0 : qi > 255 ? 255 : qi;
      out[n * 2 + 1] = qq < 0 ? 0 : qq > 255 ? 255 : qq;
    }
    this.sampleCounter += complexSamples;
  }

  get totalSamplesGenerated(): number {
    return this.sampleCounter;
  }
}

// Reusable Radix-2 Cooley-Tukey Complex FFT with precomputed Hann window & twiddle tables.
export class ComplexFft {
  readonly size: number;
  private readonly bitRev: Uint32Array;
  private readonly hann: Float32Array;
  private readonly twiddleRe: Float32Array;
  private readonly twiddleIm: Float32Array;
  private readonly workRe: Float32Array;
  private readonly workIm: Float32Array;
  private readonly powerAccum: Float32Array;
  private readonly smoothDb: Float32Array;
  private readonly peakDb: Float32Array;
  private traceValid = false;

  constructor(size: number) {
    if ((size & (size - 1)) !== 0 || size < 64 || size > 16384) {
      throw new RangeError(`FFT size must be power of two in [64, 16384], got ${size}`);
    }
    this.size = size;
    this.bitRev = new Uint32Array(size);
    this.hann = new Float32Array(size);
    this.twiddleRe = new Float32Array(size >> 1);
    this.twiddleIm = new Float32Array(size >> 1);
    this.workRe = new Float32Array(size);
    this.workIm = new Float32Array(size);
    this.powerAccum = new Float32Array(size);
    this.smoothDb = new Float32Array(size);
    this.peakDb = new Float32Array(size);

    const bits = Math.round(Math.log2(size));
    for (let i = 0; i < size; i++) {
      let r = 0;
      let v = i;
      for (let b = 0; b < bits; b++) {
        r = (r << 1) | (v & 1);
        v >>>= 1;
      }
      this.bitRev[i] = r;
      this.hann[i] = 0.5 - 0.5 * Math.cos((2 * Math.PI * i) / (size - 1));
    }
    for (let k = 0; k < size >> 1; k++) {
      const ang = (-2 * Math.PI * k) / size;
      this.twiddleRe[k] = Math.cos(ang);
      this.twiddleIm[k] = Math.sin(ang);
    }
    this.resetTrace();
  }

  resetTrace(): void {
    this.traceValid = false;
    this.smoothDb.fill(-110);
    this.peakDb.fill(-120);
  }

  // Computes Welch-averaged FFTshifted dBFS spectrum from CU8 bytes.
  // Mirrors apps/orcsdr-tab5/ui/spectrum_compute.cpp (DC removal + Hann + Welch + EMA + peak hold).
  computeCu8Spectrum(
    cu8: Uint8Array,
    maxWelchWindows = 2,
    emaAlpha = 0.28,
  ): {
    smoothDb: Float32Array;
    peakDb: Float32Array;
    windowsUsed: number;
    strongestBin: number;
    strongestDb: number;
  } {
    const N = this.size;
    const windowBytes = N * 2;
    const availWindows = Math.floor(cu8.length / windowBytes);
    const windows = Math.max(1, Math.min(maxWelchWindows, availWindows));
    if (availWindows < 1) {
      throw new RangeError(`Need at least ${windowBytes} CU8 bytes for ${N}-pt FFT, got ${cu8.length}`);
    }

    const power = this.powerAccum;
    power.fill(0);
    const re = this.workRe;
    const im = this.workIm;
    const hann = this.hann;
    const bitRev = this.bitRev;
    const twRe = this.twiddleRe;
    const twIm = this.twiddleIm;

    for (let w = 0; w < windows; w++) {
      const base = w * windowBytes;
      let meanI = 0;
      let meanQ = 0;
      for (let i = 0; i < N; i++) {
        meanI += cu8[base + i * 2];
        meanQ += cu8[base + i * 2 + 1];
      }
      meanI /= N;
      meanQ /= N;

      // Apply Hann window + DC removal + bit-reversal scatter in one pass
      const normScale = 1 / (128 * N * 0.5); // Hann coherent gain ~0.5
      for (let i = 0; i < N; i++) {
        const rev = bitRev[i];
        const win = hann[i] * normScale;
        re[rev] = (cu8[base + i * 2] - meanI) * win;
        im[rev] = (cu8[base + i * 2 + 1] - meanQ) * win;
      }

      // Iterative Radix-2 butterflies
      for (let len = 2; len <= N; len <<= 1) {
        const half = len >>> 1;
        const step = N / len;
        for (let start = 0; start < N; start += len) {
          for (let j = 0; j < half; j++) {
            const twIdx = j * step;
            const wr = twRe[twIdx];
            const wi = twIm[twIdx];
            const u = start + j;
            const l = u + half;
            const lr = re[l];
            const li = im[l];
            const pr = lr * wr - li * wi;
            const pi = lr * wi + li * wr;
            re[l] = re[u] - pr;
            im[l] = im[u] - pi;
            re[u] += pr;
            im[u] += pi;
          }
        }
      }

      // FFTshift into power accumulator
      const halfN = N >>> 1;
      for (let bin = 0; bin < N; bin++) {
        const shifted = (bin + halfN) & (N - 1);
        power[bin] += re[shifted] * re[shifted] + im[shifted] * im[shifted];
      }
    }

    const invW = 1 / windows;
    let strongestDb = -200;
    let strongestBin = N >>> 1;

    for (let bin = 0; bin < N; bin++) {
      const db = 10 * Math.log10(power[bin] * invW + 1e-12);
      const s = this.traceValid
        ? (1 - emaAlpha) * this.smoothDb[bin] + emaAlpha * db
        : db;
      this.smoothDb[bin] = s;
      if (!this.traceValid || db > this.peakDb[bin]) {
        this.peakDb[bin] = db;
      } else {
        this.peakDb[bin] = 0.992 * this.peakDb[bin] + 0.008 * db;
      }
      if (s > strongestDb) {
        strongestDb = s;
        strongestBin = bin;
      }
    }
    this.traceValid = true;

    return {
      smoothDb: this.smoothDb,
      peakDb: this.peakDb,
      windowsUsed: windows,
      strongestBin,
      strongestDb,
    };
  }
}

// Peak-hold bin decimation matching apps/orcsdr-tab5/ui/spectrum_resample.hpp
// Preserves narrowband carriers (unlike current web_console.cpp:475 point sampling).
export function peakDecimateDbToUint8(
  levelsDb: Float32Array,
  sampleRateSps: number,
  spanHz: number,
  outBins: number,
  dbFloor = -110,
  dbSpan = 90,
  target?: Uint8Array,
): Uint8Array {
  const N = levelsDb.length;
  const visibleBins = Math.max(
    16,
    Math.min(N, Math.round((Math.min(spanHz, sampleRateSps) / sampleRateSps) * N)),
  );
  const firstBin = Math.floor((N - visibleBins) / 2);
  const out = target && target.length === outBins ? target : new Uint8Array(outBins);
  const invSpan = 1 / Math.max(1, dbSpan);

  for (let px = 0; px < outBins; px++) {
    const start = firstBin + Math.floor((px * visibleBins) / outBins);
    const end = Math.max(start + 1, firstBin + Math.floor(((px + 1) * visibleBins) / outBins));
    let peak = levelsDb[start];
    for (let b = start + 1; b < end && b < N; b++) {
      if (levelsDb[b] > peak) peak = levelsDb[b];
    }
    const norm = (peak - dbFloor) * invSpan;
    const clamped = norm < 0 ? 0 : norm > 1 ? 1 : norm;
    out[px] = Math.round(clamped * 255);
  }
  return out;
}

// Current firmware point-sampling reproduction (apps/orcsdr-tab5/ui/web_console.cpp:474-484)
// Used strictly for side-by-side integrity comparison showing narrow-carrier loss!
export function legacyPointSample64(levelsDb: Float32Array): Uint8Array {
  const out = new Uint8Array(64);
  const samples = new Float32Array(64);
  let sum = 0;
  for (let i = 0; i < 64; i++) {
    const src = Math.floor((i * levelsDb.length) / 64);
    samples[i] = levelsDb[src];
    sum += samples[i];
  }
  const floor = sum / 64 - 4;
  for (let i = 0; i < 64; i++) {
    const norm = (samples[i] - floor) / 24;
    const clamped = norm < 0 ? 0 : norm > 1 ? 1 : norm;
    out[i] = Math.round(clamped * 255);
  }
  return out;
}

// Browser-side quadrature WBFM / AM demodulator with complex NCO tuning offset.
// Decimates arbitrary integer multiples of 48 kHz (e.g. 240k, 480k, 960k, 1.92M) cleanly to 48 kHz mono float PCM.
export class BrowserDemodulator {
  private ncoPhase = 0;
  private prevI = 1;
  private prevQ = 0;
  private deemphState = 0;
  private dcBlockX = 0;
  private dcBlockY = 0;
  private amAgc = 1;
  private accumI = 0;
  private accumQ = 0;
  private stage1Count = 0;
  private audioAccum = 0;
  private stage2Count = 0;

  reset(): void {
    this.ncoPhase = 0;
    this.prevI = 1;
    this.prevQ = 0;
    this.deemphState = 0;
    this.dcBlockX = 0;
    this.dcBlockY = 0;
    this.amAgc = 1;
    this.accumI = 0;
    this.accumQ = 0;
    this.stage1Count = 0;
    this.audioAccum = 0;
    this.stage2Count = 0;
  }

  demodulateCu8(
    cu8: Uint8Array,
    sampleRateSps: number,
    tuneOffsetHz: number,
    mode: DemodMode,
    audioRateHz = 48000,
  ): Float32Array {
    if (mode === 'none') return new Float32Array(0);
    const complexCount = cu8.length >>> 1;
    // Stage 1 decimates IQ to intermediate channel rate:
    // - WBFM needs ~240 kS/s channel rate before FM discriminator, then 5x audio decimation to 48 kHz
    // - AM needs ~48 kS/s channel rate directly (boxcar channel filter +/- ~20 kHz)
    const targetIfRate = mode === 'wbfm' ? 240_000 : audioRateHz;
    const decim1 = Math.max(1, Math.round(sampleRateSps / targetIfRate));
    const actualIfRate = sampleRateSps / decim1;
    const decim2 = mode === 'wbfm' ? Math.max(1, Math.round(actualIfRate / audioRateHz)) : 1;

    const maxAudioOut = Math.ceil(complexCount / (decim1 * decim2)) + 2;
    const out = new Float32Array(maxAudioOut);
    let outIdx = 0;

    const twoPi = Math.PI * 2;
    // Mix by -tuneOffsetHz to bring desired carrier to baseband 0 Hz
    const ncoStep = (-twoPi * tuneOffsetHz) / sampleRateSps;
    const invDecim1 = 1 / decim1;
    const invDecim2 = 1 / decim2;

    // 75 us FM de-emphasis one-pole alpha at audioRateHz
    const deemphAlpha = 1 - Math.exp(-1 / (audioRateHz * 75e-6));
    const fmGain = actualIfRate / (twoPi * 75_000); // normalize ±75 kHz deviation to ~±1.0

    let nco = this.ncoPhase;
    let aI = this.accumI;
    let aQ = this.accumQ;
    let c1 = this.stage1Count;
    let aOut = this.audioAccum;
    let c2 = this.stage2Count;
    let pI = this.prevI;
    let pQ = this.prevQ;
    let deemph = this.deemphState;
    let dcX = this.dcBlockX;
    let dcY = this.dcBlockY;
    let agc = this.amAgc;

    for (let n = 0; n < complexCount; n++) {
      const si = (cu8[n * 2] - 128) * (1 / 128);
      const sq = (cu8[n * 2 + 1] - 128) * (1 / 128);

      // Complex NCO shift
      const cs = Math.cos(nco);
      const sn = Math.sin(nco);
      nco += ncoStep;
      if (nco > Math.PI) nco -= twoPi;
      else if (nco < -Math.PI) nco += twoPi;

      aI += si * cs - sq * sn;
      aQ += si * sn + sq * cs;
      c1++;

      if (c1 >= decim1) {
        const fi = aI * invDecim1;
        const fq = aQ * invDecim1;
        aI = 0;
        aQ = 0;
        c1 = 0;

        if (mode === 'wbfm') {
          // Polar discriminator: angle(z[n] * conj(z[n-1]))
          const dot = fi * pI + fq * pQ;
          const cross = fq * pI - fi * pQ;
          pI = fi;
          pQ = fq;
          const instFreq = Math.atan2(cross, dot) * fmGain;
          aOut += instFreq;
          c2++;
          if (c2 >= decim2) {
            const rawAudio = aOut * invDecim2;
            aOut = 0;
            c2 = 0;
            deemph += deemphAlpha * (rawAudio - deemph);
            // Soft clamp to protect ears
            const s = deemph * 0.65;
            out[outIdx++] = s > 0.95 ? 0.95 : s < -0.95 ? -0.95 : s;
          }
        } else {
          // AM envelope detection + DC blocker + slow AGC
          const mag = Math.hypot(fi, fq);
          const hp = mag - dcX + 0.995 * dcY;
          dcX = mag;
          dcY = hp;
          const level = Math.abs(hp);
          const targetGain = level > 0.001 ? Math.min(8, 0.35 / level) : agc;
          agc += 0.002 * (targetGain - agc);
          const s = hp * agc;
          out[outIdx++] = s > 0.95 ? 0.95 : s < -0.95 ? -0.95 : s;
        }
      }
    }

    this.ncoPhase = nco;
    this.accumI = aI;
    this.accumQ = aQ;
    this.stage1Count = c1;
    this.audioAccum = aOut;
    this.stage2Count = c2;
    this.prevI = pI;
    this.prevQ = pQ;
    this.deemphState = deemph;
    this.dcBlockX = dcX;
    this.dcBlockY = dcY;
    this.amAgc = agc;

    return out.subarray(0, outIdx);
  }
}

// Single-frequency Goertzel power estimator for automated demodulation integrity tests.
export function goertzelMagnitude(
  samples: Float32Array,
  targetHz: number,
  sampleRateHz: number,
): number {
  const N = samples.length;
  if (N === 0) return 0;
  const k = Math.round((N * targetHz) / sampleRateHz);
  const w = (2 * Math.PI * k) / N;
  const coeff = 2 * Math.cos(w);
  let s0 = 0;
  let s1 = 0;
  let s2 = 0;
  for (let i = 0; i < N; i++) {
    s0 = samples[i] + coeff * s1 - s2;
    s2 = s1;
    s1 = s0;
  }
  const power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
  return Math.sqrt(Math.max(0, power)) / (N * 0.5);
}
