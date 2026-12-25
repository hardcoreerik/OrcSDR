// Recording sessions without a dongle: the scheduler, the names, the sidecar,
// and a whole session against a fake IQ source writing to a temp folder.
//
//   node --test recorder.test.ts

import { test } from 'node:test';
import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';

import {
  Recorder,
  SIDECAR_FORMAT,
  SpecError,
  buildSidecar,
  compactUtc,
  isRecordingFileName,
  listRecordings,
  planSession,
  recordingBaseName,
  validateSpec,
  type IqSource,
  type SourceStatus,
} from './recorder.ts';
import { bridgeArgsFor, validateRtlTcpSetting } from './recording-routes.ts';

const step = { frequency_hz: 162_475_000, sample_rate_sps: 240_000, gain_tenths_db: 297, seconds: 10 };

test('validateSpec accepts a plain step list and fills defaults', () => {
  const spec = validateSpec({ steps: [{ ...step, gain_tenths_db: undefined }] });
  assert.equal(spec.steps[0].gain_tenths_db, 'auto');
  assert.equal(spec.repeat, undefined);
});

test('validateSpec refuses bad input', () => {
  const bad: unknown[] = [
    null,
    { steps: [] },
    { steps: [{ ...step, frequency_hz: 1_000 }] },
    { steps: [{ ...step, sample_rate_sps: 100_000 }] },
    { steps: [{ ...step, sample_rate_sps: 3_200_000 }] },
    { steps: [{ ...step, sample_rate_sps: 600_000 }] },           // the RTL2832U has no such rate
    { steps: [{ ...step, gain_tenths_db: 900 }] },
    { steps: [{ ...step, seconds: 0 }] },
    { steps: [{ ...step, offset_s: 5 }] },                       // offset without a period
    { steps: [step], repeat: 0 },
    { steps: [step], start_utc: 'tonight' },
    { steps: [{ ...step, seconds: 80 }], period_s: 60 },          // does not fit
    { steps: [{ ...step, offset_s: 30 }, { ...step, offset_s: 35 }], period_s: 90 },  // overlap
  ];
  for (const input of bad) assert.throws(() => validateSpec(input), SpecError, JSON.stringify(input));
});

test('planSession runs the list back to back, repeat times', () => {
  const spec = validateSpec({ steps: [step, { ...step, frequency_hz: 146_800_000 }], repeat: 3 });
  const plan = planSession(spec, 1_000);
  assert.equal(plan.length, 6);
  assert.deepEqual(plan.map((p) => [p.cycle, p.step]), [[0, 0], [0, 1], [1, 0], [1, 1], [2, 0], [2, 1]]);
  assert.ok(plan.every((p) => p.at_ms === null));
});

test('planSession waits for start_utc before the first step', () => {
  const now = Date.parse('2026-12-17T21:00:00Z');
  const plan = planSession(validateSpec({ steps: [step], start_utc: '2026-12-17T22:00:00Z' }), now);
  assert.equal(plan[0].at_ms, Date.parse('2026-12-17T22:00:00Z'));
});

// The c4 cohort timetable: 11 targets, one per 90 s slot from 22:00, 60 s each.
const cohort = {
  name: 'c4',
  start_utc: '2026-12-18T06:00:00Z',  // 22:00 PST
  end_utc: '2026-12-18T08:00:00Z',
  period_s: 990,
  settle_ms: 1000,
  steps: Array.from({ length: 11 }, (_, k) => ({
    label: `slot${k}`,
    frequency_hz: 100_000_000 + k * 1_000_000,
    sample_rate_sps: 240_000,
    gain_tenths_db: 297,
    seconds: 60,
    offset_s: k * 90,
  })),
};

test('planSession lays the slot timetable on the wall clock', () => {
  const t0 = Date.parse(cohort.start_utc);
  const plan = planSession(validateSpec(cohort), t0 - 60_000);
  // 7200 s / 90 s = 80 slots in the two hours.
  assert.equal(plan.length, 80);
  plan.forEach((p, k) => {
    assert.equal(p.at_ms, t0 + k * 90_000, `slot ${k}`);
    assert.equal(p.step, k % 11);
  });
});

