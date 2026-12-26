// The receiver back ends without hardware: rtl_tcp against a fake server in this
// process, the Tab5 serial back end against a fake line transport, the
// simulator, and a recording through each back end that has IQ.
//
//   node --test backends.test.ts

import { test } from 'node:test';
import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs/promises';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';

import { Recorder } from './recorder.ts';
import { backendSource } from './recording-routes.ts';
import {
  PairAligner,
  backendConfigFromEnv,
  parseCommand,
  isSupportedRate,
  parseHostPort,
  radioCommand,
  type ReceiverBackend,
} from './receiver-backend.ts';
import { RTLTCP_BIAS_TEE, RTLTCP_CMD, RtlTcpBackend, encodeRtlTcpCommand, parseRtlTcpHeader } from './rtltcp-backend.ts';
import { SimBackend } from './sim-backend.ts';
import { READ_ONLY_QUERIES, Tab5SerialBackend, isValidSerialPortName, parseKeyValues, type LineTransport } from './tab5-serial-backend.ts';
import { defaultDataDir } from './paths.ts';
import { createBackend } from './backends.ts';

// A fake rtl_tcp server: the RTL0 header, then a known byte pattern in odd-sized
// chunks at roughly the requested rate; records every command it receives.
interface FakeServer {
  port: number;
  commands: Array<{ cmd: number; param: number }>;
  sent: Buffer[];
  close(): Promise<void>;
}

async function fakeRtlTcp(bytesPerTick = 4801, tickMs = 10): Promise<FakeServer> {
  const commands: FakeServer['commands'] = [];
  const sent: Buffer[] = [];
  const sockets = new Set<net.Socket>();
  const server = net.createServer((sock) => {
    sockets.add(sock);
    const header = Buffer.alloc(12);
    header.write('RTL0', 0, 'latin1');
    header.writeUInt32BE(5, 4);
    header.writeUInt32BE(29, 8);
    sock.write(header);
    const timer = setInterval(() => {
      // Random bytes: any 64-byte run appears once, so a recording can be located.
      const buf = crypto.randomBytes(bytesPerTick);
      sent.push(buf);
      sock.write(buf);
    }, tickMs);
    let pending = Buffer.alloc(0);
    sock.on('data', (d: Buffer) => {
      pending = Buffer.concat([pending, d]);
      while (pending.length >= 5) {
        commands.push({ cmd: pending[0], param: pending.readUInt32BE(1) });
        pending = pending.subarray(5);
      }
    });
    sock.on('close', () => {
      clearInterval(timer);
      sockets.delete(sock);
    });
    sock.on('error', () => {});
  });
  await new Promise<void>((r) => server.listen(0, '127.0.0.1', r));
  const port = (server.address() as net.AddressInfo).port;
  return {
    port,
    commands,
    sent,
    close: () =>
      new Promise<void>((r) => {
        for (const s of sockets) s.destroy();
        server.close(() => r());
      }),
  };
}

const wait = (ms: number) => new Promise((r) => setTimeout(r, ms));

test('rtl_tcp commands encode as one byte and a big-endian u32', () => {
  assert.deepEqual([...encodeRtlTcpCommand(RTLTCP_CMD.frequency, 162_475_000)], [0x01, 0x09, 0xaf, 0x2b, 0xf8]);
  assert.deepEqual([...encodeRtlTcpCommand(RTLTCP_CMD.ppm, -3 >>> 0)], [0x05, 0xff, 0xff, 0xff, 0xfd]);
  assert.throws(() => encodeRtlTcpCommand(RTLTCP_BIAS_TEE, 1), /bias tee/);
  assert.throws(() => encodeRtlTcpCommand(RTLTCP_BIAS_TEE, 0), /bias tee/);
});

