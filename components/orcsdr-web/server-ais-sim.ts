/**
 * Isolated preview-only AIS simulator for OrcSDR web development & review.
 *
 * Mirrors the exact bounded snapshot contract and dual-channel RF architecture of:
 *  - apps/orcsdr-tab5/ui/ais_dashboard.hpp (Snapshot, Target, Message, Event, kTargets=32, kMessages=16, kEvents=14, TrackFix[8])
 *  - apps/orcsdr-tab5/ui/ais_receiver.hpp (162.000 MHz center, 240 kS/s, simultaneous AIS 1 161.975 MHz / AIS 2 162.025 MHz)
 *  - apps/orcsdr-tab5/ui/ais_radio.cpp (6-min stale threshold, 20-min prune, parse-refused exclusion)
 *  - apps/orcsdr-tab5/ui/ais_app.cpp (fixed channel toggles, long_range/nmea/journal unavailable in current build)
 *
 * CRITICAL: Strictly preview-only (`simulated: true`, `test_replay: true`, `receive_only: true`).
 * Never used when connected to a real or unverified device. Turning `demo_mode` off clears
 * synthetic data and transitions to `disconnected` with zero silent fallback.
 */

import {
  AIS_CENTER_HZ,
  AIS_MAX_EVENTS,
  AIS_MAX_HISTORY_FIXES,
  AIS_MAX_MESSAGES,
  AIS_MAX_TARGETS,
  AIS_POSITION_STALE_S,
  AIS_SPECTRUM_BINS,
  AIS_STREAM_RATE_SPS,
  describeAisShipType,
  formatAisPosition,
  normalizeAisNavStatus,
} from './web/src/utils/aisProtocol';
import type {
  AisDemoScenario,
  AisEvent,
  AisMessage,
  AisPreviewState,
  AisReceiveState,
  AisTarget,
  AisTrackFix,
} from './web/src/types/orcsdr';

interface SimVesselSeed {
  identity_kind: 'mmsi' | 'source_id28';
  mmsi: number;
  source_id28: number;
  station: AisTarget['station'];
  name: string;
  callsign: string;
  destination: string;
  ship_type: number;
  nav_status_code: number | null;
  has_position: boolean;
  lat: number;
  lon: number;
  has_speed: boolean;
  speed_tenths_kn: number;
  has_course: boolean;
  course_tenths_deg: number;
  has_heading: boolean;
  heading_deg: number;
  last_type: number;
  channel: 1 | 2;
  stale_override?: boolean;
  heard_age_offset_s: number;
  pos_age_offset_s: number;
  history_offsets?: Array<{ dLat: number; dLon: number; age_s: number }>;
  raw_hex: string;
  raw_truncated?: boolean;
}

