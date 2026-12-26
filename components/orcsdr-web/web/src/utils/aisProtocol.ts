// Shared pure TypeScript port of OrcSDR native AIS protocol rules, ITU-R M.1371-6
// sentinel validation, formatting, map-centering policy, and browser-side filtering.
//
// Authority sources (inspected snapshot):
// - apps/orcsdr-tab5/ui/ais_dashboard.{hpp,cpp}
// - apps/orcsdr-tab5/ui/ais_protocol.{hpp,cpp}
// - apps/orcsdr-tab5/ui/ais_station_store.{hpp,cpp}
// - apps/orcsdr-tab5/ui/ais_snapshot_adapter.cpp
// - apps/orcsdr-tab5/ui/ais_map_policy.hpp
// - apps/orcsdr-tab5/ui/ais_receiver.hpp
// - apps/orcsdr-tab5/ui/ais_radio.{hpp,cpp}

import type {
  AisIdentityKind,
  AisStationKind,
  AisTarget,
} from '../types/orcsdr';

// Verified RF constants from ais_receiver.hpp:11-15 & ais_radio.hpp:23-24
export const AIS_CENTER_HZ = 162_000_000;
export const AIS_CH1_HZ = 161_975_000; // AIS 1 / Channel 87B (-25 kHz)
export const AIS_CH2_HZ = 162_025_000; // AIS 2 / Channel 88B (+25 kHz)
export const AIS_STREAM_RATE_SPS = 240_000;

// Verified bounded capacities from ais_dashboard.hpp:24,44 & ais_station_store.hpp:35 & ais_radio.cpp:24-25
export const AIS_MAX_TARGETS = 32;
export const AIS_MAX_STORE_STATIONS = 64;
export const AIS_MAX_MESSAGES = 16;
export const AIS_MAX_EVENTS = 14;
export const AIS_MAX_HISTORY_FIXES = 8;
export const AIS_SPECTRUM_BINS = 64;
export const AIS_POSITION_STALE_S = 360; // 6 minutes (ais_radio.cpp:24)
export const AIS_PRUNE_IDLE_S = 1200; // 20 minutes (ais_radio.cpp:25)

// Web Mercator latitude limit mirrored verbatim from ais_map_policy.hpp:21-24
export const AIS_MAP_MAX_LAT_E7 = 850_511_287;
export const AIS_MAP_MAX_LON_E7 = 1_800_000_000;

// ITU-R M.1371-6 sentinel values (ais_protocol.cpp:55-88, 110-215)
export const AIS_SOG_NOT_AVAILABLE = 1023;
export const AIS_SOG_MAX_CLAMPED = 1022; // 102.2 knots or higher
export const AIS_COG_NOT_AVAILABLE = 3600;
export const AIS_HEADING_NOT_AVAILABLE = 511;
export const AIS_NAV_STATUS_NOT_DEFINED = 15;

export type AisMessageCoverage =
  | 'position'
  | 'base_station'
  | 'static_voyage'
  | 'sar_aircraft'
  | 'static_b'
  | 'aid21'
  | 'long_range27'
  | 'aid28'
  | 'header_only';

export interface AisMessageTypeSpec {
  type: number;
  name: string;
  classification:
    | 'MARITIME RADIO'
    | 'AIDS TO NAVIGATION'
    | 'SEARCH AND RESCUE'
    | 'LONG RANGE'
    | 'APPLICATION / BINARY'
    | 'SAFETY MESSAGE';
  minBits: number;
  maxBits: number;
  nativeCoverage: AisMessageCoverage;
  note?: string;
}