test('rtl_tcp header parse', () => {
  const h = Buffer.alloc(12);
  h.write('RTL0', 0, 'latin1');
  h.writeUInt32BE(5, 4);
  h.writeUInt32BE(29, 8);
  assert.deepEqual(parseRtlTcpHeader(h), { tunerType: 5, gainCount: 29 });
  assert.equal(parseRtlTcpHeader(h.subarray(0, 11)), null);
  assert.throws(() => parseRtlTcpHeader(Buffer.from('HTTP/1.1 200')), /RTL0/);
});

test('pair aligner keeps I/Q pairs whole across odd chunks', () => {
  const a = new PairAligner();
  const out = Buffer.concat([a.push(Buffer.from([1, 2, 3])), a.push(Buffer.from([4])), a.push(Buffer.from([5, 6, 7]))]);
  assert.deepEqual([...out], [1, 2, 3, 4, 5, 6]);
});

test('parseCommand and host:port parsing', () => {
  assert.deepEqual(parseCommand('tune=162475000'), { key: 'tune', value: '162475000' });
  assert.equal(parseCommand('volume_up'), null);
  assert.deepEqual(parseHostPort('192.168.1.218:1234', 1), { host: '192.168.1.218', port: 1234 });
  assert.deepEqual(parseHostPort('pi.local', 1234), { host: 'pi.local', port: 1234 });
  assert.deepEqual(parseHostPort('[::1]:5000', 1), { host: '::1', port: 5000 });
  assert.throws(() => parseHostPort('host:99999', 1), /bad port/);
});

test('only the rates librtlsdr takes', () => {
  for (const sps of [225_001, 240_000, 300_000, 900_001, 2_048_000, 3_200_000]) assert.ok(isSupportedRate(sps), String(sps));
  for (const sps of [0, 225_000, 300_001, 600_000, 900_000, 3_200_001, 240_000.5, NaN]) assert.ok(!isSupportedRate(sps), String(sps));
});

test('a page can send the listed radio commands and nothing else', () => {
  for (const ok of ['tune=162475000', 'rate=240000', 'gain=297', 'ppm=-12', 'gain_mode=auto', 'agc=off']) {
    assert.equal(radioCommand(ok), ok);
  }
  for (const bad of ['IQ? 99999999999', 'STATUS?', 'bias=on', 'bias=off', 'bias=1', 'rtl_tcp=on', 'tune=1e9', 'tune=5',
    'rate=600000', 'gain=9999', 'agc=1', 'gain_mode=m', 'tune=100000000\nbias=on', ' tune=100000000', '']) {
    assert.equal(radioCommand(bad), null, JSON.stringify(bad));
  }
});

test('backend config from the environment', () => {
  assert.equal(backendConfigFromEnv({}).kind, 'auto');
  const c = backendConfigFromEnv({ ORCSDR_RECEIVER: 'rtltcp', ORCSDR_RTLTCP: '10.0.0.5:1235' });
  assert.equal(c.kind, 'rtltcp');
  assert.deepEqual(c.rtltcp, { host: '10.0.0.5', port: 1235 });
  assert.throws(() => backendConfigFromEnv({ ORCSDR_RECEIVER: 'usb' }), /ORCSDR_RECEIVER/);
  assert.throws(() => createBackend({ kind: 'tab5-serial' }), /ORCSDR_TAB5_PORT/);
  assert.equal(createBackend({ kind: 'sim' }).kind, 'sim');
});

test('data folder defaults per OS', () => {
  assert.equal(defaultDataDir('win32', { LOCALAPPDATA: 'C:\\Users\\u\\AppData\\Local' }, 'C:\\Users\\u'), 'C:\\Users\\u\\AppData\\Local\\OrcSDR');
  assert.equal(defaultDataDir('linux', {}, '/home/u'), '/home/u/.local/share/orcsdr');
  assert.equal(defaultDataDir('linux', { XDG_DATA_HOME: '/data' }, '/home/u'), '/data/orcsdr');
  assert.equal(defaultDataDir('darwin', {}, '/Users/u'), '/Users/u/Library/Application Support/OrcSDR');
});

