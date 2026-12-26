// Preview-only ADS-B 1090 MHz simulator mirroring:
// - apps/orcsdr-tab5/ui/adsb_dashboard.hpp & adsb_dashboard.cpp
// - apps/orcsdr-tab5/ui/adsb_decoder.hpp & adsb_decoder.cpp
// - apps/orcsdr-tab5/ui/serial_adsb.cpp
// - apps/orcsdr-tab5/ui/main.cpp (publish_adsb_snapshot, RtlBand::adsb @ 2.048 MS/s)
//
// NOTE: Strictly for AI Studio preview simulation. Never represented as live 1090 MHz reception.

export const ADSB_DEFAULT_HZ = 1_090_000_000;
export const ADSB_SAMPLE_RATE_SPS = 2_048_000; // main.cpp:3607 ESP_RTL_SDR_RATE_2048K
export const ADSB_RANGES_NM = [10, 25, 50, 100] as const;
export type AdsbRangeNm = (typeof ADSB_RANGES_NM)[number];
export const ADSB_VISIBLE_AIRCRAFT = 6; // adsb_dashboard.hpp:35
export const ADSB_HISTORY_SAMPLES = 12; // adsb_dashboard.cpp:103
export const ADSB_GAIN_MIN_TENTH_DB = 0;
export const ADSB_GAIN_MAX_TENTH_DB = 496;

export interface AdsbAircraftPayload {
  icao: number;
  icao_hex: string;
  callsign: string;
  registration: string;
  type: string;
  owner: string;
  altitude_ft: number;
  speed_kts: number;
  heading_deg: number;
  vertical_rate_fpm: number;
  range_nm: number;
  bearing_deg: number;
  latitude: number;
  longitude: number;
  signal_dbfs: number;
  has_callsign: boolean;
  has_altitude: boolean;
  has_speed: boolean;
  has_heading: boolean;
  has_vertical_rate: boolean;
  has_position: boolean;
  stale: boolean;
  last_seen_utc: number;
  simulated: true;
}

export interface AdsbSimulatedMessage {
  id: number;
  timestamp_utc: number;
  df: 17 | 11;
  type_code: number;
  kind: 'IDENT' | 'POS_EVEN' | 'POS_ODD' | 'VELOCITY' | 'ALL_CALL';
  icao_hex: string;
  callsign: string;
  raw_hex: string;
  summary: string;
  signal_dbfs: number;
  simulated: true;
}

export interface AdsbPreviewStatePayload {
  simulated: true;
  receiving: boolean;
  revision: number;
  frequency_hz: number;
  effective_sps: number;
  total_messages: number;
  message_rate: number;
  strongest_signal_dbfs: number;
  usb_overruns: number;
  consumer_drops: number;
  aircraft_count: number;
  visible_count: number;
  selected_icao: number;
  locked: boolean;
  atc_listening: boolean;
  labels_enabled: boolean;
  faa_aircraft_installed: boolean;
  faa_aviation_installed: boolean;
  offline_map_installed: boolean;
  settings: {
    location_configured: boolean;
    latitude: number;
    longitude: number;
    radar_range_nm: AdsbRangeNm;
    atc_frequency_hz: number;
    atc_label: string;
    gain_tenth_db: number;
    gain_supported: boolean;
    gain_auto_supported: boolean;
    gain_auto: boolean;
  };
  rate_history: number[];
  signal_history: number[];
  aircraft: AdsbAircraftPayload[];
  recent_messages: AdsbSimulatedMessage[];
}

interface SimFlightSeed {
  icao: number;
  callsign: string;
  registration: string;
  type: string;
  owner: string;
  baseLat: number;
  baseLon: number;
  altitude_ft: number;
  speed_kts: number;
  heading_deg: number;
  vertical_rate_fpm: number;
  baseSignalDbfs: number;
  has_callsign: boolean;
  has_position: boolean;
  orbitRadiusDeg: number;
  orbitSpeedRadPerSec: number;
  phase: number;
}

