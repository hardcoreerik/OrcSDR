import test from 'node:test';
import assert from 'node:assert/strict';
import {
  FM_REGIONS,
  RDS_LOG_MAX_ENTRIES,
  appendRdsLogEntry,
  decodeRbdsCallsignFromPi,
  dialRatioToFreqHz,
  evaluateFmPipelineHealth,
  formatFmMhz,
  formatGainReadout,
  freqToDialRatio,
  relativeSignalPercent,
  signalMeterSegments,
  snapGainTenthDb,
} from './fmBroadcast';

test('FM dial ratio and frequency snapping adhere to regional rasters', () => {
  const us = FM_REGIONS.us;
  assert.equal(freqToDialRatio(87_900_000, us), 0);
  assert.equal(freqToDialRatio(107_900_000, us), 1);
  // Midpoint of 87.9..107.9 is 97.9 MHz (odd-tenth US FM channel)
  assert.equal(dialRatioToFreqHz(0.5, us), 97_900_000);
  // Slight offset snaps cleanly to odd tenth
  assert.equal(dialRatioToFreqHz(0.09, us), 89_700_000);

  const eu = FM_REGIONS.eu;
  assert.equal(dialRatioToFreqHz(0, eu), 87_500_000);
  assert.equal(dialRatioToFreqHz(1, eu), 108_000_000);
  assert.equal(formatFmMhz(96_100_000), '96.1');
  assert.equal(formatFmMhz(null), '—');
});

test('NRSC-4-B RBDS PI hex decoder resolves valid K/W callsigns and rejects out-of-range codes', () => {
  // 0x1000 -> KAAA, 0x54A7 -> KZZZ
  assert.equal(decodeRbdsCallsignFromPi('1000'), 'KAAA');
  assert.equal(decodeRbdsCallsignFromPi('54A7'), 'KZZZ');
  // 0x54A8 -> WAAA, 0x994F -> WZZZ
  assert.equal(decodeRbdsCallsignFromPi('54A8'), 'WAAA');
  assert.equal(decodeRbdsCallsignFromPi('0x994f'), 'WZZZ');
  // Simulated KLCC PI 2C4E -> deterministic 4-letter K callsign
  const klccDecoded = decodeRbdsCallsignFromPi('2C4E');
  assert.ok(klccDecoded && /^K[A-Z]{3}$/.test(klccDecoded));
  // Out of NA callsign range or malformed returns null
  assert.equal(decodeRbdsCallsignFromPi('0000'), null);
  assert.equal(decodeRbdsCallsignFromPi('A100'), null);
  assert.equal(decodeRbdsCallsignFromPi('ZZZZ'), null);
  assert.equal(decodeRbdsCallsignFromPi(''), null);
});

test('RTL-SDR gain snapper and gain readout avoid text collisions and detect clipping', () => {
  assert.equal(snapGainTenthDb(36), 37);
  assert.equal(snapGainTenthDb(281), 280);
  assert.equal(snapGainTenthDb(520), 496);

  const smart = formatGainReadout({
    gainAuto: true,
    gainTenthDb: 37,
    clippingPercent: 0,
  });
  assert.equal(smart.label, 'SMART');
  assert.equal(smart.valueText, '3.7 dB');
  assert.equal(smart.tone, 'nominal');

  const clip = formatGainReadout({
    gainAuto: false,
    gainTenthDb: 480,
    clippingPercent: 1.42,
  });
  assert.equal(clip.label, 'OVERLOAD');
  assert.equal(clip.valueText, 'CLIP 1.42%');
  assert.equal(clip.tone, 'clip');
});

test('RF signal level and pipeline health evaluator classify nominal, caution, critical, and unavailable states', () => {
  assert.equal(relativeSignalPercent(-90), 0);
  assert.equal(relativeSignalPercent(0), 100);
  assert.equal(signalMeterSegments(-46, 12), 0);
  assert.equal(signalMeterSegments(-4, 12), 12);

  const nominal = evaluateFmPipelineHealth({
    running: true,
    rtlReady: true,
    effectiveSps: 2_559_100,
    targetSps: 2_560_000,
    usbOverruns: 0,
    consumerDrops: 0,
    audioUnderruns: 0,
    dspPercent: 66,
    ringPressurePercent: -1,
    clippingPercent: 0,
  });
  assert.equal(nominal.overall, 'nominal');
  assert.equal(nominal.ringSeverity, 'unavailable');
  assert.equal(nominal.sampleRatePct, 100);

  const degraded = evaluateFmPipelineHealth({
    running: true,
    rtlReady: true,
    effectiveSps: 800_000,
    targetSps: 960_000,
    usbOverruns: 12,
    consumerDrops: 0,
    audioUnderruns: 0,
    dspPercent: 91,
    ringPressurePercent: 88,
    clippingPercent: 0,
  });
  assert.equal(degraded.overall, 'critical');
  assert.equal(degraded.overallLabel, 'DEGRADED');
});

test('RDS session history deduplicates identical entries and bounds to max length', () => {
  let log = appendRdsLogEntry([], {
    timestamp: '12:00:01',
    frequencyHz: 89_700_000,
    ps: 'KLCC',
    rt: 'Public Radio',
    pi: '2C4E',
    pty: 'Public',
  });
  assert.equal(log.length, 1);

  // Duplicate consecutive snapshot ignored
  log = appendRdsLogEntry(log, {
    timestamp: '12:00:02',
    frequencyHz: 89_700_000,
    ps: 'KLCC',
    rt: 'Public Radio',
    pi: '2C4E',
    pty: 'Public',
  });
  assert.equal(log.length, 1);

  // Bounded cap enforced
  for (let i = 0; i < 40; i++) {
    log = appendRdsLogEntry(log, {
      timestamp: `12:00:${String(i).padStart(2, '0')}`,
      frequencyHz: 88_100_000 + i * 200_000,
      ps: `ST${i}`,
      rt: `Station ${i}`,
      pi: '1000',
      pty: 'Rock',
    });
  }
  assert.equal(log.length, RDS_LOG_MAX_ENTRIES);
});