// Example Oregon-coast test replay fleet inspired by docs/evidence/ais/wiki/ais_1_map.png..ais_3_messages.png
// Uses clearly synthetic test identities and edge cases (unnamed, stale, no-position, sentinel HDG=511, Type 28 Source ID).
const EXAMPLE_SEEDS: SimVesselSeed[] = [
  {
    identity_kind: 'mmsi',
    mmsi: 366900001,
    source_id28: 0,
    station: 'vessel_a',
    name: 'PACIFIC HORIZON',
    callsign: 'WDF4102',
    destination: 'NEWPORT OR',
    ship_type: 70,
    nav_status_code: 0,
    has_position: true,
    lat: 44.2218,
    lon: -124.4820,
    has_speed: true,
    speed_tenths_kn: 123,
    has_course: true,
    course_tenths_deg: 3525, // 352.5° COG
    has_heading: true,
    heading_deg: 356, // 356° True Heading (distinct from COG due to leeway/current)
    last_type: 1,
    channel: 1,
    heard_age_offset_s: 4,
    pos_age_offset_s: 4,
    history_offsets: [
      { dLat: -0.045, dLon: 0.008, age_s: 210 },
      { dLat: -0.036, dLon: 0.006, age_s: 165 },
      { dLat: -0.027, dLon: 0.005, age_s: 120 },
      { dLat: -0.018, dLon: 0.003, age_s: 75 },
      { dLat: -0.009, dLon: 0.001, age_s: 35 },
      { dLat: 0, dLon: 0, age_s: 4 },
    ],
    raw_hex: '04578A0010003D09047EAB53008B710D4606609181C0',
  },
  {
    identity_kind: 'mmsi',
    mmsi: 366900002,
    source_id28: 0,
    station: 'vessel_a',
    name: 'CASCADE MARINER',
    callsign: 'WDE8821',
    destination: 'COOS BAY',
    ship_type: 80,
    nav_status_code: 0,
    has_position: true,
    lat: 43.9205,
    lon: -124.7307,
    has_speed: true,
    speed_tenths_kn: 75,
    has_course: true,
    course_tenths_deg: 1940,
    has_heading: true,
    heading_deg: 191,
    last_type: 3,
    channel: 2,
    heard_age_offset_s: 6,
    pos_age_offset_s: 7,
    history_offsets: [
      { dLat: 0.032, dLon: 0.011, age_s: 240 },
      { dLat: 0.024, dLon: 0.008, age_s: 180 },
      { dLat: 0.016, dLon: 0.005, age_s: 120 },
      { dLat: 0.008, dLon: 0.002, age_s: 60 },
      { dLat: 0, dLon: 0, age_s: 7 },
    ],
    raw_hex: '0C578A00201C4A1987F24B911033A50F8819C0A01200',
  },
  {
    identity_kind: 'mmsi',
    mmsi: 366900011,
    source_id28: 0,
    station: 'vessel_b',
    name: 'WILLAMETTE BREEZE',
    callsign: 'WXY904',
    destination: '',
    ship_type: 36,
    nav_status_code: null, // Class B does not transmit nav_status
    has_position: true,
    lat: 44.0392,
    lon: -124.3704,
    has_speed: true,
    speed_tenths_kn: 52,
    has_course: true,
    course_tenths_deg: 2784,
    has_heading: false, // Heading sentinel 511 (not available on Class B)
    heading_deg: 511,
    last_type: 18,
    channel: 1,
    heard_age_offset_s: 11,
    pos_age_offset_s: 11,
    history_offsets: [
      { dLat: -0.005, dLon: 0.024, age_s: 190 },
      { dLat: -0.003, dLon: 0.016, age_s: 125 },
      { dLat: -0.001, dLon: 0.008, age_s: 60 },
      { dLat: 0, dLon: 0, age_s: 11 },
    ],
    raw_hex: '48578A00B000034048C5E2219A40AE01FF8000040000',
  },
  {
    identity_kind: 'mmsi',
    mmsi: 366900003,
    source_id28: 0,
    station: 'vessel_a',
    name: '', // Explicitly unnamed (Type 5 static not yet received)
    callsign: '',
    destination: '',
    ship_type: 0,
    nav_status_code: 1, // AT ANCHOR
    has_position: true,
    lat: 44.4000,
    lon: -124.2100,
    has_speed: true,
    speed_tenths_kn: 0,
    has_course: false, // COG sentinel 3600 (not available while anchored)
    course_tenths_deg: 3600,
    has_heading: true,
    heading_deg: 245,
    last_type: 2,
    channel: 2,
    heard_age_offset_s: 14,
    pos_age_offset_s: 14,
    history_offsets: [{ dLat: 0, dLon: 0, age_s: 14 }],
    raw_hex: '08578A003100000047D928019B81E000F50000000000',
  },
  {
    identity_kind: 'mmsi',
    mmsi: 3669999,
    source_id28: 0,
    station: 'base_station',
    name: '', // Type 4 base station carries no name
    callsign: '',
    destination: '',
    ship_type: 0,
    nav_status_code: null,
    has_position: true,
    lat: 44.5800,
    lon: -124.0600,
    has_speed: false,
    speed_tenths_kn: 1023,
    has_course: false,
    course_tenths_deg: 3600,
    has_heading: false,
    heading_deg: 511,
    last_type: 4,
    channel: 2,
    heard_age_offset_s: 5,
    pos_age_offset_s: 5,
    raw_hex: '100038013707E90B1C17001E854A9021C00000000000',
  },
  {
    identity_kind: 'mmsi',
    mmsi: 993661001,
    source_id28: 0,
    station: 'aid_physical',
    name: 'YAQUINA APPROACH BUOY 1',
    callsign: '',
    destination: '',
    ship_type: 0,
    nav_status_code: null,
    has_position: true,
    lat: 44.6145,
    lon: -124.1320,
    has_speed: false,
    speed_tenths_kn: 1023,
    has_course: false,
    course_tenths_deg: 3600,
    has_heading: false,
    heading_deg: 511,
    last_type: 21,
    channel: 1,
    heard_age_offset_s: 17,
    pos_age_offset_s: 17,
    raw_hex: '54EC986A9250725059415155494E412042554F5920310010489A2C1B80',
  },
  {
    identity_kind: 'mmsi',
    mmsi: 993661002,
    source_id28: 0,
    station: 'aid_virtual',
    name: 'VIRTUAL REEF MARKER',
    callsign: '',
    destination: '',
    ship_type: 0,
    nav_status_code: null,
    has_position: true,
    lat: 43.8420,
    lon: -124.4210,
    has_speed: false,
    speed_tenths_kn: 1023,
    has_course: false,
    course_tenths_deg: 3600,
    has_heading: false,
    heading_deg: 511,
    last_type: 21,
    channel: 2,
    heard_age_offset_s: 23,
    pos_age_offset_s: 23,
    raw_hex: '54EC986AA250725649525455414C204D41524B0010489A2C1B82',
  },
  {
    // Type 28 Single-Slot AtoN (ITU-R M.1371-6 02/2026) — uses SOURCE ID, NEVER MMSI!
    identity_kind: 'source_id28',
    mmsi: 0,
    source_id28: 14820412,
    station: 'aid_2026',
    name: '', // Type 28 carries no name (ais_protocol.hpp:37)
    callsign: '',
    destination: '',
    ship_type: 0,
    nav_status_code: null,
    has_position: true,
    lat: 44.3120,
    lon: -124.5100,
    has_speed: false,
    speed_tenths_kn: 1023,
    has_course: false,
    course_tenths_deg: 3600,
    has_heading: false,
    heading_deg: 511,
    last_type: 28,
    channel: 1,
    heard_age_offset_s: 29,
    pos_age_offset_s: 29,
    raw_hex: '700E2243C38047F01A2C910080041200C00100000000',
  },
  {
    identity_kind: 'mmsi',
    mmsi: 111366901,
    source_id28: 0,
    station: 'sar_aircraft',
    name: 'COAST GUARD 6542',
    callsign: 'CG6542',
    destination: '',
    ship_type: 51,
    nav_status_code: null,
    has_position: true,
    lat: 44.4920,
    lon: -124.6450,
    has_speed: true,
    speed_tenths_kn: 1150, // Type 9 whole knots: 115 kn (1150 tenths) -> note >102.2 kn aircraft speed
    has_course: true,
    course_tenths_deg: 1120,
    has_heading: false, // Type 9 has no true heading field
    heading_deg: 511,
    last_type: 9,
    channel: 1,
    heard_age_offset_s: 9,
    pos_age_offset_s: 9,
    history_offsets: [
      { dLat: 0.048, dLon: -0.110, age_s: 45 },
      { dLat: 0.024, dLon: -0.055, age_s: 25 },
      { dLat: 0, dLon: 0, age_s: 9 },
    ],
    raw_hex: '2406A3A9D00B70147B012419D2046000000000000000',
  },
  {
    // Stale position example (> 360s position age)
    identity_kind: 'mmsi',
    mmsi: 366900099,
    source_id28: 0,
    station: 'vessel_a',
    name: 'OREGON TRADER',
    callsign: 'WDF9901',
    destination: 'ASTORIA',
    ship_type: 70,
    nav_status_code: 7, // FISHING
    has_position: true,
    lat: 43.7610,
    lon: -124.8250,
    has_speed: true,
    speed_tenths_kn: 34,
    has_course: true,
    course_tenths_deg: 2250,
    has_heading: true,
    heading_deg: 228,
    last_type: 1,
    channel: 2,
    stale_override: true,
    heard_age_offset_s: 410,
    pos_age_offset_s: 410,
    history_offsets: [
      { dLat: 0.015, dLon: 0.012, age_s: 520 },
      { dLat: 0.007, dLon: 0.006, age_s: 465 },
      { dLat: 0, dLon: 0, age_s: 410 },
    ],
    raw_hex: '04578A06370022047E2101193808CA0E400000000000',
  },
  {
    // Static-only station (Type 5 received, NO position transmitted yet)
    identity_kind: 'mmsi',
    mmsi: 366900055,
    source_id28: 0,
    station: 'vessel_a',
    name: 'COLUMBIA SPIRIT',
    callsign: 'WDE5512',
    destination: 'PORTLAND',
    ship_type: 71,
    nav_status_code: null,
    has_position: false,
    lat: 91.0, // Sentinel not available
    lon: 181.0, // Sentinel not available
    has_speed: false,
    speed_tenths_kn: 1023,
    has_course: false,
    course_tenths_deg: 3600,
    has_heading: false,
    heading_deg: 511,
    last_type: 5,
    channel: 1,
    heard_age_offset_s: 34,
    pos_age_offset_s: 0,
    raw_hex: '14578A03700018E42057444535353132434F4C554D4249412053504952495400470100504F52544C414E4400',
  },
];