// Default simulated receiver location: Eugene, Oregon (matches apps/orcsdr-tab5/tools/build_lane_county_map.py)
const DEFAULT_RX_LAT = 44.0521;
const DEFAULT_RX_LON = -123.0868;

// 7 simulated regional aircraft (6 visible in firmware kVisibleAircraft cap + 1 extra for realistic total count)
const SIMULATED_FLIGHT_SEEDS: SimFlightSeed[] = [
  {
    icao: 0xa4f21c,
    callsign: 'ASA214',
    registration: 'N418AS',
    type: 'BOEING 737-990ER',
    owner: 'ALASKA AIRLINES INC',
    baseLat: 44.115,
    baseLon: -123.165,
    altitude_ft: 34000,
    speed_kts: 452,
    heading_deg: 352,
    vertical_rate_fpm: 0,
    baseSignalDbfs: -24.2,
    has_callsign: true,
    has_position: true,
    orbitRadiusDeg: 0.08,
    orbitSpeedRadPerSec: 0.012,
    phase: 0.4,
  },
  {
    icao: 0xa19b44,
    callsign: 'UAL1182',
    registration: 'N204UA',
    type: 'AIRBUS A320-232',
    owner: 'UNITED AIRLINES INC',
    baseLat: 43.988,
    baseLon: -122.975,
    altitude_ft: 28500,
    speed_kts: 438,
    heading_deg: 168,
    vertical_rate_fpm: -850,
    baseSignalDbfs: -27.8,
    has_callsign: true,
    has_position: true,
    orbitRadiusDeg: 0.11,
    orbitSpeedRadPerSec: -0.01,
    phase: 1.7,
  },
  {
    icao: 0xa83c09,
    callsign: 'QXE2248',
    registration: 'N638QX',
    type: 'EMBRAER E175LR',
    owner: 'HORIZON AIR INDUSTRIES',
    baseLat: 44.132,
    baseLon: -123.218,
    altitude_ft: 11200,
    speed_kts: 274,
    heading_deg: 175,
    vertical_rate_fpm: -1200,
    baseSignalDbfs: -21.5,
    has_callsign: true,
    has_position: true,
    orbitRadiusDeg: 0.055,
    orbitSpeedRadPerSec: 0.018,
    phase: 2.9,
  },
  {
    icao: 0xa61d7e,
    callsign: 'SWA409',
    registration: 'N8642E',
    type: 'BOEING 737-8H4',
    owner: 'SOUTHWEST AIRLINES CO',
    baseLat: 44.245,
    baseLon: -122.845,
    altitude_ft: 37000,
    speed_kts: 468,
    heading_deg: 14,
    vertical_rate_fpm: 64,
    baseSignalDbfs: -31.4,
    has_callsign: true,
    has_position: true,
    orbitRadiusDeg: 0.18,
    orbitSpeedRadPerSec: 0.008,
    phase: 4.1,
  },
  {
    icao: 0xa9e402,
    callsign: 'FDX912',
    registration: 'N740FD',
    type: 'AIRBUS A300F4-605R',
    owner: 'FEDERAL EXPRESS CORP',
    baseLat: 43.825,
    baseLon: -123.355,
    altitude_ft: 32000,
    speed_kts: 446,
    heading_deg: 336,
    vertical_rate_fpm: 512,
    baseSignalDbfs: -34.0,
    has_callsign: true,
    has_position: true,
    orbitRadiusDeg: 0.22,
    orbitSpeedRadPerSec: -0.009,
    phase: 5.0,
  },
  {
    icao: 0xa4d891,
    callsign: 'N412OR',
    registration: 'N412OR',
    type: 'CESSNA 172S SKYHAWK',
    owner: 'CASCADE FLIGHT CLUB LLC',
    baseLat: 44.085,
    baseLon: -123.025,
    altitude_ft: 4500,
    speed_kts: 108,
    heading_deg: 82,
    vertical_rate_fpm: 320,
    baseSignalDbfs: -19.6,
    has_callsign: false,
    has_position: true,
    orbitRadiusDeg: 0.04,
    orbitSpeedRadPerSec: 0.025,
    phase: 0.9,
  },
  {
    icao: 0xa2b710,
    callsign: 'SKW3412',
    registration: 'N293SY',
    type: 'EMBRAER E175LL',
    owner: 'SKYWEST AIRLINES INC',
    baseLat: 44.61,
    baseLon: -122.65,
    altitude_ft: 24000,
    speed_kts: 392,
    heading_deg: 192,
    vertical_rate_fpm: -640,
    baseSignalDbfs: -39.5,
    has_callsign: true,
    has_position: true,
    orbitRadiusDeg: 0.28,
    orbitSpeedRadPerSec: 0.007,
    phase: 3.3,
  },
];