// Verbatim 28 ITU-R M.1371-6 (02/2026) types from ais_dashboard.cpp:34-44 & ais_protocol.cpp:8-15,110-215
export const AIS_MESSAGE_TYPES: AisMessageTypeSpec[] = [
  { type: 1, name: 'Class A position (scheduled)', classification: 'MARITIME RADIO', minBits: 168, maxBits: 168, nativeCoverage: 'position' },
  { type: 2, name: 'Class A position (assigned)', classification: 'MARITIME RADIO', minBits: 168, maxBits: 168, nativeCoverage: 'position' },
  { type: 3, name: 'Class A position (response)', classification: 'MARITIME RADIO', minBits: 168, maxBits: 168, nativeCoverage: 'position' },
  { type: 4, name: 'Base station report', classification: 'MARITIME RADIO', minBits: 168, maxBits: 168, nativeCoverage: 'base_station', note: 'Fixed position decoded; UTC timestamp fields not decoded in ais_protocol.cpp:117.' },
  { type: 5, name: 'Static and voyage', classification: 'MARITIME RADIO', minBits: 424, maxBits: 424, nativeCoverage: 'static_voyage' },
  { type: 6, name: 'Addressed binary', classification: 'APPLICATION / BINARY', minBits: 88, maxBits: 1008, nativeCoverage: 'header_only' },
  { type: 7, name: 'Binary acknowledge', classification: 'MARITIME RADIO', minBits: 72, maxBits: 168, nativeCoverage: 'header_only' },
  { type: 8, name: 'Broadcast binary', classification: 'APPLICATION / BINARY', minBits: 56, maxBits: 1008, nativeCoverage: 'header_only' },
  { type: 9, name: 'SAR aircraft position', classification: 'SEARCH AND RESCUE', minBits: 168, maxBits: 168, nativeCoverage: 'sar_aircraft', note: 'Speed transmitted in whole knots (1023 = not available).' },
  { type: 10, name: 'UTC/date inquiry', classification: 'MARITIME RADIO', minBits: 72, maxBits: 72, nativeCoverage: 'header_only' },
  { type: 11, name: 'UTC/date response', classification: 'MARITIME RADIO', minBits: 168, maxBits: 168, nativeCoverage: 'header_only' },
  { type: 12, name: 'Addressed safety text', classification: 'SAFETY MESSAGE', minBits: 72, maxBits: 1008, nativeCoverage: 'header_only' },
  { type: 13, name: 'Safety acknowledgement', classification: 'MARITIME RADIO', minBits: 72, maxBits: 168, nativeCoverage: 'header_only' },
  { type: 14, name: 'Broadcast safety text', classification: 'SAFETY MESSAGE', minBits: 40, maxBits: 1008, nativeCoverage: 'header_only' },
  { type: 15, name: 'Interrogation', classification: 'MARITIME RADIO', minBits: 88, maxBits: 160, nativeCoverage: 'header_only' },
  { type: 16, name: 'Assignment mode command', classification: 'MARITIME RADIO', minBits: 96, maxBits: 144, nativeCoverage: 'header_only' },
  { type: 17, name: 'GNSS correction', classification: 'MARITIME RADIO', minBits: 80, maxBits: 816, nativeCoverage: 'header_only' },
  { type: 18, name: 'Class B position', classification: 'MARITIME RADIO', minBits: 168, maxBits: 168, nativeCoverage: 'position' },
  { type: 19, name: 'Extended Class B position', classification: 'MARITIME RADIO', minBits: 312, maxBits: 312, nativeCoverage: 'position' },
  { type: 20, name: 'Data link management', classification: 'MARITIME RADIO', minBits: 72, maxBits: 160, nativeCoverage: 'header_only' },
  { type: 21, name: 'Aid to Navigation', classification: 'AIDS TO NAVIGATION', minBits: 272, maxBits: 360, nativeCoverage: 'aid21', note: 'AtoN != VESSEL: keeps its own map entity; physical vs virtual flag decoded.' },
  { type: 22, name: 'Channel management', classification: 'MARITIME RADIO', minBits: 168, maxBits: 168, nativeCoverage: 'header_only' },
  { type: 23, name: 'Group assignment', classification: 'MARITIME RADIO', minBits: 160, maxBits: 160, nativeCoverage: 'header_only' },
  { type: 24, name: 'Class B static parts A/B', classification: 'MARITIME RADIO', minBits: 160, maxBits: 168, nativeCoverage: 'static_b', note: 'Part A = name; Part B = ship type, callsign, dimensions (auxiliary craft 98xxxxxxx omits dimensions).' },
  { type: 25, name: 'Single-slot binary', classification: 'APPLICATION / BINARY', minBits: 40, maxBits: 168, nativeCoverage: 'header_only' },
  { type: 26, name: 'Multi-slot binary', classification: 'APPLICATION / BINARY', minBits: 60, maxBits: 1004, nativeCoverage: 'header_only' },
  { type: 27, name: 'Long-range AIS', classification: 'LONG RANGE', minBits: 96, maxBits: 96, nativeCoverage: 'long_range27', note: 'RF requires separate Ch 75/76 (156.775 / 156.825 MHz) retune or 2nd radio.' },
  { type: 28, name: 'Single-slot AtoN (2026)', classification: 'AIDS TO NAVIGATION', minBits: 168, maxBits: 168, nativeCoverage: 'aid28', note: 'Uses 28-bit Source ID (never labeled MMSI); carries no name; geometry remains uninterpreted.' },
];