test('rtl_tcp back end: header, aligned IQ, commands, never the bias tee', async () => {
  const srv = await fakeRtlTcp();
  const rx = new RtlTcpBackend('127.0.0.1', srv.port);
  try {
    const st = await rx.start(2000);
    assert.ok(st);
    assert.equal(st.present, true);
    assert.equal(st.tuner, 'R820T');
    assert.equal(st.gain_count, 29);
    const chunks: Buffer[] = [];
    const off = rx.onIq((c) => chunks.push(c));
    rx.command('gain_mode=manual');
    rx.command('gain=297');
    rx.command('rate=240000');
    rx.command('tune=162475000');
    rx.command('bias=on');
    rx.command('agc=off');
    rx.command('volume_up');
    await wait(150);
    off();
    assert.ok(chunks.length > 0);
    for (const c of chunks) assert.equal(c.length % 2, 0);
    // What the client delivered is exactly what the server sent, in order, from byte 0.
    const got = Buffer.concat(chunks);
    assert.ok(Buffer.concat(srv.sent).subarray(0, got.length).equals(got));
    const cmds = srv.commands.map((c) => c.cmd);
    assert.ok(!cmds.includes(RTLTCP_BIAS_TEE), 'bias tee command must never be sent');
    assert.ok(srv.commands.some((c) => c.cmd === RTLTCP_CMD.frequency && c.param === 162_475_000));
    assert.ok(srv.commands.some((c) => c.cmd === RTLTCP_CMD.sampleRate && c.param === 240_000));
    assert.ok(srv.commands.some((c) => c.cmd === RTLTCP_CMD.gainMode && c.param === 1));
    assert.ok(srv.commands.some((c) => c.cmd === RTLTCP_CMD.gain && c.param === 297));
    const after = rx.status()!;
    assert.equal(after.bias_tee, false);
    assert.equal(after.frequency_hz, 162_475_000);
    assert.match(after.last_error, /bias tee refused/);
  } finally {
    rx.stop();
    await srv.close();
  }
});

test('rtl_tcp back end refuses a server that is not rtl_tcp', async () => {
  const server = net.createServer((s) => s.end('HTTP/1.1 400 Bad Request\r\n\r\n'));
  await new Promise<void>((r) => server.listen(0, '127.0.0.1', r));
  const rx = new RtlTcpBackend('127.0.0.1', (server.address() as net.AddressInfo).port);
  await assert.rejects(rx.start(1000), /RTL0/);
  rx.stop();
  await new Promise<void>((r) => server.close(() => r()));
});

async function recordThrough(rx: ReceiverBackend, seconds: number, rate: number) {
  const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'orcsdr-backend-'));
  const recorder = new Recorder({ dir, source: backendSource(rx), freeBytes: async () => Infinity });
  await recorder.start({
    steps: [{ frequency_hz: 162_475_000, sample_rate_sps: rate, gain_tenths_db: 297, seconds }],
    settle_ms: 50,
  });
  await recorder.done();
  const state = recorder.status();
  return { dir, state };
}

test('a recording through the rtl_tcp back end is whole and its sha256 matches', async () => {
  // 240 kS/s = 480,000 B/s; the fake sends 4801 B every 10 ms (about that rate).
  const srv = await fakeRtlTcp(4801, 10);
  const rx = new RtlTcpBackend('127.0.0.1', srv.port);
  try {
    await rx.start(2000);
    const { dir, state } = await recordThrough(rx, 0.25, 240_000);
    assert.equal(state.last_error, '');
    const r = state.results[0];
    assert.equal(r.status, 'complete');
    assert.equal(r.bytes, Math.round(0.25 * 240_000) * 2);
    const data = await fs.readFile(path.join(dir, r.file));
    assert.equal(data.length, r.bytes);
    assert.equal(crypto.createHash('sha256').update(data).digest('hex'), r.sha256);
    const side = JSON.parse(await fs.readFile(path.join(dir, r.sidecar), 'utf8')) as { sha256: string; bytes: number; receiver: string };
    assert.equal(side.sha256, r.sha256);
    assert.equal(side.receiver, `rtl_tcp 127.0.0.1:${srv.port}`);
    // The file is one contiguous, pair-aligned run of what the server sent.
    const all = Buffer.concat(srv.sent);
    const at = all.indexOf(data.subarray(0, 64));
    assert.ok(at >= 0 && at % 2 === 0, 'recording starts on an I/Q pair the server sent');
    assert.ok(all.subarray(at, at + data.length).equals(data));
    await fs.rm(dir, { recursive: true, force: true });
  } finally {
    rx.stop();
    await srv.close();
  }
});

