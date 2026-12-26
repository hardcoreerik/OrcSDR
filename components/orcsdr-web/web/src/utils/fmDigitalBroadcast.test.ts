import test from 'node:test';
import assert from 'node:assert/strict';
import {
  DAB_BAND_III_CHANNELS,
  DAB_ENSEMBLE_BANDWIDTH_HZ,
  DAB_MAX_CAPACITY_UNITS,
  NRSC5_PRIMARY_INNER_HZ,
  NRSC5_PRIMARY_OUTER_HZ,
  dabCapacityUtilizationPct,
  evaluateDabSnrSeverity,
  evaluateHdMerSeverity,
  findDabChannel,
  formatBerScientific,
  formatDabMhz,
} from './fmDigitalBroadcast';

test('DAB Band III table contains all 38 ETSI EN 300 401 blocks with exact frequencies', () => {
  assert.equal(DAB_BAND_III_CHANNELS.length, 38);
  assert.equal(findDabChannel('5A')?.frequencyHz, 174_928_000);
  assert.equal(findDabChannel('11d')?.frequencyHz, 222_064_000);
  assert.equal(findDabChannel('12B')?.frequencyHz, 225_648_000);
  assert.equal(findDabChannel('13F')?.frequencyHz, 239_200_000);
  assert.equal(findDabChannel('14A'), null);
  assert.equal(formatDabMhz(222_064_000), '222.064');
  assert.equal(DAB_ENSEMBLE_BANDWIDTH_HZ, 1_536_000);
});

test('NRSC-5 HD Radio sideband geometry and MER/BER evaluators behave accurately', () => {
  assert.ok(NRSC5_PRIMARY_INNER_HZ > 120_000 && NRSC5_PRIMARY_OUTER_HZ < 200_000);
  assert.equal(evaluateHdMerSeverity(15.2), 'nominal');
  assert.equal(evaluateHdMerSeverity(10.4), 'caution');
  assert.equal(evaluateHdMerSeverity(6.1), 'critical');
  assert.equal(evaluateHdMerSeverity(null), 'unavailable');
  assert.equal(formatBerScientific(0.00042), '4.2e-4');
  assert.equal(formatBerScientific(null), '—');
});

test('DAB+ capacity unit utilization and SNR severity clamp cleanly', () => {
  assert.equal(DAB_MAX_CAPACITY_UNITS, 864);
  assert.equal(dabCapacityUtilizationPct(432), 50);
  assert.equal(dabCapacityUtilizationPct(1000), 100);
  assert.equal(dabCapacityUtilizationPct(0), 0);
  assert.equal(evaluateDabSnrSeverity(16.5), 'nominal');
  assert.equal(evaluateDabSnrSeverity(9.0), 'caution');
  assert.equal(evaluateDabSnrSeverity(5.2), 'critical');
  assert.equal(evaluateDabSnrSeverity(null), 'unavailable');
});