export class AisPreviewSimulator {
  private demoMode = true;
  private demoScenario: AisDemoScenario = 'mixed';
  private receiver: AisReceiveState = 'ready';
  private receiverSettled = true;
  private rtlTcp = false;
  private sdAvailable = true;

  // Receiver reference location (for simulated preview ONLY — clearly labeled simulated_preview)
  private coordinatesValid = true;
  private receiverLatE7 = Math.round(44.2521 * 1e7);
  private receiverLonE7 = Math.round(-124.1135 * 1e7);

  // Honest defaults matching ais_app.cpp:110-111 & ais_dashboard.hpp:55-58
  private eventsCollected = false;
  private spectrumValid: [boolean, boolean] = [false, false];

  private revision = 1;
  private startedMs = Date.now() - 185_000;
  private lastTickMs = Date.now();
  private tickPhase = 0;

  private frames: [number, number] = [68, 61];
  private crcOk: [number, number] = [56, 49];
  private crcFailed: [number, number] = [12, 12];
  private iqDrops = 0;

  private targets: AisTarget[] = [];
  private messages: AisMessage[] = [];
  private events: AisEvent[] = [];

  constructor() {
    this.loadScenario('mixed');
  }

  private clearData(): void {
    this.targets = [];
    this.messages = [];
    this.events = [];
    this.frames = [0, 0];
    this.crcOk = [0, 0];
    this.crcFailed = [0, 0];
    this.iqDrops = 0;
  }