function clamp(v: number, min: number, max: number): number {
  return v < min ? min : v > max ? max : v;
}

// Great-circle range (NM) and initial bearing (deg) matching adsb_dashboard.cpp:192-210
function computeRangeAndBearing(
  lat1Deg: number,
  lon1Deg: number,
  lat2Deg: number,
  lon2Deg: number,
): { range_nm: number; bearing_deg: number } {
  const DEG_TO_RAD = Math.PI / 180;
  const EARTH_NM = 3440.065;
  const lat1 = lat1Deg * DEG_TO_RAD;
  const lon1 = lon1Deg * DEG_TO_RAD;
  const lat2 = lat2Deg * DEG_TO_RAD;
  const lon2 = lon2Deg * DEG_TO_RAD;
  const dlat = lat2 - lat1;
  const dlon = lon2 - lon1;
  const a =
    Math.sin(dlat / 2) * Math.sin(dlat / 2) +
    Math.cos(lat1) * Math.cos(lat2) * Math.sin(dlon / 2) * Math.sin(dlon / 2);
  const boundedA = clamp(a, 0, 1);
  const rangeNm = EARTH_NM * 2 * Math.atan2(Math.sqrt(boundedA), Math.sqrt(1 - boundedA));
  const bearingDeg = Math.round(
    ((Math.atan2(
      Math.sin(dlon) * Math.cos(lat2),
      Math.cos(lat1) * Math.sin(lat2) - Math.sin(lat1) * Math.cos(lat2) * Math.cos(dlon),
    ) /
      DEG_TO_RAD) +
      360) %
      360,
  );
  return {
    range_nm: Number(rangeNm.toFixed(1)),
    bearing_deg: bearingDeg === 360 ? 0 : bearingDeg,
  };
}

function buildSimulatedModeSHex(df: 17 | 11, icao: number, tc: number, seq: number): string {
  const b0 = ((df << 3) | 5) & 0xff;
  const b1 = (icao >> 16) & 0xff;
  const b2 = (icao >> 8) & 0xff;
  const b3 = icao & 0xff;
  if (df === 11) {
    const crc = (b0 ^ b1 ^ b2 ^ b3 ^ (seq & 0xff)) & 0xff;
    return [b0, b1, b2, b3, (crc >> 1) & 0xff, crc, (crc * 7) & 0xff]
      .map((x) => x.toString(16).toUpperCase().padStart(2, '0'))
      .join('');
  }
  const b4 = ((tc & 0x1f) << 3) | (seq & 0x07);
  const bytes = [
    b0,
    b1,
    b2,
    b3,
    b4,
    (seq * 29 + b1) & 0xff,
    (seq * 53 + b2) & 0xff,
    (seq * 71 + b3) & 0xff,
    (seq * 17 + tc * 11) & 0xff,
    (seq * 41 + 0x24) & 0xff,
    (seq * 83 + 0x19) & 0xff,
    (b0 ^ b4 ^ seq) & 0xff,
    (b1 ^ b2 ^ (seq * 3)) & 0xff,
    (b3 ^ tc ^ 0xa5) & 0xff,
  ];
  return bytes.map((x) => x.toString(16).toUpperCase().padStart(2, '0')).join('');
}