test('planSession skips slots already started, without shifting later ones', () => {
  const t0 = Date.parse(cohort.start_utc);
  const now = t0 + 25 * 90_000 + 10_000;  // 10 s into slot 25
  const plan = planSession(validateSpec(cohort), now);
  assert.equal(plan[0].at_ms, t0 + 26 * 90_000);
  assert.equal(plan[0].step, 26 % 11);
  assert.equal(plan[0].cycle, 2);
});

test('planSession honours repeat with a period', () => {
  const t0 = Date.parse(cohort.start_utc);
  const plan = planSession(validateSpec({ ...cohort, end_utc: undefined, repeat: 2 }), t0);
  assert.equal(plan.length, 22);
});

test('names are sortable, safe and accepted by the download route', () => {
  const ms = Date.parse('2026-12-18T06:01:30.250Z');
  assert.equal(compactUtc(ms), '20261218T060130Z');
  const base = recordingBaseName('20261218T060000Z', 7, { ...step, label: 'noaa wx/../x' }, ms);
  assert.equal(base, '20261218T060000Z_007_noaa-wx-..-x_162475000Hz_240000sps_20261218T060130Z');
  assert.ok(isRecordingFileName(`${base.replace('..', '.')}.cu8`));
  assert.ok(!isRecordingFileName('../etc/passwd.cu8'));
  assert.ok(!isRecordingFileName('a/b.cu8'));
  assert.ok(!isRecordingFileName('x.wav'));
});

test('buildSidecar carries the fields the classifier needs', () => {
  const side = buildSidecar({
    file: 'x.cu8',
    step,
    actual: { frequency_hz: 162_475_000, sample_rate_sps: 240_000, gain_tenths_db: 297, gain_manual: true, ppm: 0 },
    startMs: Date.parse('2026-12-18T06:00:00Z'),
    endMs: Date.parse('2026-12-18T06:00:10Z'),
    bytes: 4_800_000 - 2_000,
    sha256: 'ab'.repeat(32),
    overrunBytes: 4096,
    device: { manufacturer: 'HG', product: 'PI AIO V1', serial: '00000001', tuner: 'R820T' },
    session: { id: 's', index: 0, cycle: 0, step: 0 },
    status: 'short',
    host: 'pi',
  });
  assert.equal(side.format, SIDECAR_FORMAT);
  assert.equal(side.center_hz, 162_475_000);
  assert.equal(side.sample_rate_sps, 240_000);
  assert.equal(side.gain_mode, 'manual');
  assert.equal(side.gain_tenths_db, 297);
  assert.equal(side.utc_start, '2026-12-18T06:00:00.000Z');
  assert.equal(side.samples, 2_399_000);
  assert.equal(side.drops.short_samples, 1_000);
  assert.equal(side.drops.ring_overrun_bytes, 4096);
  assert.equal(side.bias_tee, false);
  assert.equal(side.device.serial, '00000001');
});

test('the rtl_tcp setting stays on loopback unless chosen, and only known addresses are allowed', () => {
  assert.deepEqual(bridgeArgsFor({ enabled: false, bind: '127.0.0.1' }), []);
  assert.deepEqual(bridgeArgsFor({ enabled: true, bind: '192.168.1.218' }), ['--rtl-tcp', 'on', '--rtl-tcp-bind', '192.168.1.218']);
  assert.deepEqual(validateRtlTcpSetting({ enabled: true, bind: '10.0.0.7' }, ['10.0.0.7']), { enabled: true, bind: '10.0.0.7' });
  // The rtl_tcp server refuses every-interface, so the setting must not offer it.
  assert.throws(() => validateRtlTcpSetting({ enabled: true, bind: '0.0.0.0' }, ['10.0.0.7']), SpecError);
  assert.throws(() => validateRtlTcpSetting({ enabled: true, bind: '10.9.9.9' }, ['192.168.1.218']), SpecError);
  assert.throws(() => validateRtlTcpSetting({ bind: '127.0.0.1' }, []), SpecError);
});