  private buildTargetFromSeed(seed: SimVesselSeed, driftTicks: number): AisTarget {
    // Gentle deterministic movement along course for moving vessels (never moves static/anchored/stale)
    const isMoving =
      seed.has_position &&
      !seed.stale_override &&
      seed.has_speed &&
      seed.speed_tenths_kn > 0 &&
      seed.has_course &&
      seed.course_tenths_deg < 3600;

    let lat = seed.lat;
    let lon = seed.lon;
    if (isMoving && driftTicks > 0) {
      const courseRad = ((seed.course_tenths_deg / 10) * Math.PI) / 180;
      const nmPerTick = (seed.speed_tenths_kn / 10) * (1 / 3600) * 1.5; // gentle 1.5s step
      const dLat = (nmPerTick * Math.cos(courseRad)) / 60;
      const dLon = (nmPerTick * Math.sin(courseRad)) / (60 * Math.max(0.2, Math.cos((lat * Math.PI) / 180)));
      // Keep bounded within ~3 NM orbit of seed so ships don't drift off the coast in long preview sessions
      const modTicks = driftTicks % 180;
      lat = seed.lat + dLat * modTicks;
      lon = seed.lon + dLon * modTicks;
    }

    const latE7 = seed.has_position ? Math.round(lat * 1e7) : 0;
    const lonE7 = seed.has_position ? Math.round(lon * 1e7) : 0;
    const posAgeS = seed.stale_override
      ? Math.max(AIS_POSITION_STALE_S + 50, seed.pos_age_offset_s)
      : seed.pos_age_offset_s;

    const history: AisTrackFix[] = (seed.history_offsets ?? [])
      .slice(-AIS_MAX_HISTORY_FIXES)
      .map((h) => ({
        lat_e7: Math.round((lat + h.dLat) * 1e7),
        lon_e7: Math.round((lon + h.dLon) * 1e7),
        age_s: h.age_s,
      }));

    const navStr = normalizeAisNavStatus(seed.nav_status_code) ?? '';
    const descStr = describeAisShipType(seed.ship_type) ?? '';

    // Type 9 SAR aircraft sends whole knots (may exceed 102.2 kn), Types 1/2/3/18 clamp at 1022
    const speedTenths = seed.has_speed ? seed.speed_tenths_kn : 1023;

    return {
      mmsi: seed.mmsi,
      source_id28: seed.source_id28,
      identity_kind: seed.identity_kind,
      station: seed.station,
      name: seed.name,
      callsign: seed.callsign,
      destination: seed.destination,
      description: descStr,
      ship_type: seed.ship_type,
      nav_status: navStr,
      nav_status_code: seed.nav_status_code,
      has_position: seed.has_position,
      has_speed: seed.has_speed,
      has_course: seed.has_course,
      has_heading: seed.has_heading,
      position_stale: Boolean(seed.stale_override) || (seed.has_position && posAgeS >= AIS_POSITION_STALE_S),
      lat_e7: latE7,
      lon_e7: lonE7,
      speed_tenths_kn: speedTenths,
      course_tenths_deg: seed.has_course ? seed.course_tenths_deg : 3600,
      heading_deg: seed.has_heading ? seed.heading_deg : 511,
      position_age_s: seed.has_position ? posAgeS : 0,
      heard_age_s: seed.heard_age_offset_s,
      history,
      last_type: seed.last_type,
    };
  }

