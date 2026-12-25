// Recording sessions: raw IQ from the receiver bridge to CU8 files on the Pi.
//
// A session is a list of steps (centre frequency, sample rate, gain, seconds).
// It runs once, a number of times, or on a repeating wall-clock period where each
// step can sit at a fixed offset inside the period (the shared slot timetable a
// crossed-receiver capture uses). Each recording is two files:
//
//   <name>.cu8   interleaved unsigned 8-bit I/Q, exactly as the RTL2832U sends it
//   <name>.json  the sidecar: centre, rate, gain, UTC start, device, sha256, drops
//
// Receive-only. A session never touches the bias tee.
//
// The plan, the names and the sidecar are plain functions so they can be tested
// without a dongle; the Recorder class runs a plan against an IqSource, which the
// web server backs with the bridge and the tests back with a fake.

import crypto from 'node:crypto';
import fs from 'node:fs';
import fsp from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';

import { isSupportedRate } from './receiver-backend.ts';

export const SIDECAR_FORMAT = 'orcsdr-iq-recording/1';

// Limits. A Pi 4 bridge comfortably moves 2.4 MS/s over the loopback line socket;
// above that the RTL2832U itself drops samples.
export const MIN_RATE_SPS = 225_001;
export const MAX_RATE_SPS = 2_560_000;
// The same range the console tunes. What a given dongle can do is the receiver's
// call: a step it did not tune to fails instead of being recorded under a wrong name.
export const MIN_FREQ_HZ = 24_000;
export const MAX_FREQ_HZ = 1_766_000_000;
export const MAX_STEP_SECONDS = 3600;
export const MAX_STEPS = 64;
export const MAX_REPEATS = 1000;
export const DEFAULT_SETTLE_MS = 1000;
// Refuse to start, and stop a running step, below this much free disk.
export const MIN_FREE_BYTES = 256 * 1024 * 1024;

export interface SessionStep {
  label?: string;
  frequency_hz: number;
  sample_rate_sps: number;
  // Tenths of a dB, as the bridge takes it; 'auto' is tuner AGC.
  gain_tenths_db: number | 'auto';
  seconds: number;
  // Seconds from the start of each period. Only with period_s: the step waits
  // for its offset instead of running straight after the one before.
  offset_s?: number;
}

export interface SessionSpec {
  name?: string;
  steps: SessionStep[];
  // How many times to run the list. 1 when absent.
  repeat?: number;
  // A repeating schedule: every period starts at start_utc + k * period_s.
  period_s?: number;
  // ISO-8601. With period_s, the epoch of period 0 (periods already past are
  // skipped); without it, the session waits for this time before step 1.
  start_utc?: string;
  // Stop the whole session at this time even if steps are left.
  end_utc?: string;
  settle_ms?: number;
}

export interface PlannedRecording {
  index: number;      // running count across the session
  cycle: number;      // which pass through the list
  step: number;       // index into steps
  // Wall-clock start in ms, or null for "as soon as the previous one is done".
  at_ms: number | null;
  spec: SessionStep;
}

export class SpecError extends Error {}

function isFiniteNumber(v: unknown): v is number {
  return typeof v === 'number' && Number.isFinite(v);
}

function parseUtc(text: string | undefined, field: string): number | null {
  if (text === undefined) return null;
  const ms = Date.parse(text);
  if (!Number.isFinite(ms)) throw new SpecError(`${field} is not a date`);
  return ms;
}

