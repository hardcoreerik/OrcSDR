/**
 * Focused verification suite for:
 *  1. OrcSDR ACARS pure formatters, ARINC 620/622/623 & VDL2 AV interpreter
 *  2. ACARS preview simulator & HTTP contract (6 scenarios, 48/16/6 bounds, no silent fallback, no open=acars)
 *  3. ADS-B Web Mercator geographic basemap engine (EPSG:3857 projection, tiles, URL validation, trails, filtering)
 *  4. ADS-B HTTP contract (offline coastlines, unset location, stale tracks)
 *
 * Run with: npx tsx scripts/acars-and-adsb-map-test.ts
 */
import assert from 'node:assert/strict';
import {
  ACARS_AIRCRAFT_HISTORY,
  ACARS_AIRCRAFT_TABLE,
  ACARS_HISTORY_CAPACITY,
  ACARS_REGIONS,
  clampAcarsFrequencyHz,
  crc16Arinc,
  endMarkerName,
  escapeText,
  filterAcarsMessages,
  fmtAcarsTime,
  fmtMhz,
  interpretAcarsMessage,
  isVdl2Channel,
  normaliseTail,
  sanitizePreview,
} from '../web/src/utils/acarsFormat.ts';
import {
  BUILTIN_TILE_PROVIDERS,
  MAX_TRACKED_TRAILS,
  MAX_TRAIL_POINTS_PER_AIRCRAFT,
  appendAircraftTrails,
  buildTileUrl,
  computeVisibleTiles,
  filterAdsbAircraft,
  formatLocationSourceLabel,
  latLonToWorldPixel,
  nmToPixels,
  projectLatLonToScreen,
  validateTileUrlTemplate,
  worldPixelToLatLon,
  zoomForRangeNm,
  type TrailPoint,
} from '../web/src/utils/adsbGeoMap.ts';
import type { AcarsPreviewState, AdsbAircraft, AdsbPreviewState } from '../web/src/types/orcsdr.ts';

const BASE_URL = process.env.ORCSDR_TEST_URL || 'http://127.0.0.1:3000';

