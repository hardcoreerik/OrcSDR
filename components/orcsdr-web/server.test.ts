// The whole server as a child process, against a fake rtl_tcp radio: who it answers,
// what it survives, and that nothing simulated is shown as the radio's.

import { after, before, test } from 'node:test';
import assert from 'node:assert/strict';
import { spawn, type ChildProcess } from 'node:child_process';
import fs from 'node:fs/promises';
import http from 'node:http';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { WebSocket } from 'ws';

import { SimBackend } from './sim-backend.ts';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const wait = (ms: number) => new Promise((r) => setTimeout(r, ms));

let radio: net.Server;
let server: ChildProcess;
let dir = '';
let port = 0;
let output = '';
const tunes: number[] = [];
const commandIds = new Set<number>();

async function freePort(): Promise<number> {
  const s = net.createServer();
  await new Promise<void>((r) => s.listen(0, '127.0.0.1', r));
  const p = (s.address() as net.AddressInfo).port;
  await new Promise<void>((r) => s.close(() => r()));
  return p;
}

function call(method: string, target: string, body?: string, headers: Record<string, string> = {}): Promise<{ status: number; body: Buffer }> {
  return new Promise((resolve, reject) => {
    const req = http.request({ host: '127.0.0.1', port, method, path: target, headers: { 'Content-Type': 'text/plain', ...headers } }, (res) => {
      const parts: Buffer[] = [];
      res.on('data', (d: Buffer) => parts.push(d));
      res.on('end', () => resolve({ status: res.statusCode ?? 0, body: Buffer.concat(parts) }));
    });
    req.on('error', reject);
    req.end(body);
  });
}
const json = async (target: string) => JSON.parse((await call('GET', target)).body.toString()) as Record<string, never>;

function raw(text: string): Promise<string> {
  return new Promise((resolve) => {
    const s = net.connect(port, '127.0.0.1', () => s.write(text));
    let got = '';
    s.on('data', (d) => { got += d.toString('latin1'); });
    s.on('error', () => resolve(got));
    s.on('close', () => resolve(got));
    setTimeout(() => s.destroy(), 1500).unref();
  });
}

before(async () => {
  dir = await fs.mkdtemp(path.join(os.tmpdir(), 'orcsdr-server-'));
  // A carrier 25 kHz above centre, streamed at 2.048 MS/s in real time.
  const signal = new SimBackend();
  signal.command('rate=2048000');
  const block = signal.generate(40_960);
  radio = net.createServer((s) => {
    const hello = Buffer.alloc(12);
    hello.write('RTL0', 0, 'latin1');
    hello.writeUInt32BE(5, 4);
    hello.writeUInt32BE(29, 8);
    s.write(hello);
    const timer = setInterval(() => s.write(block), 20);
    let pending = Buffer.alloc(0);
    s.on('data', (d: Buffer) => {
      pending = Buffer.concat([pending, d]);
      for (; pending.length >= 5; pending = pending.subarray(5)) {
        commandIds.add(pending[0]);
        if (pending[0] === 1) tunes.push(pending.readUInt32BE(1));
      }
    });
    s.on('error', () => {});
    s.on('close', () => clearInterval(timer));
  });
  await new Promise<void>((r) => radio.listen(0, '127.0.0.1', r));
  port = await freePort();
  server = spawn(process.execPath, ['--import', 'tsx', path.join(HERE, 'server.ts')], {
    env: {
      ...process.env, NODE_ENV: 'production', PORT: String(port), HOST: '', ORCSDR_WEB_BIND: '127.0.0.1',
      ORCSDR_RECEIVER: 'rtltcp', ORCSDR_RTLTCP: `127.0.0.1:${(radio.address() as net.AddressInfo).port}`,
      ORCSDR_DATA_DIR: dir, ORCSDR_SETTINGS_FILE: '', ORCSDR_RECORDINGS_DIR: path.join(dir, 'captures'), ORCSDR_WEB_HOSTS: '',
    },
    stdio: ['ignore', 'pipe', 'pipe'],
  });
  server.stdout?.on('data', (d) => { output += String(d); });
  server.stderr?.on('data', (d) => { output += String(d); });
  for (let i = 0; i < 200; i++) {
    if ((await call('GET', '/api/receiver').catch(() => null))?.status === 200) return;
    await wait(100);
  }
  throw new Error(`the server did not find the radio:\n${output}`);
});

after(async () => {
  server?.kill();
  radio?.close();
  await wait(100);
  await fs.rm(dir, { recursive: true, force: true }).catch(() => {});
});

test('a malformed WebSocket request is refused and the server lives on', async () => {
  const upgrade = 'Connection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n';
  assert.match(await raw(`GET // HTTP/1.1\r\nHost: 127.0.0.1:${port}\r\n${upgrade}`), /^HTTP\/1\.1 400/);
  assert.match(await raw(`GET /api/audio/stream HTTP/1.1\r\nHost: [\r\n${upgrade}`), /^HTTP\/1\.1 40[03]/);
  assert.match(await raw(`GET /api/audio/stream HTTP/1.1\r\nHost: evil.example\r\nOrigin: http://evil.example\r\n${upgrade}`), /^HTTP\/1\.1 403/);
  assert.match(await raw(`GET /api/audio/stream HTTP/1.1\r\nHost: 127.0.0.1:${port}\r\nOrigin: http://evil.example\r\n${upgrade}`), /^HTTP\/1\.1 403/);
  assert.equal((await call('GET', '/api/status')).status, 200);
});