// Checks a spec from the network and returns a clean copy. Throws SpecError
// with a message the page can show.
export function validateSpec(input: unknown): SessionSpec {
  if (input === null || typeof input !== 'object') throw new SpecError('spec must be an object');
  const raw = input as Record<string, unknown>;
  if (!Array.isArray(raw.steps) || raw.steps.length === 0) throw new SpecError('steps must be a non-empty list');
  if (raw.steps.length > MAX_STEPS) throw new SpecError(`at most ${MAX_STEPS} steps`);

  const steps: SessionStep[] = raw.steps.map((s: unknown, i: number) => {
    if (s === null || typeof s !== 'object') throw new SpecError(`step ${i + 1} must be an object`);
    const st = s as Record<string, unknown>;
    const where = `step ${i + 1}`;
    if (!isFiniteNumber(st.frequency_hz) || st.frequency_hz < MIN_FREQ_HZ || st.frequency_hz > MAX_FREQ_HZ) {
      throw new SpecError(`${where}: frequency_hz must be ${MIN_FREQ_HZ}..${MAX_FREQ_HZ}`);
    }
    if (!isFiniteNumber(st.sample_rate_sps) || st.sample_rate_sps < MIN_RATE_SPS || st.sample_rate_sps > MAX_RATE_SPS) {
      throw new SpecError(`${where}: sample_rate_sps must be ${MIN_RATE_SPS}..${MAX_RATE_SPS}`);
    }
    if (!isSupportedRate(Math.round(st.sample_rate_sps))) {
      throw new SpecError(`${where}: the receiver has no sample rate between 300000 and 900001`);
    }
    let gain: number | 'auto';
    if (st.gain_tenths_db === 'auto' || st.gain_tenths_db === undefined) {
      gain = 'auto';
    } else if (isFiniteNumber(st.gain_tenths_db) && st.gain_tenths_db >= 0 && st.gain_tenths_db <= 600) {
      gain = Math.round(st.gain_tenths_db);
    } else {
      throw new SpecError(`${where}: gain_tenths_db must be 0..600 or "auto"`);
    }
    if (!isFiniteNumber(st.seconds) || st.seconds <= 0 || st.seconds > MAX_STEP_SECONDS) {
      throw new SpecError(`${where}: seconds must be >0 and <=${MAX_STEP_SECONDS}`);
    }
    const out: SessionStep = {
      frequency_hz: Math.round(st.frequency_hz),
      sample_rate_sps: Math.round(st.sample_rate_sps),
      gain_tenths_db: gain,
      seconds: st.seconds,
    };
    if (st.label !== undefined) {
      if (typeof st.label !== 'string' || st.label.length > 40) throw new SpecError(`${where}: label too long`);
      out.label = st.label;
    }
    if (st.offset_s !== undefined) {
      if (!isFiniteNumber(st.offset_s) || st.offset_s < 0) throw new SpecError(`${where}: offset_s must be >=0`);
      out.offset_s = st.offset_s;
    }
    return out;
  });

  const spec: SessionSpec = { steps };
  if (raw.name !== undefined) {
    if (typeof raw.name !== 'string' || raw.name.length > 40) throw new SpecError('name too long');
    spec.name = raw.name;
  }
  if (raw.repeat !== undefined) {
    if (!isFiniteNumber(raw.repeat) || raw.repeat < 1 || raw.repeat > MAX_REPEATS || !Number.isInteger(raw.repeat)) {
      throw new SpecError(`repeat must be 1..${MAX_REPEATS}`);
    }
    spec.repeat = raw.repeat;
  }
  if (raw.settle_ms !== undefined) {
    if (!isFiniteNumber(raw.settle_ms) || raw.settle_ms < 0 || raw.settle_ms > 10_000) {
      throw new SpecError('settle_ms must be 0..10000');
    }
    spec.settle_ms = raw.settle_ms;
  }
  if (raw.start_utc !== undefined) {
    if (typeof raw.start_utc !== 'string') throw new SpecError('start_utc must be a string');
    parseUtc(raw.start_utc, 'start_utc');
    spec.start_utc = raw.start_utc;
  }
  if (raw.end_utc !== undefined) {
    if (typeof raw.end_utc !== 'string') throw new SpecError('end_utc must be a string');
    parseUtc(raw.end_utc, 'end_utc');
    spec.end_utc = raw.end_utc;
  }
  if (raw.period_s !== undefined) {
    if (!isFiniteNumber(raw.period_s) || raw.period_s <= 0) throw new SpecError('period_s must be >0');
    spec.period_s = raw.period_s;
    const settle = (spec.settle_ms ?? DEFAULT_SETTLE_MS) / 1000;
    // Steps inside a period must fit and must not overlap.
    let cursor = 0;
    for (const [i, st] of steps.entries()) {
      const begin = st.offset_s ?? cursor;
      if (begin < cursor - 1e-9) throw new SpecError(`step ${i + 1} starts before step ${i} ends`);
      cursor = begin + st.seconds + settle;
    }
    if (cursor - settle > spec.period_s + 1e-9) throw new SpecError('steps do not fit inside period_s');
  } else if (steps.some((s) => s.offset_s !== undefined)) {
    throw new SpecError('offset_s needs period_s');
  }
  return spec;
}