export function getAisMessageTypeSpec(type: number): AisMessageTypeSpec | null {
  if (type < 1 || type > 28) return null;
  return AIS_MESSAGE_TYPES[type - 1] ?? null;
}

// Verbatim ITU-R M.1371 navigational status strings from ais_snapshot_adapter.cpp:30-35
const NAV_STATUS_TABLE: ReadonlyArray<string> = [
  'UNDER WAY ENGINE',
  'AT ANCHOR',
  'NOT UNDER COMMAND',
  'RESTRICTED MANOEUV.',
  'CONSTR. BY DRAUGHT',
  'MOORED',
  'AGROUND',
  'FISHING',
  'UNDER WAY SAILING',
  '', // 9 reserved
  '', // 10 reserved
  '', // 11 reserved
  '', // 12 reserved
  '', // 13 reserved
  'SART / MOB / EPIRB',
  '', // 15 not defined
];

export function normalizeAisNavStatus(code: number | null | undefined): string | null {
  if (typeof code !== 'number' || !Number.isInteger(code) || code < 0 || code >= 16) {
    return null;
  }
  const text = NAV_STATUS_TABLE[code];
  return text ? text : null;
}

// Normalize 6-bit AIS ASCII strings: '@' -> space, trim trailing spaces, empty -> null
// Mirrors ais_protocol.cpp:35-47
export function normalizeAisText(raw: string | null | undefined): string | null {
  if (typeof raw !== 'string') return null;
  const cleaned = raw.replace(/@/g, ' ').replace(/\s+$/g, '').replace(/^\s+/g, '');
  return cleaned.length > 0 ? cleaned : null;
}

// Validate AIS coordinates (rejects 91°/181° unavailable sentinels, NaN, out-of-range)
export function normalizeAisCoordinate(
  latE7: number | null | undefined,
  lonE7: number | null | undefined,
): { valid: boolean; mapValid: boolean; lat: number; lon: number } {
  if (
    typeof latE7 !== 'number' ||
    typeof lonE7 !== 'number' ||
    !Number.isFinite(latE7) ||
    !Number.isFinite(lonE7)
  ) {
    return { valid: false, mapValid: false, lat: 0, lon: 0 };
  }
  if (latE7 < -900_000_000 || latE7 > 900_000_000 || lonE7 < -1_800_000_000 || lonE7 > 1_800_000_000) {
    return { valid: false, mapValid: false, lat: 0, lon: 0 };
  }
  const mapValid =
    latE7 >= -AIS_MAP_MAX_LAT_E7 &&
    latE7 <= AIS_MAP_MAX_LAT_E7 &&
    lonE7 >= -AIS_MAP_MAX_LON_E7 &&
    lonE7 <= AIS_MAP_MAX_LON_E7;
  return {
    valid: true,
    mapValid,
    lat: latE7 / 1e7,
    lon: lonE7 / 1e7,
  };
}