  private buildMessageFromTarget(target: AisTarget, channel: 1 | 2, ageMs: number, rawHex: string): AisMessage {
    let summary = 'NO POSITION';
    if (target.last_type === 5) {
      summary = `${target.name || 'NO NAME'} / ${target.destination || 'NO DESTINATION'}`;
    } else if (target.has_position) {
      const pos = formatAisPosition(target.lat_e7, target.lon_e7);
      if (target.has_speed && target.speed_tenths_kn < 1023) {
        summary = `${pos} ${(target.speed_tenths_kn / 10).toFixed(1)}kn`;
      } else {
        summary = pos;
      }
    }
    return {
      mmsi: target.mmsi,
      source_id28: target.source_id28,
      identity_kind: target.identity_kind,
      type: target.last_type,
      channel,
      age_ms: ageMs,
      crc_ok: true,
      summary,
      raw_hex: rawHex,
      raw_truncated: false,
    };
  }

  public loadScenario(scenario: AisDemoScenario): void {
    this.demoScenario = scenario;
    this.tickPhase = 0;
    this.startedMs = Date.now() - 185_000;
    this.revision += 1;

    if (!this.demoMode || scenario === 'disconnected') {
      this.receiver = 'disconnected';
      this.receiverSettled = false;
      this.eventsCollected = false;
      this.spectrumValid = [false, false];
      this.clearData();
      return;
    }

    if (scenario === 'tuning') {
      this.receiver = 'ready';
      this.receiverSettled = false;
      this.eventsCollected = false;
      this.spectrumValid = [false, false];
      this.clearData();
      return;
    }

    if (scenario === 'empty') {
      this.receiver = 'ready';
      this.receiverSettled = true;
      this.eventsCollected = false;
      this.spectrumValid = [false, false];
      this.clearData();
      return;
    }

    // Populated scenarios: 'mixed' | 'events_and_spectrum' | 'no_receiver_location'
    this.receiver = 'ready';
    this.receiverSettled = true;
    this.eventsCollected = scenario === 'events_and_spectrum';
    this.spectrumValid = scenario === 'events_and_spectrum' ? [true, true] : [false, false];
    if (scenario === 'no_receiver_location') {
      this.coordinatesValid = false;
    } else {
      this.coordinatesValid = true;
      this.receiverLatE7 = Math.round(44.2521 * 1e7);
      this.receiverLonE7 = Math.round(-124.1135 * 1e7);
    }

    this.frames = [68, 61];
    this.crcOk = [56, 49];
    this.crcFailed = [12, 12];
    this.iqDrops = 0;

    this.targets = EXAMPLE_SEEDS.slice(0, AIS_MAX_TARGETS).map((s) => this.buildTargetFromSeed(s, 0));
    this.messages = EXAMPLE_SEEDS.slice(0, AIS_MAX_MESSAGES).map((seed, idx) =>
      this.buildMessageFromTarget(this.targets[idx], seed.channel, (idx + 1) * 1400, seed.raw_hex),
    );

    if (this.eventsCollected) {
      const sampleEvents: AisEvent[] = [
        {
          mmsi: 111366901,
          source_id28: 0,
          identity_kind: 'mmsi',
          type: 9,
          age_s: 9,
          safety_related: true,
          title: 'SAR AIRCRAFT POSITION REPORT (TYPE 9)',
          detail: 'COAST GUARD 6542 detected on AIS 1 (161.975 MHz) — example replay event.',
        },
        {
          mmsi: 993661002,
          source_id28: 0,
          identity_kind: 'mmsi',
          type: 21,
          age_s: 23,
          safety_related: false,
          title: 'VIRTUAL AtoN ACTIVE (TYPE 21)',
          detail: 'VIRTUAL REEF MARKER reported on AIS 2 (162.025 MHz).',
        },
        {
          mmsi: 0,
          source_id28: 14820412,
          identity_kind: 'source_id28',
          type: 28,
          age_s: 29,
          safety_related: false,
          title: 'SINGLE-SLOT AtoN (TYPE 28 / SOURCE ID)',
          detail: 'SOURCE ID 14820412 decoded under ITU-R M.1371-6 (02/2026).',
        },
        {
          mmsi: 366900099,
          source_id28: 0,
          identity_kind: 'mmsi',
          type: 1,
          age_s: 410,
          safety_related: false,
          title: 'STALE VESSEL POSITION (> 6 MIN)',
          detail: 'OREGON TRADER last position older than 360s threshold.',
        },
      ];
      this.events = sampleEvents.slice(0, AIS_MAX_EVENTS);
    } else {
      this.events = [];
    }
  }