// The recordings a spec asks for, in order, from `nowMs`. A repeating schedule
// with no repeat count is bounded by end_utc, or by MAX_REPEATS periods.
export function planSession(spec: SessionSpec, nowMs: number): PlannedRecording[] {
  const out: PlannedRecording[] = [];
  const endMs = spec.end_utc ? Date.parse(spec.end_utc) : Infinity;
  const startMs = spec.start_utc ? Date.parse(spec.start_utc) : nowMs;
  const settleMs = spec.settle_ms ?? DEFAULT_SETTLE_MS;

  if (spec.period_s === undefined) {
    const repeat = spec.repeat ?? 1;
    for (let cycle = 0; cycle < repeat; cycle++) {
      spec.steps.forEach((step, i) => {
        out.push({
          index: out.length,
          cycle,
          step: i,
          at_ms: cycle === 0 && i === 0 && startMs > nowMs ? startMs : null,
          spec: step,
        });
      });
    }
    return out;
  }

  const periodMs = spec.period_s * 1000;
  // The first period whose steps have not all started yet.
  const first = Math.max(0, Math.floor((nowMs - startMs) / periodMs));
  const maxCycles = spec.repeat ?? MAX_REPEATS;
  for (let cycle = first, made = 0; made < maxCycles && cycle - first <= MAX_REPEATS; cycle++) {
    const base = startMs + cycle * periodMs;
    if (base >= endMs) break;
    let cursor = 0;
    let any = false;
    spec.steps.forEach((step, i) => {
      const offsetMs = step.offset_s !== undefined ? step.offset_s * 1000 : cursor;
      cursor = offsetMs + step.seconds * 1000 + settleMs;
      const at = base + offsetMs;
      // A slot whose start has passed is skipped, so every receiver keeps the
      // same timetable; a late start does not shift the slots after it.
      if (at < nowMs || at >= endMs) return;
      out.push({ index: out.length, cycle, step: i, at_ms: at, spec: step });
      any = true;
    });
    // A period that was already wholly past does not count against repeat.
    if (any) made++;
  }
  return out;
}

// 2026-12-17T22:01:30.123Z -> 20261217T220130Z
export function compactUtc(ms: number): string {
  return new Date(ms).toISOString().replace(/[-:]/g, '').replace(/\.\d+Z$/, 'Z');
}

function safeToken(text: string): string {
  return text.replace(/[^A-Za-z0-9._-]+/g, '-').replace(/^-+|-+$/g, '').slice(0, 40);
}

export function recordingBaseName(
  sessionId: string,
  index: number,
  step: SessionStep,
  startMs: number,
): string {
  const parts = [sessionId, String(index).padStart(3, '0')];
  if (step.label) {
    const label = safeToken(step.label);
    if (label) parts.push(label);
  }
  parts.push(`${step.frequency_hz}Hz`, `${step.sample_rate_sps}sps`, compactUtc(startMs));
  return parts.join('_');
}

// A name the download route will serve: what recordingBaseName makes, plus an
// extension. Anything else (a slash, a dot-dot) is refused.
export function isRecordingFileName(name: string): boolean {
  return /^[A-Za-z0-9._-]{1,200}\.(cu8|json)$/.test(name) && !name.includes('..');
}

export interface DeviceInfo {
  manufacturer: string;
  product: string;
  serial: string;
  tuner: string;
}

export interface RecordingResult {
  file: string;
  sidecar: string;
  bytes: number;
  sha256: string;
  status: 'complete' | 'short' | 'stopped' | 'failed';
}

export interface Sidecar {
  format: string;
  file: string;
  sample_format: 'cu8';
  center_hz: number;
  sample_rate_sps: number;
  requested: { frequency_hz: number; sample_rate_sps: number; gain_tenths_db: number | 'auto'; seconds: number };
  gain_tenths_db: number | null;
  gain_mode: 'manual' | 'auto';
  ppm: number;
  bias_tee: false;
  utc_start: string;
  utc_end: string;
  seconds: number;
  bytes: number;
  samples: number;
  sha256: string;
  drops: {
    // The bridge ring's overrun counter across this recording: IQ the receiver
    // produced that no reader took. Shared with an rtl_tcp client if one ran.
    ring_overrun_bytes: number;
    // Samples the recording expected and did not get.
    short_samples: number;
  };
  device: DeviceInfo;
  receiver: string;
  host: string;
  session: { id: string; name?: string; index: number; cycle: number; step: number; label?: string };
  status: RecordingResult['status'];
  software: string;
}