// Speed Over Ground (SOG): 1023 = not available; 1022 = >= 102.2 kn (ais_protocol.cpp:67-69)
export function normalizeAisSog(
  rawTenthsKn: number | null | undefined,
  hasSpeed = true,
): { valid: boolean; knots: number | null; clampedHigh: boolean; label: string } {
  if (
    !hasSpeed ||
    typeof rawTenthsKn !== 'number' ||
    !Number.isFinite(rawTenthsKn) ||
    rawTenthsKn < 0 ||
    rawTenthsKn >= AIS_SOG_NOT_AVAILABLE
  ) {
    return { valid: false, knots: null, clampedHigh: false, label: 'UNAVAILABLE' };
  }
  const tenths = Math.round(rawTenthsKn);
  if (tenths >= AIS_SOG_MAX_CLAMPED) {
    return { valid: true, knots: 102.2, clampedHigh: true, label: '>= 102.2 kn' };
  }
  const knots = tenths / 10;
  return { valid: true, knots, clampedHigh: false, label: `${knots.toFixed(1)} kn` };
}

// Course Over Ground (COG): >= 3600 = not available (ais_protocol.cpp:70-72)
// Strictly distinct from True Heading!
export function normalizeAisCog(
  rawTenthsDeg: number | null | undefined,
  hasCourse = true,
): { valid: boolean; degrees: number | null; label: string } {
  if (
    !hasCourse ||
    typeof rawTenthsDeg !== 'number' ||
    !Number.isFinite(rawTenthsDeg) ||
    rawTenthsDeg < 0 ||
    rawTenthsDeg >= AIS_COG_NOT_AVAILABLE
  ) {
    return { valid: false, degrees: null, label: 'UNAVAILABLE' };
  }
  const degrees = Math.round(rawTenthsDeg) / 10;
  return { valid: true, degrees, label: `${degrees.toFixed(1)}°` };
}

// True Heading (HDG): >= 360 (511 = not available) (ais_protocol.cpp:73-75)
// Strictly distinct from Course Over Ground (COG)!
export function normalizeAisHeading(
  rawDeg: number | null | undefined,
  hasHeading = true,
): { valid: boolean; degrees: number | null; label: string } {
  if (
    !hasHeading ||
    typeof rawDeg !== 'number' ||
    !Number.isFinite(rawDeg) ||
    rawDeg < 0 ||
    rawDeg >= 360
  ) {
    return { valid: false, degrees: null, label: 'UNAVAILABLE' };
  }
  const degrees = Math.round(rawDeg);
  return { valid: true, degrees, label: `${String(degrees).padStart(3, '0')}°` };
}

export function formatAisStationLabel(station: AisStationKind): string {
  switch (station) {
    case 'vessel_a':
      return 'CLASS A';
    case 'vessel_b':
      return 'CLASS B';
    case 'base_station':
      return 'BASE STATION';
    case 'aid_physical':
      return 'PHYSICAL AtoN';
    case 'aid_virtual':
      return 'VIRTUAL AtoN';
    case 'sar_aircraft':
      return 'SAR AIRCRAFT';
    case 'aid_2026':
      return '2026 AtoN';
    case 'other':
    default:
      return 'OTHER STATION';
  }
}

// Exact palette matching ais_dashboard.cpp:103-107 & ais_1_map.png / ais_2_targets.png
export function getAisStationColor(station: AisStationKind): string {
  switch (station) {
    case 'aid_virtual':
    case 'aid_2026':
      return '#ff9a2e'; // kAmber
    case 'aid_physical':
      return '#2ee8ff'; // kCyan
    case 'sar_aircraft':
      return '#ff3b30'; // kRed
    case 'base_station':
      return '#009eff'; // kBlue
    case 'vessel_a':
    case 'vessel_b':
    case 'other':
    default:
      return '#6bff42'; // kGreen
  }
}

export function getAisTargetId(t: Pick<AisTarget, 'identity_kind' | 'mmsi' | 'source_id28'>): number {
  return t.identity_kind === 'source_id28' ? t.source_id28 : t.mmsi;
}

export function getAisTargetKey(t: Pick<AisTarget, 'identity_kind' | 'mmsi' | 'source_id28'>): string {
  return `${t.identity_kind}:${getAisTargetId(t)}`;
}