// A receiver that answers commands and makes a counting byte pattern on demand,
// so the file content is known exactly.
class FakeSource implements IqSource {
  commands: string[] = [];
  freq = 100_000_000;
  rate = 2_048_000;
  gain = 0;
  manual = false;
  overrun = 0;
  counter = 0;
  bias = false;
  client = false;
  accepted = 0;
  refuseRate = false;
  private listeners = new Set<(chunk: Buffer) => void>();
  available() { return true; }
  async refreshStatus(): Promise<SourceStatus> {
    return {
      present: true, manufacturer: 'Fake', product: 'Dongle', serial: 'SN1', tuner: 'R820T',
      frequency_hz: this.freq, sample_rate_sps: this.rate, ppm: 0, gain_tenths_db: this.gain,
      gain_manual: this.manual, bias_tee: this.bias, rtl_tcp: { client_active: this.client, clients_accepted: this.accepted, iq_overrun_bytes: this.overrun },
    };
  }
  command(text: string) {
    this.commands.push(text);
    const [k, v] = text.split('=');
    if (k === 'tune') this.freq = Number(v);
    if (k === 'rate' && !this.refuseRate) this.rate = Number(v);
    if (k === 'gain') this.gain = Number(v);
    if (k === 'gain_mode') this.manual = v === 'manual';
  }
  requestIq(maxBytes: number) {
    const n = Math.min(maxBytes, 3000);
    const buf = Buffer.alloc(n);
    for (let i = 0; i < n; i++) buf[i] = (this.counter + i) & 0xff;
    this.counter += n;
    this.overrun += 0;
    for (const l of this.listeners) l(buf);
  }
  onIq(listener: (chunk: Buffer) => void) {
    this.listeners.add(listener);
    return () => { this.listeners.delete(listener); };
  }
}

async function tempDir(): Promise<string> {
  return await fs.mkdtemp(path.join(os.tmpdir(), 'orcsdr-rec-'));
}

test('a session writes CU8 plus a sidecar whose sha256 matches the file', async () => {
  const dir = await tempDir();
  const source = new FakeSource();
  const rec = new Recorder({ dir, source, pumpIntervalMs: 1, host: 'test', freeBytes: async () => Infinity });
  await rec.start({
    name: 'unit',
    settle_ms: 0,
    steps: [
      { label: 'a', frequency_hz: 162_475_000, sample_rate_sps: 240_000, gain_tenths_db: 297, seconds: 0.05 },
      { label: 'b', frequency_hz: 146_800_000, sample_rate_sps: 250_000, gain_tenths_db: 'auto', seconds: 0.02 },
    ],
  });
  await rec.done();
  const st = rec.status();
  assert.equal(st.state, 'idle');
  assert.equal(st.done, 2, st.last_error);
  assert.deepEqual(st.results.map((r) => r.status), ['complete', 'complete']);

  // Never a bias command, gain mode before gain, rate before tune.
  assert.ok(!source.commands.some((c) => c.startsWith('bias')));
  assert.deepEqual(source.commands.slice(0, 4), ['gain_mode=manual', 'gain=297', 'rate=240000', 'tune=162475000']);
  assert.ok(source.commands.includes('gain_mode=auto'));

  const list = await listRecordings(dir);
  assert.equal(list.length, 2);
  for (const r of st.results) {
    const data = await fs.readFile(path.join(dir, r.file));
    const side = JSON.parse(await fs.readFile(path.join(dir, r.sidecar), 'utf8'));
    assert.equal(data.length, r.bytes);
    assert.equal(side.bytes, data.length);
    assert.equal(side.sha256, crypto.createHash('sha256').update(data).digest('hex'));
    assert.equal(data.length % 2, 0);
    // The bytes are consecutive: nothing dropped or reordered in the writer.
    for (let i = 1; i < data.length; i++) assert.equal(data[i], (data[i - 1] + 1) & 0xff);
  }
  const first = JSON.parse(await fs.readFile(path.join(dir, st.results[0].sidecar), 'utf8'));
  assert.equal(first.center_hz, 162_475_000);
  assert.equal(first.sample_rate_sps, 240_000);
  assert.equal(first.bytes, 0.05 * 240_000 * 2);
  assert.equal(first.device.serial, 'SN1');
  assert.equal(first.session.label, 'a');
  const manifest = JSON.parse(await fs.readFile(path.join(dir, `${st.session_id}.session.json`), 'utf8'));
  assert.equal(manifest.recordings.length, 2);
  await fs.rm(dir, { recursive: true, force: true });
});