test('a recording through the simulator is whole and its sha256 matches', async () => {
  const rx = new SimBackend(10);
  await rx.start();
  try {
    const { dir, state } = await recordThrough(rx, 0.2, 240_000);
    const r = state.results[0];
    assert.equal(r.status, 'complete');
    assert.equal(r.bytes, Math.round(0.2 * 240_000) * 2);
    const data = await fs.readFile(path.join(dir, r.file));
    assert.equal(crypto.createHash('sha256').update(data).digest('hex'), r.sha256);
    await fs.rm(dir, { recursive: true, force: true });
  } finally {
    rx.stop();
  }
});

class FakeLines implements LineTransport {
  written: string[] = [];
  private listener: ((line: string) => void) | null = null;
  replies: Record<string, string> = {
    RTL_FREQ: 'RTL_FREQ_STATUS band=WX frequency_hz=162475000 mode=nfm',
    RTL_STATUS: 'RTL_SDR_STATUS connected=1 vid=0x0bda pid=0x2838 speed=high serial="00000001"',
    RTL_SIGNAL: 'RTL_SIGNAL_STATUS band=WX frequency_hz=162475000 signal_dbfs=-41.5 stereo_locked=0',
  };
  writeLine(line: string): void {
    this.written.push(line);
    const reply = this.replies[line];
    if (reply) setImmediate(() => this.listener?.(reply + '\r'));
  }
  onLine(f: (line: string) => void): void {
    this.listener = f;
  }
  close(): void {}
}

test('Tab5 serial back end reads status and sends only read-only queries', async () => {
  const lines = new FakeLines();
  const rx = new Tab5SerialBackend('COM5', () => lines, 60_000);
  try {
    const st = await rx.start(1000);
    assert.ok(st);
    assert.equal(st.present, true);
    assert.equal(st.frequency_hz, 162_475_000);
    assert.equal(st.serial, '00000001');
    assert.equal(rx.band, 'WX');
    assert.equal(rx.signalDbfs, -41.5);
    rx.command('tune=100000000');
    rx.command('bias=on');
    for (const w of lines.written) assert.ok((READ_ONLY_QUERIES as readonly string[]).includes(w), `sent ${w}`);
    assert.equal(rx.hasIq, false);
    // The recorder refuses to start instead of writing an empty file.
    const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'orcsdr-tab5-'));
    const recorder = new Recorder({ dir, source: backendSource(rx) });
    await assert.rejects(
      recorder.start({ steps: [{ frequency_hz: 162_475_000, sample_rate_sps: 240_000, seconds: 1 }] }),
      /status only/,
    );
    await fs.rm(dir, { recursive: true, force: true });
  } finally {
    rx.stop();
  }
});

test('serial port names are checked', () => {
  assert.ok(isValidSerialPortName('COM5'));
  assert.ok(isValidSerialPortName('/dev/ttyACM0'));
  assert.ok(!isValidSerialPortName('COM5; rm -rf /'));
  assert.ok(!isValidSerialPortName("COM5' ; Remove-Item"));
  assert.throws(() => new Tab5SerialBackend('/etc/passwd'), /serial port/);
  assert.deepEqual(parseKeyValues('X a=1 b="two words" c='), { a: '1', b: 'two words', c: '' });
});