export class AdsbPreviewSimulator {
  private readonly startedAtMs = Date.now();
  private revision = 1;
  private totalMessages = 4_820;
  private messageRate = 18.4;
  private usbOverruns = 0;
  private consumerDrops = 0;

  private locationConfigured = true;
  private latitude = DEFAULT_RX_LAT;
  private longitude = DEFAULT_RX_LON;
  private radarRangeNm: AdsbRangeNm = 25;
  private atcFrequencyHz = 118_900_000; // KEUG Tower (Simulated preset)
  private atcLabel = 'KEUG TWR';
  private atcListening = false;

  private gainAuto = true;
  private gainTenthDb = 386; // 38.6 dB typical 1090 MHz R820T2 gain
  private labelsEnabled = true;

  private faaAircraftInstalled = true;
  private faaAviationInstalled = true;
  private offlineMapInstalled = false; // Honest default: no OrcMaps PMTiles pack bundled

  private selectedIcao = SIMULATED_FLIGHT_SEEDS[0].icao;
  private locked = false;
  private droppedIcao: number | null = null;
  private cachedStaleAircraft: AdsbAircraftPayload | null = null;

  private rateHistory: number[] = [
    14.2, 15.8, 16.4, 15.1, 17.6, 18.9, 19.2, 17.8, 18.4, 20.1, 19.4, 18.7,
  ];
  private signalHistory: number[] = [
    -28.4, -26.2, -24.8, -25.5, -23.1, -21.9, -22.4, -24.0, -21.5, -20.8, -22.1, -21.2,
  ];
  private recentMessages: AdsbSimulatedMessage[] = [];
  private msgSeq = 1;
  private lastTickMs = Date.now();

  private readonly onAtcStateChange: (listening: boolean, atcFreqHz: number) => void;

  constructor(onAtcStateChange: (listening: boolean, atcFreqHz: number) => void) {
    this.onAtcStateChange = onAtcStateChange;
    this.seedInitialMessages();
  }

  private seedInitialMessages(): void {
    const now = Date.now();
    const kinds: Array<{
      df: 17 | 11;
      tc: number;
      kind: AdsbSimulatedMessage['kind'];
    }> = [
      { df: 17, tc: 11, kind: 'POS_EVEN' },
      { df: 17, tc: 19, kind: 'VELOCITY' },
      { df: 17, tc: 4, kind: 'IDENT' },
      { df: 17, tc: 11, kind: 'POS_ODD' },
      { df: 11, tc: 0, kind: 'ALL_CALL' },
    ];
    for (let i = 0; i < 8; i++) {
      const seed = SIMULATED_FLIGHT_SEEDS[i % SIMULATED_FLIGHT_SEEDS.length];
      const k = kinds[i % kinds.length];
      const icaoHex = seed.icao.toString(16).toUpperCase().padStart(6, '0');
      this.recentMessages.unshift({
        id: this.msgSeq++,
        timestamp_utc: Math.floor((now - (8 - i) * 700) / 1000),
        df: k.df,
        type_code: k.tc,
        kind: k.kind,
        icao_hex: icaoHex,
        callsign: seed.has_callsign ? seed.callsign : seed.registration,
        raw_hex: buildSimulatedModeSHex(k.df, seed.icao, k.tc, this.msgSeq),
        summary:
          k.kind === 'IDENT'
            ? `ID ${seed.callsign} (${seed.type})`
            : k.kind === 'VELOCITY'
              ? `${seed.speed_kts} kt · HDG ${String(seed.heading_deg).padStart(3, '0')}° · ${
                  seed.vertical_rate_fpm >= 0 ? '+' : ''
                }${seed.vertical_rate_fpm} fpm`
              : k.kind === 'ALL_CALL'
                ? `Mode-S DF11 All-Call reply`
                : `CPR ${k.kind === 'POS_EVEN' ? 'Even' : 'Odd'} · FL${Math.round(
                    seed.altitude_ft / 100,
                  )}`,
        signal_dbfs: seed.baseSignalDbfs,
        simulated: true,
      });
    }
  }