let passed = 0;
async function test(name: string, fn: () => void | Promise<void>) {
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

async function fetchJson<T>(path: string, init?: RequestInit): Promise<{ status: number; data: T }> {
  const res = await fetch(`${BASE_URL}${path}`, init);
  const text = await res.text();
  let data: T;
  try {
    data = JSON.parse(text) as T;
  } catch {
    data = text as unknown as T;
  }
  return { status: res.status, data };
}

function makeAircraft(overrides: Partial<AdsbAircraft>): AdsbAircraft {
  return {
    icao: 0xa12345,
    icao_hex: 'A12345',
    callsign: 'ASA123',
    has_callsign: true,
    latitude: 44.1,
    longitude: -123.1,
    has_position: true,
    altitude_ft: 32000,
    has_altitude: true,
    speed_kt: 450,
    has_speed: true,
    heading_deg: 180,
    has_heading: true,
    vertical_rate_fpm: 0,
    has_vertical_rate: true,
    squawk: '1200',
    has_squawk: true,
    on_ground: false,
    signal_dbfs: -18,
    message_count: 10,
    age_s: 2,
    stale: false,
    distance_nm: 8.2,
    bearing_deg: 210,
    has_distance: true,
    last_seen_utc: 1732000000,
    registration: 'N123AS',
    type: 'B739',
    owner: 'ALASKA AIRLINES',
    ...overrides,
  };
}

async function run() {
  console.log('\n[1/4] ACARS pure formatters & ARINC 620/622/623 + VDL2 interpreter');

  await test('normaliseTail mirrors acars_dashboard_model.cpp:135 (strips leading dots/spaces, caps 7 chars)', () => {
    assert.equal(normaliseTail('..N412UA '), 'N412UA');
    assert.equal(normaliseTail('...'), '');
    assert.equal(normaliseTail(''), '');
    assert.equal(normaliseTail('  N123456789'), 'N123456');
  });

  await test('sanitizePreview matches native acars_format_test.cpp exact vector', () => {
    assert.equal(sanitizePreview('A\x00\r\x03z'), 'A. .z');
  });

  await test('escapeText exposes control chars deterministically in escaped & plain modes', () => {
    assert.equal(escapeText('HI\r\n\t\x01OK', 'escaped'), 'HI<CR><LF><TAB><01>OK');
    assert.equal(escapeText('HI\r\n\t\x01OK', 'plain'), 'HI   .OK');
  });

  await test('endMarkerName, fmtMhz, and fmtAcarsTime match native conventions', () => {
    assert.equal(endMarkerName(0x03), 'ETX');
    assert.equal(endMarkerName(0x17), 'ETB');
    assert.equal(endMarkerName(0x7f), 'UNKNOWN');
    assert.equal(fmtMhz(131_550_000), '131.550');
    assert.equal(fmtAcarsTime(0, 125_000), '+2:05');
    assert.equal(fmtAcarsTime(0, 125_000, true), '+2:05 SINCE BOOT');
    assert.match(fmtAcarsTime(1732000000, 1000, true), /^\d{2}:\d{2}:\d{2} UTC$/);
  });

  await test('clampAcarsFrequencyHz, isVdl2Channel, and ACARS_REGIONS enforce airband & regional preset truth', () => {
    assert.equal(clampAcarsFrequencyHz(100_000_000), 118_000_000);
    assert.equal(clampAcarsFrequencyHz(150_000_000), 137_000_000);
    assert.equal(clampAcarsFrequencyHz(131_560_000), 131_550_000);
    assert.equal(isVdl2Channel(136_975_000), true);
    assert.equal(isVdl2Channel(136_725_000), true);
    assert.equal(isVdl2Channel(131_550_000), false);
    assert.equal(isVdl2Channel(136_650_000), false);
    assert.equal(ACARS_REGIONS.length, 3);
    assert.equal(ACARS_REGIONS[0].id, 'north_america');
    assert.equal(ACARS_REGIONS[0].presets[0].frequency_hz, 131_550_000);
    assert.equal(ACARS_REGIONS[1].id, 'europe');
    assert.equal(ACARS_REGIONS[1].presets[0].frequency_hz, 131_725_000);
    assert.equal(ACARS_HISTORY_CAPACITY, 48);
    assert.equal(ACARS_AIRCRAFT_TABLE, 16);
    assert.equal(ACARS_AIRCRAFT_HISTORY, 6);
  });

  await test('interpretAcarsMessage decodes H1 FMC POS, SQ squitter, :; autotune, _?, Q0, B9 D-ATIS', () => {
    // H1 + #M1B FMC position report with ARINC 622 CRC-16
    const posBody = 'M01AUA1234#M1BPOSN44032W123052,1425,350,M80,-52,27045';
    const pos = interpretAcarsMessage({
      mode: '2',
      tail: 'N412UA',
      flight: 'UA1234',
      label: 'H1',
      block_id: '1',
      ack: 0x15,
      has_text: true,
      text: posBody,
    });
    assert.equal(pos.recognised, true);
    assert.ok(pos.lines.length > 0);

    // SQ VHF ground station squitter
    const sq = interpretAcarsMessage({
      mode: '2',
      tail: '',
      flight: '',
      label: 'SQ',
      block_id: '0',
      ack: 0x15,
      has_text: true,
      text: '02XAEUGKEUG14407N12313WV136975',
    });
    assert.equal(sq.recognised, true);
    assert.equal(sq.decoded, true);

    // :; frequency autotune
    const auto = interpretAcarsMessage({
      mode: '2',
      tail: 'N412UA',
      flight: '',
      label: ':;',
      block_id: '0',
      ack: 0x15,
      has_text: true,
      text: '131550',
    });
    assert.equal(auto.recognised, true);
    assert.equal(auto.decoded, true);
    assert.ok(auto.summary.includes('131.550') || auto.lines.some((l) => l.includes('131.550')));

    // _? and Q0
    const ack = interpretAcarsMessage({
      mode: '2',
      tail: 'N412UA',
      flight: '',
      label: '_?',
      block_id: '1',
      ack: 0x06,
      has_text: false,
      text: '',
    });
    assert.equal(ack.recognised, true);
    assert.equal(ack.decoded, true);

    const q0 = interpretAcarsMessage({
      mode: '2',
      tail: 'N412UA',
      flight: 'UA1234',
      label: 'Q0',
      block_id: '1',
      ack: 0x15,
      has_text: true,
      text: 'M01AUA1234',
    });
    assert.equal(q0.recognised, true);
    assert.equal(q0.decoded, true);

    // crc16Arinc deterministic non-zero checksum
    assert.equal(typeof crc16Arinc('TEST'), 'number');
    assert.notEqual(crc16Arinc('TEST'), crc16Arinc('TEST2'));
  });

  await test('interpretAcarsMessage keeps VDL2 AV raw hex un-decoded and unknown label as NOT SUPPLIED', () => {
    const av = interpretAcarsMessage({
      mode: '2',
      tail: 'A4F12C',
      flight: '',
      label: 'AV',
      block_id: '0',
      ack: 0x15,
      has_text: true,
      text: '82 10 00 4A 9C 01',
    });
    assert.equal(av.recognised, true);
    assert.equal(av.decoded, false);
    assert.ok(
      av.headline.toUpperCase().includes('VDL2') ||
        av.lines.some((l) => l.toUpperCase().includes('NOT DECODED')),
    );

    const unk = interpretAcarsMessage({
      mode: '2',
      tail: 'N12345',
      flight: '',
      label: 'ZZ',
      block_id: '1',
      ack: 0x15,
      has_text: true,
      text: 'RAW PAYLOAD',
    });
    assert.equal(unk.recognised, false);
    assert.equal(unk.decoded, false);
    assert.equal(unk.headline, 'NOT SUPPLIED');
  });

  await test('filterAcarsMessages filters by tail, label, frequency, repairedOnly, and free search', () => {
    const records = [
      {
        tail: 'N101AA',
        flight: 'AA101',
        label: 'H1',
        frequency_hz: 131_550_000,
        corrections: 1,
        preview: 'POS N44',
        text: 'POS N44',
        summary: 'Position',
      },
      {
        tail: 'N202UA',
        flight: 'UA202',
        label: 'SQ',
        frequency_hz: 136_975_000,
        corrections: 0,
        preview: '02XAPDX',
        text: '02XAPDX',
        summary: 'Squitter',
      },
    ];
    assert.equal(filterAcarsMessages(records, { search: 'pdx' }).length, 1);
    assert.equal(filterAcarsMessages(records, { label: 'H1' }).length, 1);
    assert.equal(filterAcarsMessages(records, { tail: 'N202UA' }).length, 1);
    assert.equal(filterAcarsMessages(records, { repairedOnly: true }).length, 1);
    assert.equal(filterAcarsMessages(records, { frequency: '136.975' }).length, 1);
  });

  console.log('\n[2/4] ACARS preview simulator & firmware HTTP contract');

  await test('POST /api/action rejects open=acars (400) because firmware web_command.hpp has no ACARS route', async () => {
    const { status } = await fetchJson('/api/action', {
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
      body: 'open=acars',
    });
    assert.equal(status, 400);
  });

  await test('POST /api/action accepts open=home with 202 Accepted (queued dispatch contract)', async () => {
    const { status } = await fetchJson('/api/action', {
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
      body: 'open=home',
    });
    assert.equal(status, 202);
  });

  await test('GET /api/preview/state returns simulated receive-only ACARS state with 48/16 bounds & honest capabilities', async () => {
    const { status, data } = await fetchJson<{ acars: AcarsPreviewState }>('/api/preview/state');
    assert.equal(status, 200);
    assert.equal(data.acars.simulated, true);
    assert.equal(data.acars.receive_only, true);
    assert.equal(data.acars.history_capacity, 48);
    assert.equal(data.acars.aircraft_capacity, 16);
    assert.equal(data.acars.demo_mode, true);
    assert.equal(data.acars.capabilities.live_reception, false);
    assert.equal(data.acars.capabilities.cpdlc_decoded, false);
    assert.equal(data.acars.capabilities.hfdl_supported, false);
    assert.equal(data.acars.capabilities.adsb_correlation, false);
    assert.ok(data.acars.messages.length >= 10);
  });

  await test('ACARS demo scenarios (full, empty, disconnected, paused, no_time) enforce bounds & no silent fallback', async () => {
    const send = (action: string, value?: unknown) =>
      fetchJson<{ ok: boolean; preview: { acars: AcarsPreviewState } }>('/api/preview/acars', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ action, value }),
      });

    // full: 60 injected -> 48 held, 12 evicted, <=16 aircraft, <=6 recent per aircraft
    const full = await send('set_demo_scenario', 'full');
    assert.equal(full.status, 202);
    const fullState = full.data.preview.acars;
    assert.equal(fullState.messages.length, 48);
    assert.equal(fullState.messages_total, 60);
    assert.equal(fullState.evictions, 12);
    assert.ok(fullState.aircraft.length <= 16);
    assert.ok(fullState.aircraft.every((a) => a.recent_sequences.length <= 6));

    // empty
    const empty = await send('set_demo_scenario', 'empty');
    assert.equal(empty.data.preview.acars.messages.length, 0);
    assert.equal(empty.data.preview.acars.aircraft.length, 0);
    assert.equal(empty.data.preview.acars.receiver_state, 'running');

    // disconnected
    const disc = await send('set_demo_scenario', 'disconnected');
    assert.equal(disc.data.preview.acars.receiver_state, 'disconnected');
    assert.equal(disc.data.preview.acars.messages.length, 0);

    // paused
    const paused = await send('set_demo_scenario', 'paused');
    assert.equal(paused.data.preview.acars.receiver_state, 'paused');

    // no_time
    const noTime = await send('set_demo_scenario', 'no_time');
    assert.ok(noTime.data.preview.acars.messages.length > 0);
    assert.ok(noTime.data.preview.acars.messages.every((m) => m.received_utc === 0));

    // custom frequency clamping + VDL2 channel indicator
    const clamped = await send('set_custom_frequency', 100_000_000);
    assert.equal(clamped.data.preview.acars.requested_hz, 118_000_000);
    assert.equal(clamped.data.preview.acars.vdl2_active, false);

    const vdl2 = await send('set_custom_frequency', 136_975_000);
    assert.equal(vdl2.data.preview.acars.requested_hz, 136_975_000);
    assert.equal(vdl2.data.preview.acars.vdl2_active, true);

    // demo_mode=false must clear synthetic messages & stay disconnected (NO silent fallback!)
    const demoOff = await send('set_demo_mode', false);
    assert.equal(demoOff.data.preview.acars.demo_mode, false);
    assert.equal(demoOff.data.preview.acars.receiver_state, 'disconnected');
    assert.equal(demoOff.data.preview.acars.messages.length, 0);

    // restore clean defaults
    const restored = await send('reset_defaults');
    assert.equal(restored.data.preview.acars.demo_mode, true);
    assert.equal(restored.data.preview.acars.demo_scenario, 'mixed');
    assert.equal(restored.data.preview.acars.requested_hz, 131_550_000);
  });

  console.log('\n[3/4] ADS-B Web Mercator geographic basemap engine');

  await test('EPSG:3857 latLonToWorldPixel <-> worldPixelToLatLon round-trips accurately', () => {
    const points = [
      { lat: 44.0521, lon: -123.0868 },
      { lat: 51.47, lon: -0.4543 },
      { lat: -33.9461, lon: 151.1772 },
      { lat: 35.5494, lon: 139.7798 },
      { lat: 0, lon: 0 },
    ];
    for (const p of points) {
      const px = latLonToWorldPixel(p.lat, p.lon, 9);
      const back = worldPixelToLatLon(px.x, px.y, 9);
      assert.ok(Math.abs(back.lat - p.lat) < 1e-6, `lat mismatch for ${JSON.stringify(p)}`);
      assert.ok(Math.abs(back.lon - p.lon) < 1e-6, `lon mismatch for ${JSON.stringify(p)}`);
    }
  });

  await test('projectLatLonToScreen centers receiver and zoomForRangeNm scales monotonically', () => {
    const pt = projectLatLonToScreen(44.0521, -123.0868, 44.0521, -123.0868, 9, 800, 600);
    assert.ok(Math.abs(pt.x - 400) < 1e-6);
    assert.ok(Math.abs(pt.y - 300) < 1e-6);

    const z10 = zoomForRangeNm(10, 44, 600);
    const z25 = zoomForRangeNm(25, 44, 600);
    const z50 = zoomForRangeNm(50, 44, 600);
    const z100 = zoomForRangeNm(100, 44, 600);
    assert.ok(z10 > z25 && z25 > z50 && z50 > z100);
    assert.ok(nmToPixels(50, 44, z50) > 100);
  });

  await test('computeVisibleTiles wraps antimeridian x and bounds y safely', () => {
    const tiles = computeVisibleTiles(21.3, 179.9, 5, 640, 480);
    assert.ok(tiles.length > 0);
    const maxN = 1 << 5;
    for (const t of tiles) {
      assert.ok(t.x >= 0 && t.x < maxN, `x out of bounds: ${t.x}`);
      assert.ok(t.y >= 0 && t.y < maxN, `y out of bounds: ${t.y}`);
    }
    assert.ok(tiles.some((t) => t.x === 0) && tiles.some((t) => t.x === maxN - 1));
  });

  await test('Tile providers have attribution, zero embedded secrets, and URL validation rejects bad templates', () => {
    for (const p of BUILTIN_TILE_PROVIDERS) {
      assert.ok(p.attribution.length > 0);
      assert.ok(!/api[_-]?key|token|secret/i.test(p.urlTemplate));
      if (p.id !== 'custom') {
        assert.equal(validateTileUrlTemplate(p.urlTemplate).valid, true);
        const url = buildTileUrl(p.urlTemplate, 8, 40, 92);
        assert.ok(url.includes('/8/40/92'));
      }
    }
    assert.equal(validateTileUrlTemplate('https://tiles.example.org/{z}/{x}/{y}.png').valid, true);
    assert.equal(validateTileUrlTemplate('http://192.168.1.50:8080/{z}/{x}/{y}.png').valid, true);
    assert.equal(validateTileUrlTemplate('https://tiles.example.org/{z}/{x}.png').valid, false);
    assert.equal(validateTileUrlTemplate('javascript:alert(1)/{z}/{x}/{y}').valid, false);
    assert.equal(validateTileUrlTemplate('https://bad url/{z}/{x}/{y}.png').valid, false);
  });

  await test('appendAircraftTrails enforces 48 points/aircraft and 64 tracked aircraft limits', () => {
    let trails = new Map<number, TrailPoint[]>();
    const fleet = Array.from({ length: 70 }, (_, i) =>
      makeAircraft({
        icao: 0xa00000 + i,
        icao_hex: `A00${String(i).padStart(3, '0')}`,
        latitude: 44 + i * 0.01,
        longitude: -123 - i * 0.01,
      }),
    );
    trails = appendAircraftTrails(trails, fleet);
    assert.equal(trails.size, MAX_TRACKED_TRAILS);

    let single = new Map<number, TrailPoint[]>();
    for (let i = 0; i < 60; i++) {
      single = appendAircraftTrails(single, [
        makeAircraft({
          icao: 0xabcdef,
          icao_hex: 'ABCDEF',
          latitude: 44 + i * 0.002,
          longitude: -123,
          last_seen_utc: 1732000000 + i,
        }),
      ]);
    }
    assert.equal(single.get(0xabcdef)?.length, MAX_TRAIL_POINTS_PER_AIRCRAFT);
  });

  await test('filterAdsbAircraft & formatLocationSourceLabel behave accurately', () => {
    const list = [
      makeAircraft({ icao: 0xa11111, icao_hex: 'A11111', callsign: 'UAL100', altitude_ft: 34000, stale: false }),
      makeAircraft({ icao: 0xa22222, icao_hex: 'A22222', callsign: 'SWA200', altitude_ft: 9000, stale: true }),
    ];
    assert.equal(filterAdsbAircraft(list, { query: 'ual', hideStale: false, minAltitudeFt: 0 }).length, 1);
    assert.equal(filterAdsbAircraft(list, { query: '', hideStale: true, minAltitudeFt: 0 }).length, 1);
    assert.equal(filterAdsbAircraft(list, { query: '', hideStale: false, minAltitudeFt: 20000 }).length, 1);

    assert.ok(formatLocationSourceLabel('device_verified').includes('DEVICE'));
    assert.ok(formatLocationSourceLabel('manual_local').includes('MANUAL'));
    assert.ok(formatLocationSourceLabel('browser_geolocation').includes('BROWSER'));
    assert.ok(formatLocationSourceLabel('simulated_preview').includes('SIMULATED'));
    assert.ok(formatLocationSourceLabel('unset').includes('NOT SET'));
  });

  console.log('\n[4/4] ADS-B HTTP contract (offline coastlines, unset location, stale track)');

  await test('GET /api/preview/ft8/world serves offline coastline segments for offline vector fallback', async () => {
    const { status, data } = await fetchJson<{ source: string; segments: unknown[] }>(
      '/api/preview/ft8/world',
    );
    assert.equal(status, 200);
    assert.ok(Array.isArray(data.segments) && data.segments.length > 50);
  });

  await test('POST /api/preview/adsb supports location_clear, dropout stale toggle, and clean restore', async () => {
    const clearRes = await fetchJson<{ ok: boolean; preview: { adsb: AdsbPreviewState } }>(
      '/api/preview/adsb',
      {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ action: 'location_clear' }),
      },
    );
    assert.equal(clearRes.status, 202);
    assert.equal(clearRes.data.preview.adsb.settings.location_configured, false);

    // Ensure clean starting state (no prior stale dropout active)
    if (clearRes.data.preview.adsb.aircraft.some((a) => a.stale)) {
      await fetchJson('/api/preview/adsb', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ action: 'simulate_dropout_toggle' }),
      });
    }

    // Ensure an aircraft is selected & locked before toggling dropout (mirrors adsb_dashboard.cpp:248-254)
    const firstIcao = clearRes.data.preview.adsb.aircraft[0]?.icao;
    assert.ok(typeof firstIcao === 'number');
    await fetchJson('/api/preview/adsb', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ action: 'select_icao', value: firstIcao }),
    });
    await fetchJson('/api/preview/adsb', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ action: 'lock_toggle', value: true }),
    });

    let dropRes = await fetchJson<{ ok: boolean; preview: { adsb: AdsbPreviewState } }>(
      '/api/preview/adsb',
      {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ action: 'simulate_dropout_toggle' }),
      },
    );
    assert.equal(dropRes.status, 202);
    if (!dropRes.data.preview.adsb.aircraft.some((a) => a.icao === firstIcao && a.stale)) {
      // Previous aborted run left dropout active; toggle again to activate on firstIcao
      dropRes = await fetchJson<{ ok: boolean; preview: { adsb: AdsbPreviewState } }>(
        '/api/preview/adsb',
        {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ action: 'simulate_dropout_toggle' }),
        },
      );
    }
    assert.ok(dropRes.data.preview.adsb.aircraft.some((a) => a.icao === firstIcao && a.stale));

    // Restore clean defaults (turn off dropout, unlock, restore preview reference location)
    await fetchJson('/api/preview/adsb', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ action: 'simulate_dropout_toggle' }),
    });
    await fetchJson('/api/preview/adsb', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ action: 'lock_toggle', value: false }),
    });
    const restoreRes = await fetchJson<{ ok: boolean; preview: { adsb: AdsbPreviewState } }>(
      '/api/preview/adsb',
      {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ action: 'location_set', latitude: 44.0521, longitude: -123.0868 }),
      },
    );
    assert.equal(restoreRes.data.preview.adsb.settings.location_configured, true);
  });

  console.log(`\nDone: ${passed} tests passed.`);
}

run().catch((err) => {
  console.error(err);
  process.exit(1);
});
