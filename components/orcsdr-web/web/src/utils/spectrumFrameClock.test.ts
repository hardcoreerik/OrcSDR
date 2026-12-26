import test from 'node:test';
import assert from 'node:assert/strict';
import {
  SpectrumInterpolator,
  WaterfallScrollAccumulator,
  dtDecayFactor,
  expSmoothingAlpha,
} from './spectrumFrameClock';
import {
  WATERFALL_PALETTES,
  getWaterfallPaletteLut,
  waterfallRgb,
  waterfallScrollPxPerSec,
} from './waterfallPalettes';

test('SpectrumInterpolator glides smoothly across a 250ms hardware poll window without bursting or freezing', () => {
  const interp = new SpectrumInterpolator(64, 250);
  const out = new Float32Array(64);

  const frame0 = new Float32Array(64).fill(0.1);
  const frame1 = new Float32Array(64).fill(0.9);

  interp.pushSnapshot(frame0, 1000);
  interp.sample(1000, out);
  assert.ok(Math.abs(out[0] - 0.1) < 1e-5);

  interp.pushSnapshot(frame1, 1250);

  // Sample at 60 FPS checkpoints across the 250 ms segment
  const samples: number[] = [];
  for (const t of [1250, 1300, 1350, 1400, 1450, 1500]) {
    interp.sample(t, out);
    samples.push(out[0]);
  }

  // Strictly monotonically increasing across the full window (no early freeze!)
  for (let i = 1; i < samples.length; i++) {
    assert.ok(
      samples[i] > samples[i - 1],
      `expected monotonic glide at step ${i}: ${samples[i - 1]} -> ${samples[i]}`,
    );
  }
  // At midpoint (1375ms -> 50% of ~262ms), value should be near midpoint (~0.48), NOT already frozen at 0.9
  interp.sample(1375, out);
  assert.ok(out[0] > 0.35 && out[0] < 0.65, `expected smooth midpoint, got ${out[0]}`);
});

test('SpectrumInterpolator adapts cadence automatically when switching to 30Hz stream', () => {
  const interp = new SpectrumInterpolator(64, 250);
  const binA = new Uint8Array(64).fill(50);
  const binB = new Uint8Array(64).fill(200);

  let now = 0;
  for (let k = 0; k < 15; k++) {
    interp.pushSnapshot(k % 2 === 0 ? binA : binB, now, { isUint8: true });
    now += 33.33;
  }

  assert.ok(
    interp.getEstimatedCadenceMs() < 55,
    `expected cadence to adapt toward ~33ms, got ${interp.getEstimatedCadenceMs()}`,
  );
});

test('expSmoothingAlpha and dtDecayFactor are frame-rate independent', () => {
  // Two 16.67ms steps must equal one 33.33ms step
  const a16 = expSmoothingAlpha(16.6667, 80);
  const a33 = expSmoothingAlpha(33.3334, 80);
  const twoStepsRemaining = (1 - a16) * (1 - a16);
  const oneStepRemaining = 1 - a33;
  assert.ok(Math.abs(twoStepsRemaining - oneStepRemaining) < 1e-6);

  const d16 = dtDecayFactor(0.992, 16.6667);
  const d33 = dtDecayFactor(0.992, 33.3334);
  assert.ok(Math.abs(d16 * d16 - d33) < 1e-6);
});

test('WaterfallScrollAccumulator delivers steady per-frame scroll rows without 100ms jumps', () => {
  const acc = new WaterfallScrollAccumulator();
  let totalRows = 0;
  let maxSingleStep = 0;

  // Simulate 60 frames (1 second at 60 Hz) in FAST mode (60 px/sec -> 1 px every frame)
  const fastSpeed = waterfallScrollPxPerSec('FAST');
  for (let f = 0; f < 60; f++) {
    const rows = acc.advance(16.6667, fastSpeed);
    totalRows += rows;
    maxSingleStep = Math.max(maxSingleStep, rows);
  }
  assert.equal(totalRows, 60);
  assert.equal(maxSingleStep, 1);
});

test('getWaterfallPaletteLut matches waterfallRgb across all 7 palettes', () => {
  for (const pal of WATERFALL_PALETTES) {
    const lut = getWaterfallPaletteLut(pal);
    assert.equal(lut.length, 256 * 4);
    for (const idx of [0, 64, 128, 192, 255]) {
      const [r, g, b] = waterfallRgb(pal, idx / 255);
      assert.equal(lut[idx * 4], r);
      assert.equal(lut[idx * 4 + 1], g);
      assert.equal(lut[idx * 4 + 2], b);
      assert.equal(lut[idx * 4 + 3], 255);
    }
  }
});