  private advanceIfNeeded(): void {
    if (!this.demoMode || !this.receiverSettled || this.targets.length === 0) return;
    const now = Date.now();
    if (now - this.lastTickMs < 2000) return;
    this.lastTickMs = now;
    this.tickPhase += 1;

    this.targets = EXAMPLE_SEEDS.slice(0, AIS_MAX_TARGETS).map((s) =>
      this.buildTargetFromSeed(s, this.tickPhase),
    );
    const rotIdx = this.tickPhase % this.targets.length;
    const seed = EXAMPLE_SEEDS[rotIdx];
    const target = this.targets[rotIdx];
    if (!seed.stale_override) {
      const ch = seed.channel;
      this.frames[ch - 1] += 1;
      this.crcOk[ch - 1] += 1;
      const msg = this.buildMessageFromTarget(target, ch, 0, seed.raw_hex);
      this.messages = [
        msg,
        ...this.messages.map((m) => ({ ...m, age_ms: m.age_ms + 2000 })),
      ].slice(0, AIS_MAX_MESSAGES);
    }
    this.revision += 1;
  }

  private buildSpectrum(channel: 0 | 1): number[] {
    if (!this.spectrumValid[channel]) {
      return new Array<number>(AIS_SPECTRUM_BINS).fill(-1050);
    }
    const bins: number[] = [];
    for (let i = 0; i < AIS_SPECTRUM_BINS; i++) {
      const dist = Math.abs(i - 32) / 14;
      const carrier = Math.exp(-dist * dist * 2.2) * (channel === 0 ? 390 : 340);
      const ripple = Math.sin((i + this.tickPhase * 2 + channel * 7) * 0.65) * 18;
      const dbfsTenths = Math.round(-960 + carrier + ripple);
      bins.push(Math.max(-1100, Math.min(-100, dbfsTenths)));
    }
    return bins;
  }