export function buildSidecar(args: {
  file: string;
  step: SessionStep;
  actual: { frequency_hz: number; sample_rate_sps: number; gain_tenths_db: number; gain_manual: boolean; ppm: number };
  startMs: number;
  endMs: number;
  bytes: number;
  sha256: string;
  overrunBytes: number;
  device: DeviceInfo;
  session: Sidecar['session'];
  status: RecordingResult['status'];
  host?: string;
  // Which back end delivered the IQ: "orcsdr-pi-bridge", "rtl_tcp 192.168.1.218:1234", ...
  receiver?: string;
}): Sidecar {
  const samples = Math.floor(args.bytes / 2);
  const expected = Math.round(args.step.seconds * args.actual.sample_rate_sps);
  return {
    format: SIDECAR_FORMAT,
    file: args.file,
    sample_format: 'cu8',
    center_hz: args.actual.frequency_hz,
    sample_rate_sps: args.actual.sample_rate_sps,
    requested: {
      frequency_hz: args.step.frequency_hz,
      sample_rate_sps: args.step.sample_rate_sps,
      gain_tenths_db: args.step.gain_tenths_db,
      seconds: args.step.seconds,
    },
    gain_tenths_db: args.actual.gain_manual ? args.actual.gain_tenths_db : null,
    gain_mode: args.actual.gain_manual ? 'manual' : 'auto',
    ppm: args.actual.ppm,
    bias_tee: false,
    utc_start: new Date(args.startMs).toISOString(),
    utc_end: new Date(args.endMs).toISOString(),
    seconds: samples / args.actual.sample_rate_sps,
    bytes: args.bytes,
    samples,
    sha256: args.sha256,
    drops: { ring_overrun_bytes: Math.max(0, args.overrunBytes), short_samples: Math.max(0, expected - samples) },
    device: args.device,
    receiver: args.receiver ?? 'orcsdr-pi-bridge',
    host: args.host ?? os.hostname(),
    session: args.session,
    status: args.status,
    software: 'orcsdr-web recorder',
  };
}

// What the recorder needs from the receiver. The web server backs this with the
// bridge; the tests with a fake that makes IQ on demand.
export interface SourceStatus {
  present: boolean;
  manufacturer: string;
  product: string;
  serial: string;
  tuner: string;
  frequency_hz: number;
  sample_rate_sps: number;
  ppm: number;
  gain_tenths_db: number;
  gain_manual: boolean;
  bias_tee: boolean;
  rtl_tcp: { client_active: boolean; clients_accepted?: number; iq_overrun_bytes: number };
}

export interface IqSource {
  available(): boolean;
  refreshStatus(timeoutMs?: number): Promise<SourceStatus | null>;
  command(text: string): void;
  // Ask the receiver for up to maxBytes of IQ; it arrives through onIq.
  requestIq(maxBytes: number): void;
  onIq(listener: (chunk: Buffer) => void): () => void;
  // Names the receiver in each sidecar; "orcsdr-pi-bridge" when absent.
  describe?(): string;
  // The shortest settle time after which no sample from before a tune can arrive.
  minSettleMs?(sampleRateSps: number): number;
}

export interface RecorderState {
  state: 'idle' | 'waiting' | 'settling' | 'recording' | 'stopping';
  session_id: string | null;
  name: string | null;
  planned: number;
  done: number;
  current: null | {
    index: number;
    label?: string;
    frequency_hz: number;
    sample_rate_sps: number;
    seconds: number;
    bytes: number;
    expected_bytes: number;
    file: string | null;
  };
  next_at: string | null;
  results: RecordingResult[];
  last_error: string;
  started_utc: string | null;
}