  public isAtcListening(): boolean {
    return this.atcListening;
  }

  public getAtcFrequencyHz(): number {
    return this.atcFrequencyHz;
  }

  public syncExternalExitAtc(): void {
    this.atcListening = false;
  }

  private computeLiveAircraft(nowMs: number): AdsbAircraftPayload[] {
    const elapsedSec = (nowMs - this.startedAtMs) / 1000;
    const gainDelta = this.gainAuto ? 0 : (this.gainTenthDb - 386) / 30;
    const out: AdsbAircraftPayload[] = [];

    for (const seed of SIMULATED_FLIGHT_SEEDS) {
      if (this.droppedIcao !== null && seed.icao === this.droppedIcao) {
        continue;
      }

      const angle = seed.phase + elapsedSec * seed.orbitSpeedRadPerSec;
      const lat = Number(
        clamp(seed.baseLat + Math.sin(angle) * seed.orbitRadiusDeg, -89.5, 89.5).toFixed(4),
      );
      const lon = Number(
        clamp(
          seed.baseLon + (Math.cos(angle) * seed.orbitRadiusDeg) / Math.cos((seed.baseLat * Math.PI) / 180),
          -179.5,
          179.5,
        ).toFixed(4),
      );
      // Tangent heading along simulated trajectory
      const dLat = Math.cos(angle) * seed.orbitSpeedRadPerSec;
      const dLon = -Math.sin(angle) * seed.orbitSpeedRadPerSec;
      const heading = Math.round(((Math.atan2(dLon, dLat) * 180) / Math.PI + 360) % 360);

      const altDrift = Math.round(Math.sin(elapsedSec * 0.08 + seed.phase) * 350);
      const altitudeFt = Math.max(1200, Math.round((seed.altitude_ft + altDrift) / 25) * 25);
      const speedKts = Math.max(
        75,
        Math.round(seed.speed_kts + Math.cos(elapsedSec * 0.12 + seed.phase) * 6),
      );
      const sigDbfs = Number(
        clamp(
          seed.baseSignalDbfs + gainDelta + 1.1 * Math.sin(elapsedSec * 0.7 + seed.phase),
          -85,
          -6,
        ).toFixed(1),
      );

      const geom = this.locationConfigured
        ? computeRangeAndBearing(this.latitude, this.longitude, lat, lon)
        : { range_nm: 0, bearing_deg: 0 };

      const icaoHex = seed.icao.toString(16).toUpperCase().padStart(6, '0');
      const reg = this.faaAircraftInstalled ? seed.registration : '';
      const type = this.faaAircraftInstalled ? seed.type : '--';
      const owner = this.faaAircraftInstalled ? seed.owner : `ICAO ${icaoHex}`;
      const displayCallsign = seed.has_callsign
        ? seed.callsign
        : reg
          ? reg
          : icaoHex;

      out.push({
        icao: seed.icao,
        icao_hex: icaoHex,
        callsign: displayCallsign,
        registration: reg,
        type,
        owner,
        altitude_ft: altitudeFt,
        speed_kts: speedKts,
        heading_deg: heading === 360 ? 0 : heading,
        vertical_rate_fpm: seed.vertical_rate_fpm,
        range_nm: geom.range_nm,
        bearing_deg: geom.bearing_deg,
        latitude: lat,
        longitude: lon,
        signal_dbfs: sigDbfs,
        has_callsign: seed.has_callsign,
        has_altitude: true,
        has_speed: true,
        has_heading: true,
        has_vertical_rate: true,
        has_position: seed.has_position,
        stale: false,
        last_seen_utc: Math.floor(nowMs / 1000),
        simulated: true,
      });
    }

    return out;
  }

