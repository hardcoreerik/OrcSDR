// The live spectrum pulls only while somebody looks, shares one frame between
// viewers, and shows nothing when there is no IQ.

import { test } from 'node:test';
import assert from 'node:assert/strict';

import { LiveSpectrum } from './live-spectrum.ts';
import { SimBackend } from './sim-backend.ts';

// The simulator's signal: one carrier 25 kHz above the centre. It is asked for IQ
// like the bridge, so `requests` counts the pulls.
function radio() {
  const source = new SimBackend();
  const listeners: Array<(b: Buffer) => void> = [];
  const r = {
    hasIq: true,
    requests: 0,
    sending: true,
    running: () => true,
    status: () => ({ sample_rate_sps: 240_000 }) as never,
    requestIq: () => {
      r.requests += 1;
      if (r.sending) for (const l of listeners) l(source.generate(5000));
    },
    onIq: (l: (b: Buffer) => void) => {
      listeners.push(l);
      return () => {};
    },
  };
  return r;
}

const wait = (ms: number) => new Promise((r) => setTimeout(r, ms));

test('no viewer, no pull; the first look starts it and it stops after the last', async () => {
  let now = 0;
  const r = radio();
  const live = new LiveSpectrum(r, () => now);
  await wait(120);
  assert.equal(r.requests, 0);

  assert.ok(live.bins(64, 240_000, 240_000).every((v) => v === 0), 'nothing yet, so nothing shown');
  assert.equal(live.levelDbfs(), null);
  await wait(200);
  const bins = live.bins(64, 240_000, 240_000);
  // 25 kHz of 240 kHz is 6.7 of 64 bins right of the middle.
  const peak = bins.indexOf(Math.max(...bins));
  assert.ok(peak >= 37 && peak <= 40, `peak in bin ${peak}`);
  // The carrier is 30 of 127.5: about -12.6 dBFS.
  const level = live.levelDbfs();
  assert.ok(level !== null && level > -14 && level < -11, String(level));

  now += 6000;
  await wait(120);
  assert.equal(live.pulling(), false);
  const requests = r.requests;
  await wait(120);
  assert.equal(r.requests, requests);
});

test('viewers share a frame, and a receiver that goes quiet blanks it', async () => {
  let now = 0;
  const r = radio();
  const live = new LiveSpectrum(r, () => now);
  live.window();
  await wait(120);
  r.sending = false;
  const a = live.bins(64, 240_000, 240_000);
  assert.ok(a.some((v) => v > 0));
  assert.equal(live.bins(64, 240_000, 240_000), a);
  now += 3500;
  assert.ok(live.bins(64, 240_000, 240_000).every((v) => v === 0));
  live.stop();
});
