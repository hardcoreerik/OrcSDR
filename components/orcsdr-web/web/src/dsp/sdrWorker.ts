// Dedicated Web Worker for browser-assisted SDR DSP (synthetic CU8 IQ -> FFT + WBFM/AM demod).
// Runs off the main UI thread and transfers ArrayBuffers zero-copy back to the page.

import {
  BrowserDemodulator,
  ComplexFft,
  DEFAULT_SYNTH_CARRIERS,
  SyntheticCu8Generator,
  goertzelMagnitude,
  legacyPointSample64,
  peakDecimateDbToUint8,
  type DemodMode,
} from './sdrEngine';

interface WorkerScopeLike {
  postMessage(message: unknown, transfer?: Transferable[]): void;
  onmessage: ((event: MessageEvent<WorkerInboundMessage>) => void) | null;
}

const workerScope = self as unknown as WorkerScopeLike;

export interface WorkerConfigMessage {
  type: 'config';
  sampleRateSps: number;
  spanHz: number;
  fftSize: number;
  displayBins: number;
  welchWindows: number;
  targetFps: number;
  demodMode: DemodMode;
  tuneOffsetHz: number;
  noiseAmp: number;
  audioEnabled: boolean;
}

export interface WorkerControlMessage {
  type: 'start' | 'stop' | 'integrity';
}

export type WorkerInboundMessage = WorkerConfigMessage | WorkerControlMessage;

export interface WorkerFrameMessage {
  type: 'frame';
  sequence: number;
  timestampMs: number;
  sampleRateSps: number;
  spanHz: number;
  fftSize: number;
  displayBins: number;
  dbFloor: number;
  dbSpan: number;
  bins: Uint8Array;
  peakBins: Uint8Array;
  legacy64Bins: Uint8Array;
  audioPcm: Float32Array;
  metrics: {
    genMs: number;
    fftMs: number;
    demodMs: number;
    totalMs: number;
    blockComplexSamples: number;
    throughputMsps: number;
    droppedTicks: number;
    strongestOffsetHz: number;
    strongestDb: number;
  };
}

export interface WorkerIntegrityResultMessage {
  type: 'integrity';
  passed: boolean;
  checks: Array<{ name: string; pass: boolean; detail: string }>;
}

let running = false;
let timerId: ReturnType<typeof setInterval> | null = null;
let sequence = 0;
let droppedTicks = 0;
let busy = false;

let cfg: Omit<WorkerConfigMessage, 'type'> = {
  sampleRateSps: 960_000,
  spanHz: 960_000,
  fftSize: 2048,
  displayBins: 512,
  welchWindows: 2,
  targetFps: 20,
  demodMode: 'wbfm',
  tuneOffsetHz: 0,
  noiseAmp: 0.08,
  audioEnabled: false,
};

let gen = new SyntheticCu8Generator({
  sampleRateSps: cfg.sampleRateSps,
  noiseAmp: cfg.noiseAmp,
  carriers: DEFAULT_SYNTH_CARRIERS,
});
let fft = new ComplexFft(cfg.fftSize);
const demod = new BrowserDemodulator();
let iqBuf = new Uint8Array(Math.max(cfg.fftSize * cfg.welchWindows, 48_000) * 2);

const DB_FLOOR = -105;
const DB_SPAN = 95;

function ensureBuffers(): void {
  if (fft.size !== cfg.fftSize) {
    fft = new ComplexFft(cfg.fftSize);
  }
  const blockSamples = Math.max(
    cfg.fftSize * cfg.welchWindows,
    Math.round(cfg.sampleRateSps / Math.max(1, cfg.targetFps)),
  );
  const neededBytes = blockSamples * 2;
  if (iqBuf.length < neededBytes) {
    iqBuf = new Uint8Array(neededBytes);
  }
}