export interface RecorderOptions {
  dir: string;
  source: IqSource;
  now?: () => number;
  sleep?: (ms: number) => Promise<void>;
  pumpIntervalMs?: number;
  freeBytes?: (dir: string) => Promise<number>;
  host?: string;
  // Called when a session has ended, however it ended.
  onFinished?: () => void;
  // Opens each data file; the tests replace it to make a write fail.
  openFile?: (file: string) => Promise<RecordingFile>;
  // How often a running step checks the receiver and the disk.
  checkIntervalMs?: number;
}

export type RecordingFile = Pick<fsp.FileHandle, 'write' | 'close'>;

// Bytes waiting for the disk before a step gives up: a card that is slower than the
// receiver would otherwise fill the memory instead.
const MAX_UNWRITTEN_BYTES = 64 * 1024 * 1024;

// Why a step cannot count as what it says it is, or null: the receiver is on another
// frequency or rate, or an rtl_tcp client holds it or held it since `since`.
function sourceFault(st: SourceStatus | null, step: SessionStep, since?: SourceStatus): string | null {
  if (st === null || !st.present) return 'the receiver stopped answering';
  if (st.bias_tee) return 'bias tee is on; refusing to record (receive-only)';
  if (st.rtl_tcp.client_active || (since && since.rtl_tcp.clients_accepted !== st.rtl_tcp.clients_accepted)) {
    return 'an rtl_tcp client took the receiver';
  }
  if (st.frequency_hz !== step.frequency_hz) return `the receiver is on ${st.frequency_hz} Hz, not ${step.frequency_hz} Hz`;
  if (st.sample_rate_sps !== step.sample_rate_sps) {
    return `the receiver runs at ${st.sample_rate_sps} S/s, not ${step.sample_rate_sps} S/s`;
  }
  return null;
}

async function defaultFreeBytes(dir: string): Promise<number> {
  try {
    const st = await fsp.statfs(dir);
    return Number(st.bavail) * Number(st.bsize);
  } catch {
    return Infinity;
  }
}

export class Recorder {
  private readonly dir: string;
  private readonly source: IqSource;
  private readonly now: () => number;
  private readonly sleepFn: (ms: number) => Promise<void>;
  private readonly pumpIntervalMs: number;
  private readonly freeBytes: (dir: string) => Promise<number>;
  private readonly host: string | undefined;
  private stopRequested = false;
  private wake: (() => void) | null = null;
  private running: Promise<void> | null = null;
  private starting = false;
  private readonly onFinished: () => void;
  private readonly openFile: (file: string) => Promise<RecordingFile>;
  private readonly checkIntervalMs: number;
  private st: RecorderState = Recorder.idleState();

  constructor(options: RecorderOptions) {
    this.dir = options.dir;
    this.source = options.source;
    this.now = options.now ?? Date.now;
    this.sleepFn = options.sleep ?? ((ms) => new Promise((r) => setTimeout(r, ms)));
    this.pumpIntervalMs = options.pumpIntervalMs ?? 10;
    this.freeBytes = options.freeBytes ?? defaultFreeBytes;
    this.host = options.host;
    this.onFinished = options.onFinished ?? (() => {});
    this.openFile = options.openFile ?? ((file) => fsp.open(file, 'w'));
    this.checkIntervalMs = options.checkIntervalMs ?? 1000;
  }

  private static idleState(): RecorderState {
    return {
      state: 'idle', session_id: null, name: null, planned: 0, done: 0, current: null,
      next_at: null, results: [], last_error: '', started_utc: null,
    };
  }

  busy(): boolean {
    return this.starting || this.running !== null;
  }

  status(): RecorderState {
    return JSON.parse(JSON.stringify(this.st)) as RecorderState;
  }

  directory(): string {
    return this.dir;
  }

  // Validates, plans and starts a session in the background. Resolves once it
  // has started (or throws why it cannot).
  async start(input: unknown): Promise<RecorderState> {
    // Taken before the first await, so a second request (a double click, another page)
    // finds the recorder busy while this one is still checking the receiver.
    if (this.busy()) throw new SpecError('a session is already running');
    this.starting = true;
    this.stopRequested = false;
    try {
      return await this.begin(input);
    } finally {
      this.starting = false;
    }
  }