test('stop closes the file in progress and keeps it, marked stopped', async () => {
  const dir = await tempDir();
  const source = new FakeSource();
  const rec = new Recorder({ dir, source, pumpIntervalMs: 5, freeBytes: async () => Infinity });
  await rec.start({ settle_ms: 0, steps: [{ ...step, seconds: 30 }], repeat: 3 });
  while (rec.status().state !== 'recording') await new Promise((r) => setTimeout(r, 5));
  await new Promise((r) => setTimeout(r, 50));
  const st = await rec.stop();
  assert.equal(st.done, 1);
  assert.equal(st.results[0].status, 'stopped');
  const data = await fs.readFile(path.join(dir, st.results[0].file));
  assert.ok(data.length > 0);
  const side = JSON.parse(await fs.readFile(path.join(dir, st.results[0].sidecar), 'utf8'));
  assert.equal(side.sha256, crypto.createHash('sha256').update(data).digest('hex'));
  assert.ok(side.drops.short_samples > 0);
  await fs.rm(dir, { recursive: true, force: true });
});

test('a receiver with the bias tee on is refused', async () => {
  const dir = await tempDir();
  const source = new FakeSource();
  source.bias = true;
  const rec = new Recorder({ dir, source, pumpIntervalMs: 1, freeBytes: async () => Infinity });
  await rec.start({ settle_ms: 0, steps: [{ ...step, seconds: 0.01 }] });
  await rec.done();
  assert.equal(rec.status().results[0].status, 'failed');
  assert.match(rec.status().last_error, /bias tee/);
  await fs.rm(dir, { recursive: true, force: true });
});

test('start refuses a second session and a full disk', async () => {
  const dir = await tempDir();
  const rec = new Recorder({ dir, source: new FakeSource(), pumpIntervalMs: 5, freeBytes: async () => 0 });
  await assert.rejects(rec.start({ steps: [step] }), /disk/);
  const rec2 = new Recorder({ dir, source: new FakeSource(), pumpIntervalMs: 5, freeBytes: async () => Infinity });
  await rec2.start({ settle_ms: 0, steps: [{ ...step, seconds: 5 }] });
  await assert.rejects(rec2.start({ steps: [step] }), /already running/);
  await rec2.stop();
  await fs.rm(dir, { recursive: true, force: true });
});

const recording = async (rec: Recorder) => {
  while (rec.status().state !== 'recording') await new Promise((r) => setTimeout(r, 2));
};

test('two starts at the same moment make one session', async () => {
  const dir = await tempDir();
  const rec = new Recorder({ dir, source: new FakeSource(), pumpIntervalMs: 5, freeBytes: async () => Infinity });
  const spec = { settle_ms: 0, steps: [{ ...step, seconds: 5 }] };
  const both = await Promise.allSettled([rec.start(spec), rec.start(spec)]);
  assert.deepEqual(both.map((r) => r.status), ['fulfilled', 'rejected']);
  await rec.stop();
  // A start that failed leaves the recorder free.
  await assert.rejects(rec.start({ steps: [] }), SpecError);
  assert.equal(rec.busy(), false);
  await fs.rm(dir, { recursive: true, force: true });
});

test('a write error fails the step and ends the session, not the server', async () => {
  const dir = await tempDir();
  let writes = 0;
  let finished = 0;
  const rec = new Recorder({
    dir, source: new FakeSource(), pumpIntervalMs: 1, freeBytes: async () => Infinity,
    onFinished: () => { finished += 1; },
    openFile: async () => ({
      write: (async (b: Buffer) => {
        writes += 1;
        if (writes > 2) throw new Error('ENOSPC: no space left on device');
        return { bytesWritten: b.length, buffer: b };
      }) as never,
      close: async () => {},
    }),
  });
  await rec.start({ settle_ms: 0, steps: [{ ...step, seconds: 5 }, step] });
  await rec.done();
  const st = rec.status();
  assert.deepEqual(st.results.map((r) => r.status), ['failed']);
  assert.match(st.last_error, /ENOSPC/);
  assert.equal(finished, 1);
  await fs.rm(dir, { recursive: true, force: true });
});

test('a short write is finished, not lost', async () => {
  const dir = await tempDir();
  const parts: Buffer[] = [];
  const rec = new Recorder({
    dir, source: new FakeSource(), pumpIntervalMs: 1, freeBytes: async () => Infinity,
    openFile: async (file) => {
      await fs.writeFile(file, '');
      return {
        write: (async (b: Buffer, at: number) => {
          const part = Buffer.from(b.subarray(at, at + 1000));
          parts.push(part);
          return { bytesWritten: part.length, buffer: b };
        }) as never,
        close: async () => {},
      };
    },
  });
  await rec.start({ settle_ms: 0, steps: [{ ...step, seconds: 0.02 }] });
  await rec.done();
  const [r] = rec.status().results;
  assert.equal(r.status, 'complete', rec.status().last_error);
  assert.equal(crypto.createHash('sha256').update(Buffer.concat(parts)).digest('hex'), r.sha256);
  await fs.rm(dir, { recursive: true, force: true });
});

