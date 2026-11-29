import assert from 'node:assert/strict';
import http from 'node:http';
import { WebSocket } from 'ws';
import {
  FIRMWARE_ACTION_MAX_BYTES,
  FIRMWARE_OPEN_IDS,
  FIRMWARE_VOLUME_DEFAULT,
  FIRMWARE_VOLUME_MAX,
  FIRMWARE_VOLUME_STEP,
  formatBatteryPercent,
  normalizeFirmwareMode,
  validateFirmwareCommand,
  volumeToPercent,
} from '../web/src/utils/firmwareContract.ts';
import {
  fetchPreviewState,
  fetchSpectrum,
  fetchSstvPreviewBmp,
  fetchSstvStatus,
  fetchStatus,
  sendFirmwareAction,
} from '../web/src/services/api.ts';

let passed = 0;
async function test(name: string, fn: () => void | Promise<void>): Promise<void> {
  try {
    await fn();
    passed += 1;
    console.log(`  PASS  ${name}`);
  } catch (err) {
    console.error(`  FAIL  ${name}`);
    console.error(err);
    process.exitCode = 1;
  }
}

async function main(): Promise<void> {
  console.log('\n1. Source-Backed Firmware Contract Unit Checks (web_command.hpp / main.cpp)');

  await test('volume scale 0..255 maps to 0..100% accurately (main.cpp:728-736)', () => {
    assert.equal(FIRMWARE_VOLUME_DEFAULT, 128);
    assert.equal(FIRMWARE_VOLUME_MAX, 255);
    assert.equal(FIRMWARE_VOLUME_STEP, 16);
    assert.equal(volumeToPercent(0), 0);
    assert.equal(volumeToPercent(128), 50);
    assert.equal(volumeToPercent(255), 100);
    assert.equal(volumeToPercent(999), 100);
    assert.equal(volumeToPercent(-5), 0);
  });

  await test('battery_percent=-1 renders as — for unknown/headless P4 boards (main.cpp:11740)', () => {
    assert.equal(formatBatteryPercent(-1), '—');
    assert.equal(formatBatteryPercent(undefined), '—');
    assert.equal(formatBatteryPercent(0), '0%');
    assert.equal(formatBatteryPercent(94), '94%');
  });

  await test('status.mode normalization handles real firmware demod labels & audio gating (main.cpp:2936, 8410)', () => {
    const wbfm = normalizeFirmwareMode('WBFM');
    assert.equal(wbfm.display, 'WBFM');
    assert.equal(wbfm.isFm, true);
    assert.equal(wbfm.audioSupported, true);

    const css = normalizeFirmwareMode('CSS');
    assert.equal(css.display, 'CSS (LORA)');
    assert.equal(css.isLora, true);
    assert.equal(css.audioSupported, false);

    assert.equal(normalizeFirmwareMode('P25 C4FM').audioSupported, false);
    assert.equal(normalizeFirmwareMode('1090').audioSupported, false);
    assert.equal(normalizeFirmwareMode('POCSAG1200').audioSupported, false);
    assert.equal(normalizeFirmwareMode('USB').audioSupported, true);
    assert.equal(normalizeFirmwareMode('NFM').audioSupported, true);
    assert.equal(normalizeFirmwareMode('fm').isFm, true);
    assert.equal(normalizeFirmwareMode('lora').isLora, true);
  });

  await test('web_command.hpp exact 14 open= IDs, 7 literals, tune= bounds, and 47-byte cap', () => {
    assert.equal(FIRMWARE_OPEN_IDS.size, 14);
    for (const lit of [
      'volume_down',
      'volume_up',
      'sound_toggle',
      'span_down',
      'span_up',
      'step_down',
      'step_up',
    ]) {
      assert.equal(validateFirmwareCommand(lit).valid, true, lit);
    }
    for (const id of FIRMWARE_OPEN_IDS) {
      assert.equal(validateFirmwareCommand(`open=${id}`).valid, true, `open=${id}`);
    }
    for (const unsupported of [
      'ft8',
      'pocsag',
      'sstv',
      'ais',
      'acars',
      'dead_air',
      'wifi_analysis',
      'visualizer',
    ]) {
      assert.equal(validateFirmwareCommand(`open=${unsupported}`).valid, false, unsupported);
    }
    assert.equal(validateFirmwareCommand('tune=24000').valid, true);
    assert.equal(validateFirmwareCommand('tune=1766000000').valid, true);
    assert.equal(validateFirmwareCommand('tune=23999').valid, false);
    assert.equal(validateFirmwareCommand('tune=1766000001').valid, false);
    assert.equal(validateFirmwareCommand('tune=89.7').valid, false);
    assert.equal(validateFirmwareCommand('volume_up ').valid, false);
    assert.equal(validateFirmwareCommand('').valid, false);
    assert.equal(validateFirmwareCommand('a'.repeat(FIRMWARE_ACTION_MAX_BYTES + 1)).valid, false);
  });

  console.log('\n2. Real Tab5 Firmware Fixture Server Tests (No Preview Endpoints, 409 Busy Retry, 0-byte Spectrum)');

  let busyOnce = true;
  let spectrumCall = 0;
  let force403 = false;

  const fixtureServer = http.createServer((req, res) => {
    const url = req.url ?? '/';
    if (url === '/api/status') {
      // Verbatim web_console.cpp:135-162 JSON fixture (real Tab5 boot/headless state)
      res.writeHead(200, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' });
      res.end(
        JSON.stringify({
          wifi_ip: '192.168.1.42',
          wifi_connected: true,
          usb_connected: true,
          rtl_ready: true,
          receiving: true,
          sound_enabled: true,
          stereo: true,
          rds_carrier: true,
          rds_locked: true,
          program_service: 'KLCC',
          radio_text: 'Real Tab5 Fixture',
          pi_code: '2C4E',
          recording: false,
          mode: 'WBFM',
          frequency_hz: 89700000,
          requested_frequency_hz: 89700000,
          span_hz: 960000,
          step_hz: 100000,
          filter_bandwidth_hz: 180000,
          effective_sps: 960000,
          battery_percent: -1,
          signal_dbfs: -15.2,
          left_dbfs: 6.4,
          right_dbfs: 6.1,
          volume: 128,
          clock: '12:00:00',
          date: '2026-11-28',
          recent: [{ id: 'fm', title: 'FM RADIO' }],
          spectrum: [],
          web: { enabled: true },
        }),
      );
      return;
    }
    if (url === '/api/spectrum') {
      spectrumCall += 1;
      res.writeHead(200, { 'Content-Type': 'application/octet-stream' });
      // First call simulates pre-FFT boot state (0 bytes, web_console.cpp:490); second call returns 64 bins
      if (spectrumCall === 1) {
        res.end(Buffer.alloc(0));
      } else {
        res.end(Buffer.alloc(64, 42));
      }
      return;
    }
    if (url === '/api/preview/state') {
      res.writeHead(404, { 'Content-Type': 'text/plain' });
      res.end('Not Found');
      return;
    }
    if (url === '/api/action' && req.method === 'POST') {
      let body = '';
      req.on('data', (chunk) => {
        body += chunk;
      });
      req.on('end', () => {
        if (force403) {
          res.writeHead(403, { 'Content-Type': 'text/plain' });
          res.end('origin rejected');
          return;
        }
        if (busyOnce) {
          busyOnce = false;
          res.writeHead(409, { 'Content-Type': 'text/plain' });
          res.end('busy');
          return;
        }
        res.writeHead(202, { 'Content-Type': 'text/plain' });
        res.end('ok');
      });
      return;
    }
    res.writeHead(404);
    res.end();
  });

  await new Promise<void>((resolve) => fixtureServer.listen(0, '127.0.0.1', resolve));
  const addr = fixtureServer.address();
  assert(addr && typeof addr === 'object');
  const fixtureBase = `http://127.0.0.1:${addr.port}`;

  // Temporarily shim global fetch to resolve relative /api/* paths against the real-firmware fixture server
  const origFetch = globalThis.fetch;
  globalThis.fetch = ((input: RequestInfo | URL, init?: RequestInit) => {
    const resolved =
      typeof input === 'string' && input.startsWith('/') ? `${fixtureBase}${input}` : input;
    return origFetch(resolved, init);
  }) as typeof fetch;

  try {
    await test('fetchStatus parses real Tab5 JSON (mode=WBFM, volume=128, battery=-1, spectrum=[])', async () => {
      const { status } = await fetchStatus();
      assert.equal(status.mode, 'WBFM');
      assert.equal(status.volume, 128);
      assert.equal(status.battery_percent, -1);
      assert.deepEqual(status.spectrum, []);
    });

    await test('fetchPreviewState returns { available: false, status: 404 } on real hardware', async () => {
      const probe = await fetchPreviewState();
      assert.equal(probe.available, false);
      assert.equal(probe.status, 404);
      assert.equal(probe.state, null);
    });

    await test('fetchSpectrum accepts both 0-byte boot frame and 64-byte live frame', async () => {
      const empty = await fetchSpectrum();
      assert.equal(empty.length, 0);
      const live = await fetchSpectrum();
      assert.equal(live.length, 64);
      assert.equal(live[0], 42);
    });

    await test('sendFirmwareAction retries 409 Conflict (1-slot 400ms busy) and succeeds on 202', async () => {
      const res = await sendFirmwareAction('volume_up');
      assert.equal(res.ok, true);
      assert.equal(res.status, 202);
      assert.equal(res.retries, 1);
    });

    await test('sendFirmwareAction surfaces 403 origin rejected honestly without fabricating success', async () => {
      force403 = true;
      const res = await sendFirmwareAction('step_up');
      assert.equal(res.ok, false);
      assert.equal(res.status, 403);
      assert.equal(res.message, 'origin rejected');
      force403 = false;
    });

    await test('sendFirmwareAction rejects unsupported open=ft8 client-side with 400', async () => {
      const res = await sendFirmwareAction('open=ft8');
      assert.equal(res.ok, false);
      assert.equal(res.status, 400);
    });
  } finally {
    globalThis.fetch = origFetch;
    await new Promise<void>((resolve) => fixtureServer.close(() => resolve()));
  }

  console.log('\n3. Live Preview Server Contract & Regression Checks (http://127.0.0.1:3000)');
  const BASE = 'http://127.0.0.1:3000';

  await test('GET /api/status matches firmware volume (0..255) and mode string (WBFM)', async () => {
    await origFetch(`${BASE}/api/action`, {
      method: 'POST',
      headers: { 'Content-Type': 'text/plain' },
      body: 'open=fm',
    });
    const res = await origFetch(`${BASE}/api/status`);
    assert.equal(res.status, 200);
    const data = (await res.json()) as Record<string, unknown>;
    assert.equal(data.mode, 'WBFM');
    assert.equal(typeof data.volume, 'number');
    assert.ok((data.volume as number) >= 0 && (data.volume as number) <= 255);
    assert.equal(Array.isArray(data.spectrum) && (data.spectrum as number[]).length, 64);
  });

  await test('POST /api/action enforces step-16 volume, strict whitespace, origin check, and open= allowlist', async () => {
    const s0 = (await (await origFetch(`${BASE}/api/status`)).json()) as { volume: number };
    const upRes = await origFetch(`${BASE}/api/action`, {
      method: 'POST',
      headers: { 'Content-Type': 'text/plain' },
      body: 'volume_up',
    });
    assert.equal(upRes.status, 202);
    const s1 = (await (await origFetch(`${BASE}/api/status`)).json()) as { volume: number };
    assert.equal(s1.volume, Math.min(255, s0.volume + 16));

    // Restore volume
    await origFetch(`${BASE}/api/action`, {
      method: 'POST',
      headers: { 'Content-Type': 'text/plain' },
      body: 'volume_down',
    });

    // Strict whitespace rejection (matching web_command.hpp)
    const wsRes = await origFetch(`${BASE}/api/action`, {
      method: 'POST',
      headers: { 'Content-Type': 'text/plain' },
      body: 'volume_up ',
    });
    assert.equal(wsRes.status, 400);

    // Unsupported open=ft8 rejected
    const ft8Res = await origFetch(`${BASE}/api/action`, {
      method: 'POST',
      headers: { 'Content-Type': 'text/plain' },
      body: 'open=ft8',
    });
    assert.equal(ft8Res.status, 400);

    // Cross-origin rejected
    const corsRes = await origFetch(`${BASE}/api/action`, {
      method: 'POST',
      headers: {
        'Content-Type': 'text/plain',
        Origin: 'http://untrusted.example',
      },
      body: 'volume_up',
    });
    assert.equal(corsRes.status, 403);
  });

  await test('WS /api/audio/stream emits valid ORCA v1 32B+1920B frames on WBFM and silence on LoRa CSS', async () => {
    await origFetch(`${BASE}/api/action`, {
      method: 'POST',
      headers: { 'Content-Type': 'text/plain' },
      body: 'open=fm',
    });

    const readOnePacket = (): Promise<Buffer> =>
      new Promise((resolve, reject) => {
        const ws = new WebSocket('ws://127.0.0.1:3000/api/audio/stream', {
          origin: 'http://127.0.0.1:3000',
        });
        const timer = setTimeout(() => {
          ws.close();
          reject(new Error('WS timeout'));
        }, 3000);
        ws.once('message', (data) => {
          clearTimeout(timer);
          ws.close();
          resolve(Buffer.isBuffer(data) ? data : Buffer.from(data as ArrayBuffer));
        });
        ws.once('error', (e) => {
          clearTimeout(timer);
          reject(e);
        });
      });

    const fmPkt = await readOnePacket();
    assert.equal(fmPkt.byteLength, 32 + 960 * 2);
    assert.equal(fmPkt.readUInt32LE(0), 0x4143524f); // 'ORCA'
    assert.equal(fmPkt.readUInt16LE(4), 1); // version 1
    assert.equal(fmPkt.readUInt16LE(6), 32); // header_bytes
    assert.equal(fmPkt.readUInt32LE(20), 48000); // sample_rate
    assert.equal(fmPkt.readUInt16LE(24), 960); // frames
    assert.equal(fmPkt.readUInt8(26), 1); // mono
    assert.equal(fmPkt.readUInt8(27), 1); // s16le

    let fmNonZero = 0;
    for (let i = 0; i < 960; i++) {
      if (fmPkt.readInt16LE(32 + i * 2) !== 0) fmNonZero += 1;
    }
    assert.ok(fmNonZero > 100, 'Expected non-zero audio samples in WBFM mode');

    // Switch to LoRa (mode="CSS") -> audio must be silent per main.cpp:8410
    await origFetch(`${BASE}/api/action`, {
      method: 'POST',
      headers: { 'Content-Type': 'text/plain' },
      body: 'open=lora',
    });
    const loraStatus = (await (await origFetch(`${BASE}/api/status`)).json()) as { mode: string };
    assert.equal(loraStatus.mode, 'CSS');

    const loraPkt = await readOnePacket();
    assert.equal(loraPkt.byteLength, 32 + 960 * 2);
    let loraPeak = 0;
    for (let i = 0; i < 960; i++) {
      const v = Math.abs(loraPkt.readInt16LE(32 + i * 2));
      if (v > loraPeak) loraPeak = v;
    }
    assert.equal(loraPeak, 0, 'Expected silent PCM in RtlBand::lora (main.cpp:8410)');

    // Restore FM mode
    await origFetch(`${BASE}/api/action`, {
      method: 'POST',
      headers: { 'Content-Type': 'text/plain' },
      body: 'open=fm',
    });
  });

  await test('SSTV read-only export client handles none/404, valid 64px BMP, image change, 500/corrupt recovery & disconnect', async () => {
    // Build minimal valid 64x48 24-bit BMP fixture mirroring sstv_export.cpp:70-124 (54 + 64*3*48 = 9270 B)
    const makeBmp = (height: number, fillByte: number): Buffer => {
      const pixelBytes = 64 * 3 * height;
      const buf = Buffer.alloc(54 + pixelBytes, fillByte);
      buf[0] = 0x42; // 'B'
      buf[1] = 0x4d; // 'M'
      buf.writeUInt32LE(54 + pixelBytes, 2);
      buf.writeUInt32LE(54, 10);
      buf.writeUInt32LE(40, 14);
      buf.writeInt32LE(64, 18);
      buf.writeInt32LE(height, 22);
      buf.writeUInt16LE(1, 26);
      buf.writeUInt16LE(24, 28);
      buf.writeUInt32LE(pixelBytes, 34);
      return buf;
    };

    let scenario: 'none' | 'img1' | 'img2' | 'err500' | 'corrupt_bmp' | 'bad_json' = 'none';
    const sstvServer = http.createServer((req, res) => {
      res.setHeader('Cache-Control', 'no-store');
      if (req.url === '/api/sstv') {
        if (scenario === 'none') {
          res.writeHead(200, { 'Content-Type': 'application/json' });
          res.end(JSON.stringify({ none: true }));
          return;
        }
        if (scenario === 'err500') {
          res.writeHead(500, { 'Content-Type': 'text/plain' });
          res.end('internal error');
          return;
        }
        if (scenario === 'bad_json') {
          res.writeHead(200, { 'Content-Type': 'application/json' });
          res.end(JSON.stringify({ unexpected: 'shape' }));
          return;
        }
        const serial = scenario === 'img2' ? 8 : 7;
        const previewHeight = scenario === 'img2' ? 50 : 48;
        res.writeHead(200, { 'Content-Type': 'application/json' });
        res.end(
          JSON.stringify({
            none: false,
            serial,
            session_id: serial + 10,
            frequency_hz: serial === 8 ? 145800000 : 14230000,
            utc_epoch: 1700000000 + serial,
            mode: serial === 8 ? 'PD 120' : 'ROBOT 36',
            width: serial === 8 ? 640 : 320,
            height: serial === 8 ? 496 : 240,
            rows: serial === 8 ? 496 : 240,
            partial: false,
            start_unknown: false,
            vis_code: serial === 8 ? 95 : 8,
            sync_locked: 240,
            sync_missed: 0,
            identification: 'VIS CONFIRMED',
            end: 'COMPLETE',
            filename: `sstv_${serial}.bmp`,
            preview_width: 64,
            preview_height: previewHeight,
          }),
        );
        return;
      }
      if (req.url === '/api/sstv/preview') {
        if (scenario === 'none') {
          res.writeHead(404, { 'Content-Type': 'text/plain' });
          res.end('none');
          return;
        }
        if (scenario === 'err500') {
          res.writeHead(500, { 'Content-Type': 'text/plain' });
          res.end('bmp read error');
          return;
        }
        if (scenario === 'corrupt_bmp') {
          res.writeHead(200, { 'Content-Type': 'image/bmp' });
          res.end(Buffer.from('NOT_A_BMP_FILE'));
          return;
        }
        const bmp = scenario === 'img2' ? makeBmp(50, 0xaa) : makeBmp(48, 0x55);
        res.writeHead(200, { 'Content-Type': 'image/bmp' });
        res.end(bmp);
        return;
      }
      res.writeHead(404);
      res.end('not found');
    });

    await new Promise<void>((resolve) => sstvServer.listen(0, '127.0.0.1', resolve));
    const port = (sstvServer.address() as { port: number }).port;
    const sstvBase = `http://127.0.0.1:${port}`;
    globalThis.fetch = ((input: RequestInfo | URL, init?: RequestInit) => {
      const urlStr = typeof input === 'string' ? input : input instanceof URL ? input.href : input.url;
      const rewritten = urlStr.startsWith('/') ? `${sstvBase}${urlStr}` : urlStr;
      return origFetch(rewritten, init);
    }) as typeof fetch;

    try {
      // 1. Empty state ({"none":true} + 404 "none")
      scenario = 'none';
      const emptyMeta = await fetchSstvStatus();
      assert.equal(emptyMeta.ok, true);
      assert.equal(emptyMeta.data?.none, true);
      const emptyBmp = await fetchSstvPreviewBmp();
      assert.equal(emptyBmp.ok, false);
      assert.equal(emptyBmp.status, 404);
      assert.equal(emptyBmp.notFound, true);

      // 2. Populated state (serial 7, 64x48 BMP = 9270 bytes)
      scenario = 'img1';
      const meta1 = await fetchSstvStatus();
      assert.equal(meta1.ok, true);
      assert.equal(meta1.data?.none, false);
      assert.equal(meta1.data?.serial, 7);
      assert.equal(meta1.data?.preview_width, 64);
      assert.equal(meta1.data?.preview_height, 48);
      const bmp1 = await fetchSstvPreviewBmp();
      assert.equal(bmp1.ok, true);
      assert.equal(bmp1.bytes, 54 + 64 * 3 * 48);

      // 3. Image change (serial 7 -> 8, 64x50 BMP = 9654 bytes)
      scenario = 'img2';
      const meta2 = await fetchSstvStatus();
      assert.equal(meta2.ok, true);
      assert.equal(meta2.data?.serial, 8);
      assert.equal(meta2.data?.mode, 'PD 120');
      const bmp2 = await fetchSstvPreviewBmp();
      assert.equal(bmp2.ok, true);
      assert.equal(bmp2.bytes, 54 + 64 * 3 * 50);

      // 4. Malformed JSON, 500 error, and corrupt BMP rejection
      scenario = 'bad_json';
      const badJson = await fetchSstvStatus();
      assert.equal(badJson.ok, false);

      scenario = 'err500';
      const err500Meta = await fetchSstvStatus();
      assert.equal(err500Meta.ok, false);
      assert.equal(err500Meta.status, 500);
      const err500Bmp = await fetchSstvPreviewBmp();
      assert.equal(err500Bmp.ok, false);
      assert.equal(err500Bmp.status, 500);

      scenario = 'corrupt_bmp';
      const corruptBmp = await fetchSstvPreviewBmp();
      assert.equal(corruptBmp.ok, false);
      assert.match(corruptBmp.error ?? '', /Invalid BMP/);

      // 5. Recovery back to valid image
      scenario = 'img2';
      const recovered = await fetchSstvPreviewBmp();
      assert.equal(recovered.ok, true);
      assert.equal(recovered.bytes, 54 + 64 * 3 * 50);
    } finally {
      await new Promise<void>((resolve) => sstvServer.close(() => resolve()));
      // 6. Disconnected server handling
      const disconnected = await fetchSstvStatus();
      assert.equal(disconnected.ok, false);
      assert.equal(disconnected.status, 0);
      globalThis.fetch = origFetch;
    }
  });

  await test('Legacy TV console (/legacy), /web_audio.js, /badge.png, /api/audio, /api/sstv & preview routes stay healthy', async () => {
    for (const route of [
      '/legacy',
      '/web_audio.js',
      '/badge.png',
      '/api/spectrum',
      '/api/audio',
      '/api/sstv',
      '/api/preview/state',
      '/api/preview/ft8/waterfall',
      '/api/preview/ft8/world',
      '/api/preview/lora/export.csv',
      '/api/preview/sstv/audio-comb',
      '/api/preview/sstv/image/0',
    ]) {
      const res = await origFetch(`${BASE}${route}`);
      assert.equal(res.status, 200, `${route} expected 200, got ${res.status}`);
    }

    // Seeded preview gallery populates /api/sstv & /api/sstv/preview (200 image/bmp, 64px wide)
    const sstvPopulated = await origFetch(`${BASE}/api/sstv/preview`);
    assert.equal(sstvPopulated.status, 200);
    assert.match(sstvPopulated.headers.get('content-type') ?? '', /image\/bmp/);
    const bmpBuf = Buffer.from(await sstvPopulated.arrayBuffer());
    assert.ok(bmpBuf.byteLength >= 54 && bmpBuf[0] === 0x42 && bmpBuf[1] === 0x4d);
    assert.equal(bmpBuf.readInt32LE(18), 64);

    // Clearing gallery switches /api/sstv to {"none":true} and /api/sstv/preview to 404 "none"
    const clearRes = await origFetch(`${BASE}/api/preview/sstv`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ action: 'clear_gallery' }),
    });
    assert.equal(clearRes.status, 202);
    const emptyMeta = (await (await origFetch(`${BASE}/api/sstv`)).json()) as { none: boolean };
    assert.equal(emptyMeta.none, true);
    const emptyPreview = await origFetch(`${BASE}/api/sstv/preview`);
    assert.equal(emptyPreview.status, 404);
    assert.equal(await emptyPreview.text(), 'none');

    // Restore seeded gallery cleanly
    const restoreRes = await origFetch(`${BASE}/api/preview/sstv`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ action: 'restore_sample_gallery' }),
    });
    assert.equal(restoreRes.status, 202);
  });

  if (process.exitCode && process.exitCode !== 0) {
    console.error(`\nContract suite failed (${passed} passed).`);
  } else {
    console.log(`\nAll ${passed} firmware contract & integration tests PASSED.`);
  }
}

void main();