  private async begin(input: unknown): Promise<RecorderState> {
    const spec = validateSpec(input);
    if (!this.source.available()) throw new SpecError('no receiver with IQ: the radio is not connected, or this back end gives status only');
    const status = await this.source.refreshStatus();
    if (status === null || !status.present) throw new SpecError('no receiver: the dongle did not answer');
    if (status.rtl_tcp.client_active) throw new SpecError('an rtl_tcp client holds the receiver');
    await fsp.mkdir(this.dir, { recursive: true });
    if ((await this.freeBytes(this.dir)) < MIN_FREE_BYTES) throw new SpecError('not enough free disk space');
    const plan = planSession(spec, this.now());
    if (plan.length === 0) throw new SpecError('nothing to record: every slot is in the past or after end_utc');

    const sessionId = compactUtc(this.now());
    this.st = {
      ...Recorder.idleState(),
      state: 'waiting', session_id: sessionId, name: spec.name ?? null, planned: plan.length,
      started_utc: new Date(this.now()).toISOString(),
    };
    await fsp.writeFile(
      path.join(this.dir, `${sessionId}.session.json`),
      JSON.stringify({ format: 'orcsdr-iq-session/1', id: sessionId, spec, planned: plan.length, recordings: [] }, null, 2),
    );
    this.running = this.run(sessionId, spec, plan).finally(() => {
      this.running = null;
      this.onFinished();
    });
    return this.status();
  }

  // Ends the session: the recording in progress is closed and kept (status
  // "stopped"), nothing after it runs.
  async stop(): Promise<RecorderState> {
    this.stopRequested = true;
    this.wake?.();
    if (this.running) {
      this.st.state = 'stopping';
      await this.running;
    }
    return this.status();
  }

  // Waits for the session to end (tests, and a clean server shutdown).
  async done(): Promise<void> {
    if (this.running) await this.running;
  }

  private async sleepUntil(ms: number): Promise<void> {
    while (!this.stopRequested) {
      const left = ms - this.now();
      if (left <= 0) return;
      await new Promise<void>((resolve) => {
        this.wake = resolve;
        void this.sleepFn(Math.min(left, 500)).then(resolve);
      });
      this.wake = null;
    }
  }

  private async run(sessionId: string, spec: SessionSpec, plan: PlannedRecording[]): Promise<void> {
    const endMs = spec.end_utc ? Date.parse(spec.end_utc) : Infinity;
    const wantedSettleMs = spec.settle_ms ?? DEFAULT_SETTLE_MS;
    try {
      for (const item of plan) {
        if (this.stopRequested || this.now() >= endMs) break;
        const settleMs = Math.max(wantedSettleMs, this.source.minSettleMs?.(item.spec.sample_rate_sps) ?? 0);
        if (item.at_ms !== null && item.at_ms > this.now()) {
          this.st.state = 'waiting';
          // Tune early so the settle time comes out of the wait, not the slot.
          this.st.next_at = new Date(item.at_ms).toISOString();
          await this.sleepUntil(item.at_ms - settleMs);
        }
        if (this.stopRequested) break;
        if ((await this.freeBytes(this.dir)) < MIN_FREE_BYTES) throw new Error('stopped: not enough free disk space');
        const result = await this.recordOne(sessionId, spec, item, settleMs, endMs);
        this.st.results.push(result);
        this.st.done += 1;
        this.st.next_at = null;
        await this.appendToManifest(sessionId, result);
        if (result.status === 'failed') break;
      }
    } catch (err) {
      this.st.last_error = err instanceof Error ? err.message : String(err);
    } finally {
      this.st.state = 'idle';
      this.st.current = null;
    }
  }

  private async appendToManifest(sessionId: string, result: RecordingResult): Promise<void> {
    const file = path.join(this.dir, `${sessionId}.session.json`);
    try {
      const doc = JSON.parse(await fsp.readFile(file, 'utf8')) as { recordings: RecordingResult[] };
      doc.recordings.push(result);
      await fsp.writeFile(file, JSON.stringify(doc, null, 2));
    } catch {
      // The manifest is a convenience; the sidecars are the record.
    }
  }