  private advanceTick(nowMs: number, liveAircraft: AdsbAircraftPayload[]): void {
    const dtMs = nowMs - this.lastTickMs;
    if (dtMs < 1000) return;
    this.lastTickMs = nowMs;

    if (this.atcListening) {
      // ADS-B decoding is paused while listening to ATC voice (adsb_dashboard.cpp:770)
      this.messageRate = 0;
      return;
    }

    const activeCount = liveAircraft.length;
    const rate = Number(
      clamp(activeCount * 2.7 + Math.sin(nowMs / 2300) * 2.4 + (Math.random() - 0.5) * 1.6, 0, 48).toFixed(1),
    );
    const inc = Math.max(1, Math.round((rate * dtMs) / 1000));
    this.totalMessages += inc;
    this.messageRate = rate;
    this.revision += 1;

    const strongest =
      liveAircraft.length > 0
        ? Math.max(...liveAircraft.map((a) => a.signal_dbfs))
        : -92.0;

    this.rateHistory.push(rate);
    if (this.rateHistory.length > ADSB_HISTORY_SAMPLES) {
      this.rateHistory.shift();
    }
    this.signalHistory.push(strongest);
    if (this.signalHistory.length > ADSB_HISTORY_SAMPLES) {
      this.signalHistory.shift();
    }

    if (liveAircraft.length > 0) {
      const target = liveAircraft[this.msgSeq % liveAircraft.length];
      const kinds: Array<{
        df: 17 | 11;
        tc: number;
        kind: AdsbSimulatedMessage['kind'];
      }> = [
        { df: 17, tc: 11, kind: 'POS_EVEN' },
        { df: 17, tc: 11, kind: 'POS_ODD' },
        { df: 17, tc: 19, kind: 'VELOCITY' },
        { df: 17, tc: 4, kind: 'IDENT' },
        { df: 11, tc: 0, kind: 'ALL_CALL' },
      ];
      const k = kinds[this.msgSeq % kinds.length];
      this.recentMessages.unshift({
        id: this.msgSeq++,
        timestamp_utc: Math.floor(nowMs / 1000),
        df: k.df,
        type_code: k.tc,
        kind: k.kind,
        icao_hex: target.icao_hex,
        callsign: target.callsign,
        raw_hex: buildSimulatedModeSHex(k.df, target.icao, k.tc, this.msgSeq),
        summary:
          k.kind === 'IDENT'
            ? `ID ${target.callsign} (${target.type})`
            : k.kind === 'VELOCITY'
              ? `${target.speed_kts} kt · HDG ${String(target.heading_deg).padStart(3, '0')}° · ${
                  target.vertical_rate_fpm >= 0 ? '+' : ''
                }${target.vertical_rate_fpm} fpm`
              : k.kind === 'ALL_CALL'
                ? 'Mode-S DF11 All-Call reply'
                : `CPR ${k.kind === 'POS_EVEN' ? 'Even' : 'Odd'} · FL${Math.round(
                    target.altitude_ft / 100,
                  )}`,
        signal_dbfs: target.signal_dbfs,
        simulated: true,
      });
      if (this.recentMessages.length > 24) {
        this.recentMessages.length = 24;
      }
    }
  }

  public computeStrongestSignalDbfs(nowMs = Date.now()): number {
    const live = this.computeLiveAircraft(nowMs);
    if (live.length === 0) return -92.0;
    return Math.max(...live.map((a) => a.signal_dbfs));
  }