// Type 28 uses Source ID — NEVER silently labeled as MMSI (ais_dashboard.hpp:10, ais_dashboard.cpp:120-128)
export function formatAisIdentity(
  identityKind: AisIdentityKind,
  mmsi: number,
  sourceId28: number,
): { label: 'MMSI' | 'SOURCE ID'; value: string; full: string } {
  if (identityKind === 'source_id28') {
    const val = String(Math.max(0, Math.floor(sourceId28)));
    return { label: 'SOURCE ID', value: val, full: `SOURCE ID ${val}` };
  }
  const val = String(Math.max(0, Math.floor(mmsi))).padStart(9, '0');
  return { label: 'MMSI', value: val, full: `MMSI ${val}` };
}

export function formatAisPosition(latE7: number, lonE7: number): string {
  const norm = normalizeAisCoordinate(latE7, lonE7);
  if (!norm.valid) return 'INVALID / UNAVAILABLE';
  const latHem = norm.lat < 0 ? 'S' : 'N';
  const lonHem = norm.lon < 0 ? 'W' : 'E';
  return `${Math.abs(norm.lat).toFixed(5)}°${latHem}, ${Math.abs(norm.lon).toFixed(5)}°${lonHem}`;
}

export function formatAisAge(ageS: number | null | undefined): string {
  if (typeof ageS !== 'number' || !Number.isFinite(ageS) || ageS < 0 || ageS >= 0xffffffff) {
    return 'UNKNOWN';
  }
  const sec = Math.floor(ageS);
  if (sec < 60) return `${sec}s`;
  const min = Math.floor(sec / 60);
  const rem = sec % 60;
  if (min < 60) return `${min}m ${String(rem).padStart(2, '0')}s`;
  const hr = Math.floor(min / 60);
  return `${hr}h ${String(min % 60).padStart(2, '0')}m`;
}

export function isAisTargetPositionStale(target: AisTarget): boolean {
  if (!target.has_position) return false;
  if (target.position_stale) return true;
  return typeof target.position_age_s === 'number' && target.position_age_s >= AIS_POSITION_STALE_S;
}

export function isAisTargetMapValid(target: AisTarget): boolean {
  if (!target.has_position || isAisTargetPositionStale(target)) return false;
  return normalizeAisCoordinate(target.lat_e7, target.lon_e7).mapValid;
}

export function describeAisShipType(code: number | null | undefined): string | null {
  if (typeof code !== 'number' || !Number.isInteger(code) || code <= 0 || code > 255) {
    return null;
  }
  if (code >= 20 && code <= 29) return `WIG (${code})`;
  if (code === 30) return `Fishing (${code})`;
  if (code === 31 || code === 32) return `Towing (${code})`;
  if (code === 33) return `Dredging / Underwater Ops (${code})`;
  if (code === 34) return `Diving Ops (${code})`;
  if (code === 35) return `Military Ops (${code})`;
  if (code === 36) return `Sailing (${code})`;
  if (code === 37) return `Pleasure Craft (${code})`;
  if (code >= 40 && code <= 49) return `High-Speed Craft (${code})`;
  if (code === 50) return `Pilot Vessel (${code})`;
  if (code === 51) return `Search & Rescue (${code})`;
  if (code === 52) return `Tug (${code})`;
  if (code === 53) return `Port Tender (${code})`;
  if (code === 55) return `Law Enforcement (${code})`;
  if (code >= 60 && code <= 69) return `Passenger (${code})`;
  if (code >= 70 && code <= 79) return `Cargo (${code})`;
  if (code >= 80 && code <= 89) return `Tanker (${code})`;
  if (code >= 90 && code <= 99) return `Other Type (${code})`;
  return `Ship Type ${code}`;
}

// Pure port of apps/orcsdr-tab5/ui/ais_map_policy.hpp:choose_map_center()
export type AisMapCenterOrigin = 'none' | 'receiver' | 'ais_target';

export interface AisMapCenter {
  origin: AisMapCenterOrigin;
  lat: number;
  lon: number;
  targetKey: string | null;
}

