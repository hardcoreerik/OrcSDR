import test from 'node:test';
import assert from 'node:assert/strict';
import {
  FIRMWARE_HEADER_SUBTITLES,
  FIRMWARE_PALETTE,
  computeBatterySegments,
  getFirmwareHeaderSubtitle,
} from './firmwareTheme';

test('firmware header subtitles match canonical Tab5 TFT dashboard titles', () => {
  assert.equal(getFirmwareHeaderSubtitle('home'), 'HOME');
  assert.equal(getFirmwareHeaderSubtitle('fm'), 'FM BROADCAST');
  assert.equal(getFirmwareHeaderSubtitle('cb'), 'CB SCANNER');
  assert.equal(getFirmwareHeaderSubtitle('shortwave'), 'SHORTWAVE EXPLORER');
  assert.equal(getFirmwareHeaderSubtitle('pocsag'), 'POCSAG/FLEX MONITOR');
  assert.equal(getFirmwareHeaderSubtitle('digital_voice'), 'DIGITAL VOICE');
  assert.equal(Object.keys(FIRMWARE_HEADER_SUBTITLES).length, 24);
  assert.equal(FIRMWARE_PALETTE.bg, '#000000');
});

test('computeBatterySegments maps battery percentages and unknown headless -1 cleanly', () => {
  assert.deepEqual(computeBatterySegments(-1), {
    valid: false,
    percent: null,
    lit: 0,
    total: 4,
    tone: 'muted',
  });
  assert.deepEqual(computeBatterySegments(98), {
    valid: true,
    percent: 98,
    lit: 4,
    total: 4,
    tone: 'green',
  });
  assert.deepEqual(computeBatterySegments(28), {
    valid: true,
    percent: 28,
    lit: 1,
    total: 4,
    tone: 'amber',
  });
  assert.deepEqual(computeBatterySegments(10), {
    valid: true,
    percent: 10,
    lit: 1,
    total: 4,
    tone: 'red',
  });
  assert.deepEqual(computeBatterySegments(0), {
    valid: true,
    percent: 0,
    lit: 0,
    total: 4,
    tone: 'red',
  });
});
