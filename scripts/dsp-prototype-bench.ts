import assert from 'node:assert/strict';
import { performance } from 'node:perf_hooks';
import WebSocket from 'ws';
import {
  decodeOrcsFrame,
  encodeOrcsFrame,
  estimateIqBandwidthMbps,
  estimateSpectrumBandwidthKbps,
  ORCS_FLAG_DROPPED_PRIOR,
  ORCS_FLAG_PEAK_DECIMATED,
  ORCS_FLAG_SIMULATED,
  ORCS_HEADER_BYTES,
} from '../web/src/dsp/orcsSpectrumProtocol.ts';
import {
  BrowserDemodulator,
  ComplexFft,
  DEFAULT_SYNTH_CARRIERS,
  SyntheticCu8Generator,
  goertzelMagnitude,
  legacyPointSample64,
  peakDecimateDbToUint8,
} from '../web/src/dsp/sdrEngine.ts';

let passed = 0;
async function test(name: string, fn: () => void | Promise<void>) {
  await fn();
  passed += 1;
  console.log(`  PASS  ${name}`);
}

async function run() {
  console.log('\n=== 1. Data Integrity Checks (FFT, Peak Decimation, WBFM/AM Demod, ORCS v1 Codec) ===');

  await test('ORCS v1 binary frame round-trip preserves 32B header, calibration, and flags', () => {
    const bins = new Uint8Array(512);
    for (let i = 0; i < bins.length; i++) bins[i] = i & 0xff;
    const raw = encodeOrcsFrame(
      {
        sequence: 42,
        centerHz: 89_700_000,
        sampleRateSps: 960_000,
        spanHz: 480_000,
        fftSize: 2048,
        binCount: 512,
        dbFloor: -105.5,
        dbSpan: 95.0,
        flags: ORCS_FLAG_PEAK_DECIMATED | ORCS_FLAG_SIMULATED | ORCS_FLAG_DROPPED_PRIOR,
      },
      bins,
    );
    assert.equal(raw.byteLength, ORCS_HEADER_BYTES + 512);
    const decoded = decodeOrcsFrame(raw);
    assert.equal(decoded.sequence, 42);
    assert.equal(decoded.centerHz, 89_700_000);
    assert.equal(decoded.sampleRateSps, 960_000);
    assert.equal(decoded.spanHz, 480_000);
    assert.equal(decoded.fftSize, 2048);
    assert.equal(decoded.binCount, 512);
    assert.ok(Math.abs(decoded.dbFloor - -105.5) < 0.05);
    assert.ok(Math.abs(decoded.dbSpan - 95.0) < 0.05);
    assert.equal(
      decoded.flags,
      ORCS_FLAG_PEAK_DECIMATED | ORCS_FLAG_SIMULATED | ORCS_FLAG_DROPPED_PRIOR,
    );
    assert.equal(decoded.bins[123], 123);
  });

  await test('FFT peak bin accuracy within ±1 bin across 512/1024/2048/4096 sizes (-240 kHz @ 960 kS/s)', () => {
    for (const fftSize of [512, 1024, 2048, 4096]) {
      const gen = new SyntheticCu8Generator({
        sampleRateSps: 960_000,
        noiseAmp: 0.02,
        carriers: [
          { id: 'cw', label: 'CW', offsetHz: -240_000, kind: 'cw', amplitude: 0.6, audioToneHz: 0 },
        ],
      });
      const buf = new Uint8Array(fftSize * 2 * 2);
      gen.generate(buf, fftSize * 2);
      const fft = new ComplexFft(fftSize);
      const res = fft.computeCu8Spectrum(buf, 2);
      const expectedBin = fftSize / 4; // -fs/4 maps to bin N/4 after FFTshift
      assert.ok(
        Math.abs(res.strongestBin - expectedBin) <= 1,
        `fft=${fftSize}: got bin ${res.strongestBin}, expected ${expectedBin}`,
      );
    }
  });

  await test('Peak-decimated 512-bin frame preserves narrow off-grid CW carrier missed by legacy 64-bin point-sampling', () => {
    // Bin 528 sits halfway between 32-bin stride points (512 & 544) in web_console.cpp:475!
    const gen = new SyntheticCu8Generator({
      sampleRateSps: 960_000,
      noiseAmp: 0.015,
      carriers: [
        { id: 'offgrid', label: 'CW', offsetHz: -232_500, kind: 'cw', amplitude: 0.55, audioToneHz: 0 },
      ],
    });
    const buf = new Uint8Array(2048 * 2 * 2);
    gen.generate(buf, 2048 * 2);
    const fft = new ComplexFft(2048);
    const res = fft.computeCu8Spectrum(buf, 2);
    const peak512 = peakDecimateDbToUint8(res.smoothDb, 960_000, 960_000, 512, -105, 95);
    const legacy64 = legacyPointSample64(res.smoothDb);
    const peakMax = Math.max(...peak512);
    const legacyMax = Math.max(...legacy64);
    assert.ok(
      peakMax >= 200 && peakMax > legacyMax + 40,
      `expected peak512 (${peakMax}) >> legacy64 (${legacyMax})`,
    );
    console.log(`        evidence: peak512 max=${peakMax}/255 vs legacy64 point-sample max=${legacyMax}/255`);
  });

  await test('WBFM quadrature demodulator recovers 440 Hz tone (>20 dB margin)', () => {
    const gen = new SyntheticCu8Generator({
      sampleRateSps: 960_000,
      noiseAmp: 0.03,
      carriers: [
        { id: 'fm', label: 'FM', offsetHz: 0, kind: 'wbfm', amplitude: 0.65, audioToneHz: 440 },
      ],
    });
    const iq = new Uint8Array(96_000 * 2); // 100 ms @ 960 kS/s
    gen.generate(iq, 96_000);
    const demod = new BrowserDemodulator();
    const audio = demod.demodulateCu8(iq, 960_000, 0, 'wbfm', 48000);
    assert.equal(audio.length, 4800);
    const steady = audio.subarray(480);
    const tone = goertzelMagnitude(steady, 440, 48000);
    const spur = goertzelMagnitude(steady, 1300, 48000);
    const snrDb = 20 * Math.log10((tone + 1e-6) / (spur + 1e-6));
    assert.ok(snrDb > 20, `WBFM tone margin too low: ${snrDb.toFixed(1)} dB`);
    console.log(`        evidence: WBFM 440 Hz vs 1300 Hz margin = +${snrDb.toFixed(1)} dB`);
  });

  await test('AM NCO shift (+180 kHz) + envelope demodulator recovers 880 Hz tone (>20 dB margin)', () => {
    const gen = new SyntheticCu8Generator({
      sampleRateSps: 960_000,
      noiseAmp: 0.02,
      carriers: [
        { id: 'am', label: 'AM', offsetHz: 180_000, kind: 'am', amplitude: 0.6, audioToneHz: 880 },
      ],
    });
    const iq = new Uint8Array(96_000 * 2);
    gen.generate(iq, 96_000);
    const demod = new BrowserDemodulator();
    const audio = demod.demodulateCu8(iq, 960_000, 180_000, 'am', 48000);
    assert.equal(audio.length, 4800);
    const steady = audio.subarray(480);
    const tone = goertzelMagnitude(steady, 880, 48000);
    const spur = goertzelMagnitude(steady, 1700, 48000);
    const snrDb = 20 * Math.log10((tone + 1e-6) / (spur + 1e-6));
    assert.ok(snrDb > 20, `AM tone margin too low: ${snrDb.toFixed(1)} dB`);
    console.log(`        evidence: AM 880 Hz vs 1700 Hz margin = +${snrDb.toFixed(1)} dB`);
  });

  console.log('\n=== 2. Reproducible Single-Thread JS/V8 DSP Throughput Benchmarks (Host CPU, Simulated IQ) ===');

  const fftBenchRows: string[] = [];
  for (const fftSize of [512, 1024, 2048, 4096]) {
    const gen = new SyntheticCu8Generator({
      sampleRateSps: 960_000,
      noiseAmp: 0.08,
      carriers: DEFAULT_SYNTH_CARRIERS,
    });
    const iq = new Uint8Array(fftSize * 2 * 2);
    gen.generate(iq, fftSize * 2);
    const fft = new ComplexFft(fftSize);
    const scratch = new Uint8Array(512);
    // Warmup JIT
    for (let i = 0; i < 15; i++) {
      const s = fft.computeCu8Spectrum(iq, 2);
      peakDecimateDbToUint8(s.smoothDb, 960_000, 960_000, 512, -105, 95, scratch);
    }
    const iters = 120;
    const t0 = performance.now();
    for (let i = 0; i < iters; i++) {
      const s = fft.computeCu8Spectrum(iq, 2);
      peakDecimateDbToUint8(s.smoothDb, 960_000, 960_000, 512, -105, 95, scratch);
    }
    const elapsedMs = performance.now() - t0;
    const msPerFrame = elapsedMs / iters;
    const maxFps = 1000 / msPerFrame;
    fftBenchRows.push(
      `  FFT ${String(fftSize).padStart(4)}-pt (Welch 2x + 512-bin peak): ${msPerFrame.toFixed(3)} ms/frame (${maxFps.toFixed(0)} max fps)`,
    );
  }
  for (const row of fftBenchRows) console.log(row);

  console.log('  --- Browser Quadrature Demodulation (50 ms real-time IQ blocks, 40 iterations) ---');
  for (const rate of [240_000, 480_000, 960_000, 1_440_000, 2_048_000]) {
    const blockSamples = Math.round(rate * 0.05); // 50 ms block (20 fps cadence)
    const iq = new Uint8Array(blockSamples * 2);
    const gen = new SyntheticCu8Generator({
      sampleRateSps: rate,
      noiseAmp: 0.08,
      carriers: DEFAULT_SYNTH_CARRIERS,
    });
    gen.generate(iq, blockSamples);
    const demod = new BrowserDemodulator();
    // Warmup
    for (let i = 0; i < 5; i++) demod.demodulateCu8(iq, rate, 0, 'wbfm', 48000);
    const iters = 40;
    const t0 = performance.now();
    for (let i = 0; i < iters; i++) demod.demodulateCu8(iq, rate, 0, 'wbfm', 48000);
    const fmMs = (performance.now() - t0) / iters;

    for (let i = 0; i < 5; i++) demod.demodulateCu8(iq, rate, 180_000, 'am', 48000);
    const t1 = performance.now();
    for (let i = 0; i < iters; i++) demod.demodulateCu8(iq, rate, 180_000, 'am', 48000);
    const amMs = (performance.now() - t1) / iters;

    const iqEst = estimateIqBandwidthMbps(rate, 2);
    console.log(
      `  IQ ${(rate / 1e6).toFixed(3)} MS/s (CU8 ${iqEst.rawMBps.toFixed(2)} MB/s): WBFM ${fmMs.toFixed(2)} ms/50ms (${((fmMs / 50) * 100).toFixed(1)}% RT, ${(blockSamples / (fmMs * 1000)).toFixed(2)} MS/s) | AM ${amMs.toFixed(2)} ms/50ms (${((amMs / 50) * 100).toFixed(1)}% RT)`,
    );
  }

  console.log('\n=== 3. Bandwidth Model Check (ORCS v1 Spectrum Frames vs IQ Streams) ===');
  for (const [bins, fps] of [
    [256, 15],
    [512, 20],
    [1024, 20],
    [1024, 30],
  ]) {
    const bw = estimateSpectrumBandwidthKbps(bins, fps);
    console.log(
      `  ORCS v1 ${String(bins).padStart(4)} bins @ ${String(fps).padStart(2)} fps -> payload ${(bw.payloadBytesPerSec / 1024).toFixed(1)} KiB/s | wire ${bw.wireKbps.toFixed(1)} kbps`,
    );
  }

  console.log('\n=== 4. Live Preview WebSocket Integration & Device Fallback Regression (127.0.0.1:3000) ===');

  await test('WS /api/preview/spectrum/stream delivers 20 valid ORCS v1 frames with 0 sequence gaps', async () => {
    const frames = await new Promise<Array<{ seq: number; bytes: number; ts: number }>>(
      (resolve, reject) => {
        const ws = new WebSocket(
          'ws://127.0.0.1:3000/api/preview/spectrum/stream?bins=512&fft=2048&fps=20&rate=960000&span=960000',
          { headers: { Origin: 'http://127.0.0.1:3000' } },
        );
        const list: Array<{ seq: number; bytes: number; ts: number }> = [];
        const timeout = setTimeout(() => {
          ws.close();
          reject(new Error('Timed out waiting for 20 ORCS frames'));
        }, 4000);

        ws.on('message', (data: Buffer) => {
          try {
            const parsed = decodeOrcsFrame(new Uint8Array(data));
            assert.equal(parsed.binCount, 512);
            assert.equal(parsed.fftSize, 2048);
            assert.equal(parsed.sampleRateSps, 960_000);
            assert.equal(parsed.spanHz, 960_000);
            assert.ok((parsed.flags & ORCS_FLAG_PEAK_DECIMATED) !== 0);
            assert.ok((parsed.flags & ORCS_FLAG_SIMULATED) !== 0);
            list.push({ seq: parsed.sequence, bytes: data.byteLength, ts: performance.now() });
            if (list.length >= 20) {
              clearTimeout(timeout);
              ws.close();
              resolve(list);
            }
          } catch (err) {
            clearTimeout(timeout);
            ws.close();
            reject(err);
          }
        });
        ws.on('error', (err) => {
          clearTimeout(timeout);
          reject(err);
        });
      },
    );

    for (let i = 1; i < frames.length; i++) {
      assert.equal(frames[i].seq, frames[i - 1].seq + 1, 'Expected contiguous ORCS sequence');
    }
    const elapsedSec = (frames[frames.length - 1].ts - frames[0].ts) / 1000;
    const deliveredFps = (frames.length - 1) / Math.max(0.001, elapsedSec);
    const totalBytes = frames.reduce((acc, f) => acc + f.bytes, 0);
    const kbps = ((totalBytes * 8) / Math.max(0.001, elapsedSec)) / 1000;
    console.log(
      `        evidence: 20 frames (544 B/frame) delivered at ${deliveredFps.toFixed(1)} fps (~${kbps.toFixed(1)} kbps payload, 0 gaps)`,
    );
  });

  await test('WS /api/preview/spectrum/stream enforces same-origin (403) and 2-client limit (503)', async () => {
    // 1) Cross-origin rejected with 403
    const badOriginStatus = await new Promise<number>((resolve, reject) => {
      const ws = new WebSocket('ws://127.0.0.1:3000/api/preview/spectrum/stream', {
        headers: { Origin: 'http://evil.example' },
      });
      ws.on('unexpected-response', (_req, res) => resolve(res.statusCode ?? 0));
      ws.on('open', () => {
        ws.close();
        reject(new Error('Cross-origin WS unexpectedly opened'));
      });
    });
    assert.equal(badOriginStatus, 403);

    // 2) Third concurrent client refused with 503
    const c1 = new WebSocket('ws://127.0.0.1:3000/api/preview/spectrum/stream', {
      headers: { Origin: 'http://127.0.0.1:3000' },
    });
    const c2 = new WebSocket('ws://127.0.0.1:3000/api/preview/spectrum/stream', {
      headers: { Origin: 'http://127.0.0.1:3000' },
    });
    await Promise.all([
      new Promise<void>((res, rej) => { c1.once('open', res); c1.once('error', rej); }),
      new Promise<void>((res, rej) => { c2.once('open', res); c2.once('error', rej); }),
    ]);
    try {
      const thirdStatus = await new Promise<number>((resolve, reject) => {
        const c3 = new WebSocket('ws://127.0.0.1:3000/api/preview/spectrum/stream', {
          headers: { Origin: 'http://127.0.0.1:3000' },
        });
        c3.on('unexpected-response', (_req, res) => resolve(res.statusCode ?? 0));
        c3.on('open', () => {
          c3.close();
          reject(new Error('3rd client unexpectedly opened'));
        });
      });
      assert.equal(thirdStatus, 503);
    } finally {
      c1.close();
      c2.close();
    }
  });

  await test('Existing device fallback routes (GET /api/spectrum 64B & WS /api/audio/stream ORCA v1) remain intact', async () => {
    const specRes = await fetch('http://127.0.0.1:3000/api/spectrum');
    assert.equal(specRes.status, 200);
    const specBuf = new Uint8Array(await specRes.arrayBuffer());
    assert.equal(specBuf.byteLength, 64);

    const audioPacket = await new Promise<Buffer>((resolve, reject) => {
      const ws = new WebSocket('ws://127.0.0.1:3000/api/audio/stream');
      const timer = setTimeout(() => { ws.close(); reject(new Error('ORCA audio timeout')); }, 2000);
      ws.once('message', (data: Buffer) => {
        clearTimeout(timer);
        ws.close();
        resolve(data);
      });
      ws.once('error', (err) => { clearTimeout(timer); reject(err); });
    });
    assert.equal(audioPacket.readUInt32LE(0), 0x4143524f); // "ORCA"
    assert.equal(audioPacket.byteLength, 1952);
  });

  console.log(`\nAll ${passed} browser-DSP prototype integrity & integration tests PASSED.\n`);
}

run().catch((err) => {
  console.error('\nPROTOTYPE BENCHMARK / TEST FAILED:', err);
  process.exit(1);
});