  public applyCommand(
    action: string,
    payload: {
      value?: number | string | boolean;
      latitude?: number;
      longitude?: number;
    },
  ): boolean {
    const val = payload.value;

    switch (action) {
      case 'range_nm': {
        if (typeof val !== 'number' || !ADSB_RANGES_NM.includes(val as AdsbRangeNm)) {
          return false;
        }
        this.radarRangeNm = val as AdsbRangeNm;
        this.revision += 1;
        return true;
      }
      case 'range_cycle': {
        const idx = ADSB_RANGES_NM.indexOf(this.radarRangeNm);
        this.radarRangeNm = ADSB_RANGES_NM[(idx + 1) % ADSB_RANGES_NM.length];
        this.revision += 1;
        return true;
      }
      case 'zoom_in': {
        const idx = ADSB_RANGES_NM.indexOf(this.radarRangeNm);
        if (idx > 0) {
          this.radarRangeNm = ADSB_RANGES_NM[idx - 1];
          this.revision += 1;
        }
        return true;
      }
      case 'zoom_out': {
        const idx = ADSB_RANGES_NM.indexOf(this.radarRangeNm);
        if (idx >= 0 && idx + 1 < ADSB_RANGES_NM.length) {
          this.radarRangeNm = ADSB_RANGES_NM[idx + 1];
          this.revision += 1;
        }
        return true;
      }
      case 'labels_toggle': {
        this.labelsEnabled = typeof val === 'boolean' ? val : !this.labelsEnabled;
        this.revision += 1;
        return true;
      }
      case 'select_icao': {
        if (typeof val !== 'number' || !Number.isFinite(val)) return false;
        this.selectedIcao = Math.round(val);
        this.revision += 1;
        return true;
      }
      case 'lock_toggle': {
        this.locked = typeof val === 'boolean' ? val : !this.locked;
        if (!this.locked) {
          this.cachedStaleAircraft = null;
        }
        this.revision += 1;
        return true;
      }
      case 'show_on_map': {
        this.locked = true;
        this.revision += 1;
        return true;
      }
      case 'location_set': {
        const lat = typeof payload.latitude === 'number' ? payload.latitude : this.latitude;
        const lon = typeof payload.longitude === 'number' ? payload.longitude : this.longitude;
        if (
          !Number.isFinite(lat) ||
          !Number.isFinite(lon) ||
          lat < -90 ||
          lat > 90 ||
          lon < -180 ||
          lon > 180
        ) {
          return false;
        }
        this.latitude = Number(lat.toFixed(7));
        this.longitude = Number(lon.toFixed(7));
        this.locationConfigured = true;
        this.revision += 1;
        return true;
      }
      case 'location_clear': {
        this.locationConfigured = false;
        this.revision += 1;
        return true;
      }
      case 'gain_auto': {
        this.gainAuto = true;
        this.revision += 1;
        return true;
      }
      case 'gain_tenth_db': {
        if (typeof val !== 'number' || !Number.isFinite(val)) return false;
        this.gainTenthDb = clamp(
          Math.round(val),
          ADSB_GAIN_MIN_TENTH_DB,
          ADSB_GAIN_MAX_TENTH_DB,
        );
        this.gainAuto = false;
        this.revision += 1;
        return true;
      }
      case 'atc_listen': {
        if (!this.faaAviationInstalled || this.atcFrequencyHz === 0) return false;
        this.atcListening = true;
        this.revision += 1;
        this.onAtcStateChange(true, this.atcFrequencyHz);
        return true;
      }
      case 'atc_resume': {
        this.atcListening = false;
        this.revision += 1;
        this.onAtcStateChange(false, ADSB_DEFAULT_HZ);
        return true;
      }
      case 'faa_aircraft_toggle': {
        this.faaAircraftInstalled =
          typeof val === 'boolean' ? val : !this.faaAircraftInstalled;
        this.revision += 1;
        return true;
      }
      case 'faa_aviation_toggle': {
        this.faaAviationInstalled =
          typeof val === 'boolean' ? val : !this.faaAviationInstalled;
        if (!this.faaAviationInstalled && this.atcListening) {
          this.atcListening = false;
          this.onAtcStateChange(false, ADSB_DEFAULT_HZ);
        }
        this.revision += 1;
        return true;
      }
      case 'offline_map_toggle': {
        this.offlineMapInstalled =
          typeof val === 'boolean' ? val : !this.offlineMapInstalled;
        this.revision += 1;
        return true;
      }
      case 'simulate_dropout_toggle': {
        if (this.droppedIcao !== null) {
          this.droppedIcao = null;
          this.cachedStaleAircraft = null;
        } else {
          // Cache selected aircraft before dropping it so LOCKED -> STALE retention mirrors adsb_dashboard.cpp:248-254
          const current = this.computeLiveAircraft(Date.now()).find(
            (a) => a.icao === this.selectedIcao,
          );
          if (current) {
            this.cachedStaleAircraft = { ...current, stale: true };
            this.droppedIcao = current.icao;
          }
        }
        this.revision += 1;
        return true;
      }
      default:
        return false;
    }
  }