test('a rebound host name gets nothing, on any route', async () => {
  const host = `evil.example:${port}`;
  for (const target of ['/api/status', '/api/recordings', '/']) {
    assert.equal((await call('GET', target, undefined, { Host: host })).status, 403, target);
  }
  for (const target of ['/api/action', '/api/record/start', '/api/preview/fm', '/api/settings/rtl-tcp']) {
    assert.equal((await call('POST', target, 'tune=100000000', { Host: host, Origin: `http://${host}` })).status, 403, target);
  }
});

test('the status shows what the radio gives and nothing made up', async () => {
  await call('POST', '/api/action', 'open=fm');
  await call('POST', '/api/action', 'tune=89700000');  // a station the preview would decode
  await json('/api/status');
  await wait(400);
  const st = await json('/api/status') as Record<string, unknown>;
  assert.equal(st.frequency_hz, 89_700_000);
  assert.deepEqual([st.program_service, st.radio_text, st.pi_code, st.rds_locked, st.stereo], ['', '', '', false, false]);
  assert.deepEqual([st.left_dbfs, st.right_dbfs, st.battery_percent], [-90, -90, -1]);
  // The carrier's own level, and its peak just right of the middle.
  assert.ok(typeof st.signal_dbfs === 'number' && st.signal_dbfs > -14 && st.signal_dbfs < -11, String(st.signal_dbfs));
  const bins = st.spectrum as number[];
  const peak = bins.indexOf(Math.max(...bins));
  assert.ok(peak >= 31 && peak <= 35, `peak in bin ${peak}`);
});

test('no sample picture is passed off as a received one', async () => {
  assert.deepEqual(await json('/api/sstv'), { none: true });
  assert.equal((await call('GET', '/api/sstv/preview')).status, 404);
});

test('audio is silent while a radio is attached', async () => {
  const wav = (await call('GET', '/api/audio.wav')).body;
  assert.ok(wav.length > 44 && wav.subarray(44).every((b) => b === 0));
  const ws = new WebSocket(`ws://127.0.0.1:${port}/api/audio/stream`);
  const packet = await new Promise<Buffer>((resolve, reject) => {
    ws.on('message', (d) => resolve(d as Buffer));
    ws.on('error', reject);
  });
  ws.close();
  assert.ok(packet.length > 32 && packet.subarray(32).every((b) => b === 0));
});

test('every way of moving the dial tunes the radio', async () => {
  const lastTune = async () => {
    await wait(100);
    return tunes.at(-1);
  };
  await call('POST', '/api/action', 'tune=100000000');
  assert.equal(await lastTune(), 100_000_000);
  await call('POST', '/api/action', 'step_up');
  const stepped = (await json('/api/receiver')) as unknown as { receiver: { frequency_hz: number } };
  assert.ok(stepped.receiver.frequency_hz > 100_000_000);
  assert.equal(await lastTune(), stepped.receiver.frequency_hz);
  await call('POST', '/api/action', 'open=weather');
  assert.ok(((await lastTune()) ?? 0) > 160_000_000);
  await call('POST', '/api/preview/fm', '{"action":"seek_up"}', { 'Content-Type': 'application/json' });
  const sought = await lastTune();
  assert.ok(sought !== undefined && sought >= 76_000_000 && sought <= 108_000_000, String(sought));
  // Something that does not move the dial sends nothing.
  const count = tunes.length;
  await call('POST', '/api/action', 'volume_up');
  await wait(100);
  assert.equal(tunes.length, count);
});

test('only listed radio commands pass, and the bias tee command never does', async () => {
  assert.equal((await call('POST', '/api/action', 'gain=297')).status, 202);
  for (const bad of ['bias=on', 'bias=off', 'IQ? 99999999999999', 'rtl_tcp=on', 'rate=600000', 'nonsense']) {
    assert.equal((await call('POST', '/api/action', bad)).status, 400, bad);
  }
  await wait(100);
  assert.ok(!commandIds.has(0x0e));
});

test('a recording moves the screen with it', async () => {
  const start = await call('POST', '/api/record/start',
    '{"settle_ms":0,"steps":[{"frequency_hz":162475000,"sample_rate_sps":2048000,"seconds":0.2}]}', { 'Content-Type': 'application/json' });
  assert.equal(start.status, 202, start.body.toString());
  assert.equal((await call('POST', '/api/action', 'step_up')).status, 409);
  for (let i = 0; i < 50; i++) {
    if (((await json('/api/record/status')) as Record<string, unknown>).state === 'idle') break;
    await wait(100);
  }
  const state = (await json('/api/record/status')) as unknown as { results: Array<{ status: string }>; last_error: string };
  assert.equal(state.results[0]?.status, 'complete', state.last_error);
  await wait(100);
  assert.equal(((await json('/api/status')) as Record<string, unknown>).frequency_hz, 162_475_000);
  assert.equal(tunes.at(-1), 162_475_000);
});