  public applyCommand(
    action: string,
    payload: { value?: unknown; latitude?: number; longitude?: number } = {},
  ): boolean {
    switch (action) {
      case 'set_demo_mode': {
        this.demoMode = Boolean(payload.value);
        if (!this.demoMode) {
          this.receiver = 'disconnected';
          this.receiverSettled = false;
          this.eventsCollected = false;
          this.spectrumValid = [false, false];
          this.clearData();
        } else {
          this.loadScenario(this.demoScenario === 'disconnected' ? 'mixed' : this.demoScenario);
        }
        this.revision += 1;
        return true;
      }
      case 'set_scenario': {
        const val = String(payload.value ?? '');
        if (
          val !== 'mixed' &&
          val !== 'events_and_spectrum' &&
          val !== 'no_receiver_location' &&
          val !== 'empty' &&
          val !== 'tuning' &&
          val !== 'disconnected'
        ) {
          return false;
        }
        this.demoMode = val !== 'disconnected';
        this.loadScenario(val);
        return true;
      }
      case 'inject_packet': {
        if (!this.demoMode || !this.receiverSettled) return false;
        this.tickPhase += 1;
        const idx = this.tickPhase % EXAMPLE_SEEDS.length;
        const seed = EXAMPLE_SEEDS[idx];
        const target = this.buildTargetFromSeed(seed, this.tickPhase);
        if (this.targets.length === 0) {
          this.targets = [target];
        } else {
          this.targets[idx % this.targets.length] = target;
        }
        const ch = seed.channel;
        this.frames[ch - 1] += 1;
        this.crcOk[ch - 1] += 1;
        const msg = this.buildMessageFromTarget(target, ch, 0, seed.raw_hex);
        this.messages = [msg, ...this.messages].slice(0, AIS_MAX_MESSAGES);
        this.revision += 1;
        return true;
      }
      case 'location_set': {
        if (
          typeof payload.latitude !== 'number' ||
          typeof payload.longitude !== 'number' ||
          !Number.isFinite(payload.latitude) ||
          !Number.isFinite(payload.longitude) ||
          payload.latitude < -90 ||
          payload.latitude > 90 ||
          payload.longitude < -180 ||
          payload.longitude > 180
        ) {
          return false;
        }
        this.receiverLatE7 = Math.round(payload.latitude * 1e7);
        this.receiverLonE7 = Math.round(payload.longitude * 1e7);
        this.coordinatesValid = true;
        this.revision += 1;
        return true;
      }
      case 'location_clear': {
        this.coordinatesValid = false;
        this.receiverLatE7 = 0;
        this.receiverLonE7 = 0;
        this.revision += 1;
        return true;
      }
      case 'toggle_rtl_tcp': {
        this.rtlTcp = !this.rtlTcp;
        this.revision += 1;
        return true;
      }
      case 'reset_defaults': {
        this.demoMode = true;
        this.rtlTcp = false;
        this.coordinatesValid = true;
        this.receiverLatE7 = Math.round(44.2521 * 1e7);
        this.receiverLonE7 = Math.round(-124.1135 * 1e7);
        this.loadScenario('mixed');
        return true;
      }
      default:
        return false;
    }
  }

  public getStatePayload(): AisPreviewState {
    this.advanceIfNeeded();
    return {
      simulated: true,
      receive_only: true,
      test_replay: true,
      demo_mode: this.demoMode,
      demo_scenario: this.demoScenario,
      revision: this.revision,
      receiver: this.receiver,
      receiver_settled: this.receiverSettled,
      coordinates_valid: this.coordinatesValid,
      receiver_lat_e7: this.coordinatesValid ? this.receiverLatE7 : 0,
      receiver_lon_e7: this.coordinatesValid ? this.receiverLonE7 : 0,
      // Native dual-channel AIS 1 + AIS 2 are fixed ON in current firmware (ais_dashboard.cpp:422-427, ais_app.cpp:204-206)
      ais1_enabled: true,
      ais2_enabled: true,
      channels_fixed_in_firmware: true,
      long_range: false,
      nmea_output: false,
      logging: false,
      long_range_available: false,
      nmea_available: false,
      journal_available: false,
      events_collected: this.eventsCollected,
      sd_available: this.sdAvailable,
      rtl_tcp: this.rtlTcp,
      center_hz: AIS_CENTER_HZ,
      sample_rate_sps: this.receiverSettled ? AIS_STREAM_RATE_SPS : 0,
      frames: [this.frames[0], this.frames[1]],
      crc_ok: [this.crcOk[0], this.crcOk[1]],
      crc_failed: [this.crcFailed[0], this.crcFailed[1]],
      iq_drops: this.iqDrops,
      elapsed_s: this.receiverSettled ? Math.max(0, Math.floor((Date.now() - this.startedMs) / 1000)) : 0,
      spectrum_valid: [this.spectrumValid[0], this.spectrumValid[1]],
      spectrum_dbfs: [this.buildSpectrum(0), this.buildSpectrum(1)],
      targets_capacity: AIS_MAX_TARGETS,
      messages_capacity: AIS_MAX_MESSAGES,
      events_capacity: AIS_MAX_EVENTS,
      targets: this.targets,
      messages: this.messages,
      events: this.events,
    };
  }
}