export function chooseAisMapCenter(params: {
  receiverConfigured: boolean;
  receiverLat: number;
  receiverLon: number;
  targets: AisTarget[];
  selectedKey: string | null;
  anchorKey: string | null;
}): AisMapCenter {
  if (params.receiverConfigured) {
    const rec = normalizeAisCoordinate(
      Math.round(params.receiverLat * 1e7),
      Math.round(params.receiverLon * 1e7),
    );
    if (rec.mapValid) {
      return { origin: 'receiver', lat: rec.lat, lon: rec.lon, targetKey: null };
    }
  }

  const findFresh = (key: string | null): AisMapCenter | null => {
    if (!key) return null;
    for (const t of params.targets) {
      if (getAisTargetKey(t) !== key) continue;
      if (!isAisTargetMapValid(t)) return null;
      return {
        origin: 'ais_target',
        lat: t.lat_e7 / 1e7,
        lon: t.lon_e7 / 1e7,
        targetKey: key,
      };
    }
    return null;
  };

  const fromSel = findFresh(params.selectedKey);
  if (fromSel) return fromSel;

  const fromAnchor = findFresh(params.anchorKey);
  if (fromAnchor) return fromAnchor;

  for (const t of params.targets) {
    if (isAisTargetMapValid(t)) {
      return {
        origin: 'ais_target',
        lat: t.lat_e7 / 1e7,
        lon: t.lon_e7 / 1e7,
        targetKey: getAisTargetKey(t),
      };
    }
  }

  return { origin: 'none', lat: 0, lon: 0, targetKey: null };
}

export type AisTargetSortBy = 'recent' | 'name' | 'speed' | 'id';
export type AisStationFilter = 'all' | 'vessels' | 'aton' | 'base_sar';

export interface AisBrowserFilter {
  query: string;
  stationGroup: AisStationFilter;
  hideStale: boolean;
  withPositionOnly: boolean;
  sortBy: AisTargetSortBy;
}

export function filterAndSortAisTargets(
  targets: AisTarget[],
  filter: AisBrowserFilter,
): AisTarget[] {
  const q = filter.query.trim().toUpperCase();
  const filtered = targets.filter((t) => {
    if (filter.hideStale && isAisTargetPositionStale(t)) return false;
    if (filter.withPositionOnly && (!t.has_position || !normalizeAisCoordinate(t.lat_e7, t.lon_e7).valid)) {
      return false;
    }
    if (filter.stationGroup === 'vessels') {
      if (t.station !== 'vessel_a' && t.station !== 'vessel_b' && t.station !== 'other') return false;
    } else if (filter.stationGroup === 'aton') {
      if (t.station !== 'aid_physical' && t.station !== 'aid_virtual' && t.station !== 'aid_2026') {
        return false;
      }
    } else if (filter.stationGroup === 'base_sar') {
      if (t.station !== 'base_station' && t.station !== 'sar_aircraft') return false;
    }

    if (q) {
      const id = formatAisIdentity(t.identity_kind, t.mmsi, t.source_id28);
      const hay = [
        t.name,
        t.callsign,
        t.destination,
        t.description,
        t.nav_status,
        id.full,
        id.value,
        formatAisStationLabel(t.station),
      ]
        .join(' ')
        .toUpperCase();
      if (!hay.includes(q)) return false;
    }
    return true;
  });

  const sorted = [...filtered];
  sorted.sort((a, b) => {
    if (filter.sortBy === 'name') {
      const na = normalizeAisText(a.name) ?? 'ZZZZZZ';
      const nb = normalizeAisText(b.name) ?? 'ZZZZZZ';
      const cmp = na.localeCompare(nb);
      if (cmp !== 0) return cmp;
    } else if (filter.sortBy === 'speed') {
      const sa = normalizeAisSog(a.speed_tenths_kn, a.has_speed).knots ?? -1;
      const sb = normalizeAisSog(b.speed_tenths_kn, b.has_speed).knots ?? -1;
      if (sb !== sa) return sb - sa;
    } else if (filter.sortBy === 'id') {
      const ia = getAisTargetId(a);
      const ib = getAisTargetId(b);
      if (ia !== ib) return ia - ib;
    }
    // Default / tie-break: newest heard first (matching ais_snapshot_adapter.cpp:36-41)
    if (a.heard_age_s !== b.heard_age_s) return a.heard_age_s - b.heard_age_s;
    return getAisTargetId(a) - getAisTargetId(b);
  });

  return sorted;
}
