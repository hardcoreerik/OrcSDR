import test from 'node:test';
import assert from 'node:assert/strict';
import {
  SPECTRUM_VIEW_MODES,
  binToFreqHz,
  computeNoiseFloorNorm,
  detectSpectrumPeaks,
  freqToSpanRatio,
  normToApproxDbfs,
} from './fmSpectrumUtils';

test('spectrum view modes cover all 5 distinct visualizations', () => {
  assert.equal(SPECTRUM_VIEW_MODES.length, 5);
  const ids = SPECTRUM_VIEW_MODES.map((m) => m.id);
  assert.deepEqual(ids, ['split', 'persistence', 'terrain', 'bars', 'dual']);
});

test('binToFreqHz and freqToSpanRatio round-trip accurately', () => {
  const centerHz = 89_700_000;
  const spanHz = 960_000;
  assert.equal(binToFreqHz(0, 64, centerHz, spanHz), 89_220_000);
  assert.equal(binToFreqHz(63, 64, centerHz, spanHz), 90_180_000);
  const midRatio = freqToSpanRatio(89_700_000, centerHz, spanHz);
  assert.equal(midRatio, 0.5);
  assert.equal(freqToSpanRatio(105_000_000, centerHz, spanHz), null);
});

test('computeNoiseFloorNorm ignores strong narrow peaks and tracks baseline', () => {
  const bins = new Float32Array(64).fill(0.12);
  bins[31] = 0.85;
  bins[32] = 0.92;
  bins[33] = 0.84;
  assert.equal(Math.round(computeNoiseFloorNorm(bins) * 100), 12);
  assert.equal(normToApproxDbfs(0), -90);
  assert.equal(normToApproxDbfs(1), -6);
});

test('detectSpectrumPeaks isolates distinct carriers and attaches station labels', () => {
  const bins = new Float32Array(64).fill(0.1);
  // Center peak at bin 32 (~89.7 MHz)
  bins[31] = 0.65;
  bins[32] = 0.9;
  bins[33] = 0.65;
  // Neighbor peak at bin 12 (~89.4 MHz)
  bins[11] = 0.4;
  bins[12] = 0.58;
  bins[13] = 0.39;

  const peaks = detectSpectrumPeaks({
    bins,
    centerHz: 89_700_000,
    spanHz: 960_000,
    stationHints: [{ frequencyHz: 89_700_000, label: 'KLCC', tag: 'HD' }],
  });

  assert.equal(peaks.length, 2);
  assert.equal(peaks[0].binIndex, 12);
  assert.equal(peaks[1].binIndex, 32);
  assert.equal(peaks[1].stationLabel, 'KLCC');
  assert.equal(peaks[1].stationTag, 'HD');
  assert.equal(peaks[1].deltaKhz, 0);
});