function processTick(): void {
  if (!running) return;
  if (busy) {
    droppedTicks += 1;
    return;
  }
  busy = true;
  try {
    ensureBuffers();
    const t0 = performance.now();

    // Generate one frame-interval worth of real-time IQ (at least fftSize * welchWindows)
    const blockSamples = Math.max(
      cfg.fftSize * cfg.welchWindows,
      Math.round(cfg.sampleRateSps / Math.max(1, cfg.targetFps)),
    );
    const slice = iqBuf.subarray(0, blockSamples * 2);
    gen.generate(slice, blockSamples);
    const t1 = performance.now();

    const spec = fft.computeCu8Spectrum(slice, cfg.welchWindows);
    const bins = peakDecimateDbToUint8(
      spec.smoothDb,
      cfg.sampleRateSps,
      cfg.spanHz,
      cfg.displayBins,
      DB_FLOOR,
      DB_SPAN,
    );
    const peakBins = peakDecimateDbToUint8(
      spec.peakDb,
      cfg.sampleRateSps,
      cfg.spanHz,
      cfg.displayBins,
      DB_FLOOR,
      DB_SPAN,
    );
    const legacy64Bins = legacyPointSample64(spec.smoothDb);
    const t2 = performance.now();

    const activeDemod: DemodMode = cfg.audioEnabled ? cfg.demodMode : 'none';
    const rawAudio = demod.demodulateCu8(
      slice,
      cfg.sampleRateSps,
      cfg.tuneOffsetHz,
      activeDemod,
      48000,
    );
    // Copy into standalone transferable buffer
    const audioPcm = new Float32Array(rawAudio.length);
    audioPcm.set(rawAudio);
    const t3 = performance.now();

    const totalMs = Math.max(0.01, t3 - t0);
    const strongestOffsetHz =
      ((spec.strongestBin - cfg.fftSize / 2) / cfg.fftSize) * cfg.sampleRateSps;

    const msg: WorkerFrameMessage = {
      type: 'frame',
      sequence: ++sequence,
      timestampMs: performance.now(),
      sampleRateSps: cfg.sampleRateSps,
      spanHz: cfg.spanHz,
      fftSize: cfg.fftSize,
      displayBins: cfg.displayBins,
      dbFloor: DB_FLOOR,
      dbSpan: DB_SPAN,
      bins,
      peakBins,
      legacy64Bins,
      audioPcm,
      metrics: {
        genMs: t1 - t0,
        fftMs: t2 - t1,
        demodMs: t3 - t2,
        totalMs,
        blockComplexSamples: blockSamples,
        throughputMsps: blockSamples / (totalMs * 1000),
        droppedTicks,
        strongestOffsetHz,
        strongestDb: spec.strongestDb,
      },
    };

    const transfers: Transferable[] = [
      bins.buffer,
      peakBins.buffer,
      legacy64Bins.buffer,
      audioPcm.buffer,
    ];
    workerScope.postMessage(msg, transfers);
  } finally {
    busy = false;
  }
}

function restartTimer(): void {
  if (timerId !== null) {
    clearInterval(timerId);
    timerId = null;
  }
  if (running) {
    const intervalMs = Math.max(16, Math.round(1000 / Math.max(1, cfg.targetFps)));
    timerId = setInterval(processTick, intervalMs);
  }
}