test('a disk that fills up stops the step cleanly and ends the session', async () => {
  const dir = await tempDir();
  let free = Infinity;
  const rec = new Recorder({ dir, source: new FakeSource(), pumpIntervalMs: 5, freeBytes: async () => free, checkIntervalMs: 20 });
  await rec.start({ settle_ms: 0, steps: [{ ...step, seconds: 30 }, step] });
  await recording(rec);
  free = 1000;
  await rec.done();
  const st = rec.status();
  assert.deepEqual(st.results.map((r) => r.status), ['stopped']);
  assert.match(st.last_error, /disk space/);
  await fs.rm(dir, { recursive: true, force: true });
});

test('a receiver that did not take the rate or frequency fails the step', async () => {
  const dir = await tempDir();
  const source = new FakeSource();
  source.refuseRate = true;
  const rec = new Recorder({ dir, source, pumpIntervalMs: 1, freeBytes: async () => Infinity });
  await rec.start({ settle_ms: 0, steps: [{ ...step, seconds: 0.01 }] });
  await rec.done();
  assert.equal(rec.status().results[0].status, 'failed');
  assert.match(rec.status().last_error, /2048000 S\/s, not 240000/);
  await fs.rm(dir, { recursive: true, force: true });
});

test('a retune or an rtl_tcp client during a step fails it', async () => {
  const faults: Array<[string, RegExp, (s: FakeSource) => void]> = [
    ['retune', /on 99000000 Hz, not 162475000 Hz/, (s) => { s.freq = 99_000_000; }],
    ['client', /rtl_tcp client/, (s) => { s.client = true; }],
    ['client that already left', /rtl_tcp client/, (s) => { s.accepted += 1; }],
  ];
  for (const [name, message, change] of faults) {
    const dir = await tempDir();
    const source = new FakeSource();
    const rec = new Recorder({ dir, source, pumpIntervalMs: 5, freeBytes: async () => Infinity, checkIntervalMs: 20 });
    await rec.start({ settle_ms: 0, steps: [{ ...step, seconds: 30 }] });
    await recording(rec);
    await new Promise((r) => setTimeout(r, 20));
    change(source);
    await rec.done();
    assert.equal(rec.status().results[0].status, 'failed', name);
    assert.match(rec.status().last_error, message, name);
    assert.equal((await listRecordings(dir)).length, 0, name);
    await fs.rm(dir, { recursive: true, force: true });
  }
});

test('a source that needs longer to settle gets it', async () => {
  const dir = await tempDir();
  const source: IqSource = new FakeSource();
  source.minSettleMs = () => 150;
  const rec = new Recorder({ dir, source, pumpIntervalMs: 1, freeBytes: async () => Infinity });
  const t0 = Date.now();
  await rec.start({ settle_ms: 0, steps: [{ ...step, seconds: 0.01 }] });
  await rec.done();
  assert.ok(Date.now() - t0 >= 145);
  await fs.rm(dir, { recursive: true, force: true });
});

test('the bridge reader splits lines on NUL too, as the real bridge ends IQ lines with one', async () => {
  const { ReceiverBridge } = await import('./receiver.ts');
  const bridge = new ReceiverBridge();
  const feed = (s: string) => (bridge as unknown as { onData(b: Buffer): void }).onData(Buffer.from(s, 'latin1'));
  const iq = Buffer.from([1, 2, 3, 4, 5, 6]).toString('base64');
  // An IQ line ended by NUL, then a status line ended by "\n" plus write_line's NUL,
  // split across two reads in the middle of the JSON.
  feed(`IQ ${iq}\x00{"present":true,"frequency_hz":1624`);
  feed(`75000}\n\x00`);
  assert.equal(bridge.status()?.frequency_hz, 162475000);
  assert.deepEqual([...bridge.readIq(1024)], [1, 2, 3, 4, 5, 6]);
});