  public getStatePayload(): AdsbPreviewStatePayload {
    const now = Date.now();
    const live = this.computeLiveAircraft(now);
    this.advanceTick(now, live);

    // Mirror adsb_dashboard.cpp:216-254: cap visible list to kVisibleAircraft (6),
    // retaining a LOCKED selected aircraft as STALE when dropped from live stream.
    const visible = live.slice(0, ADSB_VISIBLE_AIRCRAFT);
    const hasSelected = visible.some((a) => a.icao === this.selectedIcao);
    if (!hasSelected && this.locked && this.cachedStaleAircraft) {
      if (visible.length >= ADSB_VISIBLE_AIRCRAFT) {
        visible[ADSB_VISIBLE_AIRCRAFT - 1] = { ...this.cachedStaleAircraft, stale: true };
      } else {
        visible.push({ ...this.cachedStaleAircraft, stale: true });
      }
    } else if (!hasSelected && visible.length > 0) {
      this.selectedIcao = visible[0].icao;
    }

    const strongest =
      live.length > 0 ? Math.max(...live.map((a) => a.signal_dbfs)) : -92.0;

    return {
      simulated: true,
      receiving: !this.atcListening,
      revision: this.revision,
      frequency_hz: this.atcListening ? this.atcFrequencyHz : ADSB_DEFAULT_HZ,
      effective_sps: this.atcListening ? 1_024_000 : ADSB_SAMPLE_RATE_SPS,
      total_messages: this.totalMessages,
      message_rate: this.messageRate,
      strongest_signal_dbfs: strongest,
      usb_overruns: this.usbOverruns,
      consumer_drops: this.consumerDrops,
      aircraft_count: live.length,
      visible_count: visible.length,
      selected_icao: this.selectedIcao,
      locked: this.locked,
      atc_listening: this.atcListening,
      labels_enabled: this.labelsEnabled,
      faa_aircraft_installed: this.faaAircraftInstalled,
      faa_aviation_installed: this.faaAviationInstalled,
      offline_map_installed: this.offlineMapInstalled,
      settings: {
        location_configured: this.locationConfigured,
        latitude: this.latitude,
        longitude: this.longitude,
        radar_range_nm: this.radarRangeNm,
        atc_frequency_hz: this.faaAviationInstalled ? this.atcFrequencyHz : 0,
        atc_label: this.faaAviationInstalled ? this.atcLabel : '',
        gain_tenth_db: this.gainTenthDb,
        gain_supported: true,
        gain_auto_supported: true,
        gain_auto: this.gainAuto,
      },
      rate_history: [...this.rateHistory],
      signal_history: [...this.signalHistory],
      aircraft: visible,
      recent_messages: this.recentMessages.slice(0, 14),
    };
  }
}