function runIntegritySuite(): WorkerIntegrityResultMessage {
  const checks: Array<{ name: string; pass: boolean; detail: string }> = [];

  // 1. FFT bin accuracy on narrow CW carrier at -240 kHz @ 960 kS/s (2048-pt FFT -> bin 512)
  const testGen = new SyntheticCu8Generator({
    sampleRateSps: 960_000,
    noiseAmp: 0.02,
    carriers: [
      { id: 'cw', label: 'CW', offsetHz: -240_000, kind: 'cw', amplitude: 0.6, audioToneHz: 0 },
    ],
  });
  const testBuf = new Uint8Array(4096 * 2);
  testGen.generate(testBuf, 4096);
  const testFft = new ComplexFft(2048);
  const res = testFft.computeCu8Spectrum(testBuf, 2);
  const expectedBin = 512; // -fs/4 -> N/4
  const binErr = Math.abs(res.strongestBin - expectedBin);
  checks.push({
    name: 'FFT carrier frequency accuracy (-240 kHz @ 960 kS/s)',
    pass: binErr <= 1,
    detail: `peak bin ${res.strongestBin} vs expected ${expectedBin} (err=${binErr} bins, ${res.strongestDb.toFixed(1)} dBFS)`,
  });

  // 2. Peak-hold decimation preserves off-grid narrow CW carrier that 64-bin point-sampling drops
  const offGridGen = new SyntheticCu8Generator({
    sampleRateSps: 960_000,
    noiseAmp: 0.015,
    carriers: [
      // Bin 528 = 16 bins away from 32-bin stride (512, 544) -> invisible to web_console.cpp:475!
      { id: 'cw-offgrid', label: 'CW off-grid', offsetHz: -232_500, kind: 'cw', amplitude: 0.55, audioToneHz: 0 },
    ],
  });
  offGridGen.generate(testBuf, 4096);
  const offGridFft = new ComplexFft(2048);
  const offSpec = offGridFft.computeCu8Spectrum(testBuf, 2);
  const peak512 = peakDecimateDbToUint8(offSpec.smoothDb, 960_000, 960_000, 512, -105, 95);
  const legacy64 = legacyPointSample64(offSpec.smoothDb);
  const peakMax = Math.max(...peak512);
  const legacyMax = Math.max(...legacy64);
  checks.push({
    name: 'Narrow-carrier preservation (512-bin peak vs 64-bin point sample)',
    pass: peakMax >= 200 && peakMax > legacyMax + 40,
    detail: `peak512 max=${peakMax}/255 vs legacy64 point-sample max=${legacyMax}/255`,
  });

  // 3. WBFM demodulation recovers 440 Hz modulation tone above off-tone noise
  const fmGen = new SyntheticCu8Generator({
    sampleRateSps: 960_000,
    noiseAmp: 0.03,
    carriers: [
      { id: 'fm', label: 'FM', offsetHz: 0, kind: 'wbfm', amplitude: 0.65, audioToneHz: 440 },
    ],
  });
  const fmIq = new Uint8Array(96_000 * 2); // 100 ms @ 960 kS/s -> 4800 audio samples
  fmGen.generate(fmIq, 96_000);
  const fmDemod = new BrowserDemodulator();
  const fmAudio = fmDemod.demodulateCu8(fmIq, 960_000, 0, 'wbfm', 48000);
  const fmSteady = fmAudio.subarray(480);
  const mag440 = goertzelMagnitude(fmSteady, 440, 48000);
  const mag1300 = goertzelMagnitude(fmSteady, 1300, 48000);
  const fmRatioDb = 20 * Math.log10((mag440 + 1e-6) / (mag1300 + 1e-6));
  checks.push({
    name: 'WBFM quadrature demodulator tone recovery (440 Hz)',
    pass: fmRatioDb > 18,
    detail: `440 Hz vs 1300 Hz spur margin = +${fmRatioDb.toFixed(1)} dB (${fmAudio.length} PCM frames)`,
  });

  // 4. AM NCO shift + envelope demodulation recovers 880 Hz tone at +180 kHz offset
  const amGen = new SyntheticCu8Generator({
    sampleRateSps: 960_000,
    noiseAmp: 0.02,
    carriers: [
      { id: 'am', label: 'AM', offsetHz: 180_000, kind: 'am', amplitude: 0.6, audioToneHz: 880 },
    ],
  });
  amGen.generate(fmIq, 96_000);
  const amDemod = new BrowserDemodulator();
  const amAudio = amDemod.demodulateCu8(fmIq, 960_000, 180_000, 'am', 48000);
  const amSteady = amAudio.subarray(480);
  const mag880 = goertzelMagnitude(amSteady, 880, 48000);
  const mag1700 = goertzelMagnitude(amSteady, 1700, 48000);
  const amRatioDb = 20 * Math.log10((mag880 + 1e-6) / (mag1700 + 1e-6));
  checks.push({
    name: 'AM NCO mixer (+180 kHz) + envelope demodulator (880 Hz)',
    pass: amRatioDb > 18,
    detail: `880 Hz vs 1700 Hz margin = +${amRatioDb.toFixed(1)} dB (${amAudio.length} PCM frames)`,
  });

  return {
    type: 'integrity',
    passed: checks.every((c) => c.pass),
    checks,
  };
}

workerScope.onmessage = (event: MessageEvent<WorkerInboundMessage>) => {
  const msg = event.data;
  if (msg.type === 'config') {
    const rateChanged = msg.sampleRateSps !== cfg.sampleRateSps;
    const modeChanged = msg.demodMode !== cfg.demodMode || msg.tuneOffsetHz !== cfg.tuneOffsetHz;
    const fpsChanged = msg.targetFps !== cfg.targetFps;
    cfg = {
      sampleRateSps: msg.sampleRateSps,
      spanHz: Math.min(msg.spanHz, msg.sampleRateSps),
      fftSize: msg.fftSize,
      displayBins: msg.displayBins,
      welchWindows: msg.welchWindows,
      targetFps: msg.targetFps,
      demodMode: msg.demodMode,
      tuneOffsetHz: msg.tuneOffsetHz,
      noiseAmp: msg.noiseAmp,
      audioEnabled: msg.audioEnabled,
    };
    gen.updateConfig({
      sampleRateSps: cfg.sampleRateSps,
      noiseAmp: cfg.noiseAmp,
      carriers: DEFAULT_SYNTH_CARRIERS,
    });
    if (rateChanged) fft.resetTrace();
    if (modeChanged || rateChanged) demod.reset();
    if (fpsChanged && running) restartTimer();
  } else if (msg.type === 'start') {
    running = true;
    droppedTicks = 0;
    restartTimer();
    processTick();
  } else if (msg.type === 'stop') {
    running = false;
    restartTimer();
  } else if (msg.type === 'integrity') {
    workerScope.postMessage(runIntegritySuite());
  }
};