  private async recordOne(
    sessionId: string,
    spec: SessionSpec,
    item: PlannedRecording,
    settleMs: number,
    endMs: number,
  ): Promise<RecordingResult> {
    const step = item.spec;
    this.st.state = 'settling';
    this.st.current = {
      index: item.index, label: step.label, frequency_hz: step.frequency_hz,
      sample_rate_sps: step.sample_rate_sps, seconds: step.seconds, bytes: 0,
      expected_bytes: Math.round(step.seconds * step.sample_rate_sps) * 2, file: null,
    };

    // Receive-only: the bias tee is never sent. Gain mode before gain, rate
    // before tune (a rate change can reset the tuner on some librtlsdr builds).
    if (step.gain_tenths_db === 'auto') {
      this.source.command('gain_mode=auto');
    } else {
      this.source.command('gain_mode=manual');
      this.source.command(`gain=${step.gain_tenths_db}`);
    }
    this.source.command(`rate=${step.sample_rate_sps}`);
    this.source.command(`tune=${step.frequency_hz}`);

    // Keep pulling while it settles so the ring holds only fresh IQ when the
    // recording begins.
    let recording = false;
    let fd: RecordingFile | null = null;
    const hash = crypto.createHash('sha256');
    let bytes = 0;
    let firstChunkMs = 0;
    let writeChain: Promise<void> = Promise.resolve();
    let unwritten = 0;
    let fault: string | null = null;  // why this step has to end now, as failed
    let target = 0;
    let filled: () => void = () => {};
    const filledPromise = new Promise<void>((r) => { filled = r; });

    const unsubscribe = this.source.onIq((chunk) => {
      if (!recording || bytes >= target || fault !== null) return;
      let part = chunk;
      if (part.length % 2 === 1) part = part.subarray(0, part.length - 1);  // keep I/Q pairs whole
      if (bytes + part.length > target) part = part.subarray(0, target - bytes);
      if (part.length === 0) return;
      if (bytes === 0) {
        // The first chunk was produced over its own duration before it arrived.
        const rate = this.st.current?.sample_rate_sps ?? step.sample_rate_sps;
        firstChunkMs = this.now() - Math.round((part.length / 2 / rate) * 1000);
      }
      bytes += part.length;
      hash.update(part);
      const copy = Buffer.from(part);
      unwritten += copy.length;
      if (unwritten > MAX_UNWRITTEN_BYTES) {
        fault = 'the disk is too slow for this sample rate';
        filled();
      }
      // Every write handles its own error: a rejection left on the chain would end
      // the whole server.
      writeChain = writeChain.then(async () => {
        if (fault !== null || !fd) return;
        try {
          for (let done = 0; done < copy.length;) done += (await fd.write(copy, done)).bytesWritten;
          unwritten -= copy.length;
        } catch (err) {
          fault = `writing the recording failed: ${err instanceof Error ? err.message : String(err)}`;
          filled();
        }
      });
      if (this.st.current) this.st.current.bytes = bytes;
      if (bytes >= target) filled();
    });

    const pullBytes = Math.min(256 * 1024, Math.max(16 * 1024, Math.round(step.sample_rate_sps * 2 * 0.05)));
    const pump = setInterval(() => this.source.requestIq(pullBytes), this.pumpIntervalMs);

    let status: RecordingResult['status'] = 'complete';
    let base = '';
    let startMs = 0;
    try {
      await this.sleepUntil(this.now() + settleMs);
      if (item.at_ms !== null) await this.sleepUntil(item.at_ms);
      if (this.stopRequested) {
        return { file: '', sidecar: '', bytes: 0, sha256: '', status: 'stopped' };
      }
      // The answer comes after the commands above, in order, so it says what the
      // receiver really took of them.
      const before = await this.source.refreshStatus();
      const wrong = sourceFault(before, step);
      if (before === null || wrong !== null) throw new Error(wrong ?? 'the receiver stopped answering');
      target = Math.round(step.seconds * before.sample_rate_sps) * 2;
      if (this.st.current) {
        this.st.current.sample_rate_sps = before.sample_rate_sps;
        this.st.current.expected_bytes = target;
      }
      startMs = this.now();
      base = recordingBaseName(sessionId, item.index, step, startMs);
      fd = await this.openFile(path.join(this.dir, `${base}.cu8.part`));
      if (this.st.current) this.st.current.file = `${base}.cu8`;
      this.st.state = 'recording';
      recording = true;

      // Done when the bytes are in, at the deadline (seconds plus slack for a
      // slow pull), at end_utc, or on stop.
      const deadline = startMs + step.seconds * 1000 + 5000;
      let stopTimer: () => void = () => {};
      const stopped = new Promise<void>((r) => { stopTimer = r; });
      let lowDisk = false;
      const watcher = (async () => {
        let checkAt = this.now() + this.checkIntervalMs;
        while (!this.stopRequested && fault === null && bytes < target && this.now() < deadline && this.now() < endMs) {
          await this.sleepFn(50);
          if (this.now() < checkAt) continue;
          checkAt = this.now() + this.checkIntervalMs;
          const st = await this.source.refreshStatus();
          // One missed answer is not a fault; the check after the step decides that.
          if (st !== null) fault ??= sourceFault(st, step, before);
          if ((await this.freeBytes(this.dir)) < MIN_FREE_BYTES) {
            lowDisk = true;
            break;
          }
        }
        stopTimer();
      })();
      await Promise.race([filledPromise, stopped]);
      recording = false;
      await watcher.catch(() => {});
      if (bytes < target) status = this.stopRequested || lowDisk || this.now() >= endMs ? 'stopped' : 'short';
      if (lowDisk) {
        this.st.last_error = 'stopped: not enough free disk space';
        this.stopRequested = true;
      }

      const after = (await this.source.refreshStatus()) ?? (await this.source.refreshStatus());
      await writeChain;
      fault ??= sourceFault(after, step, before);
      if (after === null || fault !== null) throw new Error(fault ?? 'the receiver stopped answering');
      await fd.close();
      fd = null;
      const sha256 = hash.digest('hex');
      const file = `${base}.cu8`;
      await fsp.rename(path.join(this.dir, `${file}.part`), path.join(this.dir, file));
      const sidecar = buildSidecar({
        file,
        step,
        actual: {
          frequency_hz: before.frequency_hz,
          sample_rate_sps: before.sample_rate_sps,
          gain_tenths_db: before.gain_tenths_db,
          gain_manual: before.gain_manual,
          ppm: before.ppm,
        },
        startMs: bytes > 0 ? firstChunkMs : startMs,
        endMs: this.now(),
        bytes,
        sha256,
        overrunBytes: after.rtl_tcp.iq_overrun_bytes - before.rtl_tcp.iq_overrun_bytes,
        device: { manufacturer: before.manufacturer, product: before.product, serial: before.serial, tuner: before.tuner },
        session: { id: sessionId, name: spec.name, index: item.index, cycle: item.cycle, step: item.step, label: step.label },
        status,
        host: this.host,
        receiver: this.source.describe?.(),
      });
      const sidecarName = `${base}.json`;
      await fsp.writeFile(path.join(this.dir, sidecarName), JSON.stringify(sidecar, null, 2) + '\n');
      return { file, sidecar: sidecarName, bytes, sha256, status };
    } catch (err) {
      this.st.last_error = err instanceof Error ? err.message : String(err);
      return { file: base ? `${base}.cu8.part` : '', sidecar: '', bytes, sha256: '', status: 'failed' };
    } finally {
      recording = false;
      clearInterval(pump);
      unsubscribe();
      if (fd) await fd.close().catch(() => {});
    }
  }
}

export interface RecordingListing {
  file: string;
  bytes: number;
  sidecar: Sidecar | null;
}

export async function listRecordings(dir: string): Promise<RecordingListing[]> {
  let names: string[];
  try {
    names = await fsp.readdir(dir);
  } catch {
    return [];
  }
  const out: RecordingListing[] = [];
  for (const name of names.filter((n) => n.endsWith('.cu8')).sort().reverse()) {
    const st = await fsp.stat(path.join(dir, name)).catch(() => null);
    if (!st) continue;
    let sidecar: Sidecar | null = null;
    try {
      sidecar = JSON.parse(await fsp.readFile(path.join(dir, name.replace(/\.cu8$/, '.json')), 'utf8')) as Sidecar;
    } catch {
      sidecar = null;
    }
    out.push({ file: name, bytes: st.size, sidecar });
  }
  return out;
}

// sha256 of a file on disk, streamed.
export async function sha256File(file: string): Promise<string> {
  const hash = crypto.createHash('sha256');
  await new Promise<void>((resolve, reject) => {
    fs.createReadStream(file)
      .on('data', (c) => hash.update(c))
      .on('end', () => resolve())
      .on('error', reject);
  });
  return hash.digest('hex');
}
