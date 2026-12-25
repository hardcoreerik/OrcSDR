// Pure TypeScript Web Mercator (EPSG:3857) projection, slippy-tile math,
// configurable tile provider validation, bounded track trails, and browser-side
// aircraft filtering for OrcSDR ADS-B RADAR.
//
// Zero external runtime dependencies — 100% self-hostable for offline Tab5/P4 use.
// Remote map tiles are strictly opt-in and fetched directly by the browser.

import type { AdsbAircraft, AdsbRangeNm } from '../types/orcsdr';

export const TILE_SIZE = 256;
export const MIN_ZOOM = 4;
export const MAX_ZOOM = 15;
export const MAX_TRAIL_POINTS_PER_AIRCRAFT = 48;
export const MAX_TRACKED_TRAILS = 64;

export type TileProviderId = 'carto_dark' | 'osm_standard' | 'custom';

export interface TileProviderSpec {
  id: TileProviderId;
  name: string;
  urlTemplate: string;
  attribution: string;
  maxZoom: number;
  policyNote: string;
}

export const BUILTIN_TILE_PROVIDERS: TileProviderSpec[] = [
  {
    id: 'carto_dark',
    name: 'CARTO Dark Matter',
    urlTemplate: 'https://a.basemaps.cartocdn.com/dark_all/{z}/{x}/{y}.png',
    attribution: '© OpenStreetMap contributors, © CARTO',
    maxZoom: 15,
    policyNote:
      'CARTO Basemaps free tier is for personal/non-commercial preview use; commercial or high-volume deployments require a licensed provider or self-hosted tile server.',
  },
  {
    id: 'osm_standard',
    name: 'OpenStreetMap Standard',
    urlTemplate: 'https://tile.openstreetmap.org/{z}/{x}/{y}.png',
    attribution: '© OpenStreetMap contributors (ODbL)',
    maxZoom: 15,
    policyNote:
      'Subject to the OSMF Tile Usage Policy: light personal browsing only, browser caching enabled, no bulk downloading or heavy commercial traffic.',
  },
  {
    id: 'custom',
    name: 'Custom / Self-Hosted XYZ',
    urlTemplate: '',
    attribution: 'Custom tile provider',
    maxZoom: 15,
    policyNote:
      'Point to your own LAN tile server (e.g. TileServer GL / Protomaps) or licensed tile URL template using {z}/{x}/{y}. Never embed private API keys in shared builds.',
  },
];

export type ReceiverLocationSource =
  | 'unset'
  | 'device_verified'
  | 'manual_local'
  | 'browser_geolocation'
  | 'simulated_preview';

export interface ReceiverLocationState {
  configured: boolean;
  latitude: number;
  longitude: number;
  source: ReceiverLocationSource;
  updatedAtMs: number | null;
  accuracyMeters?: number | null;
  label?: string;
}

export interface TileCoord {
  z: number;
  x: number;
  y: number;
  key: string;
  screenX: number;
  screenY: number;
}

export interface TrailPoint {
  lat: number;
  lon: number;
  altitude_ft: number;
  timestamp_utc: number;
}

export function clampZoom(z: number, maxZoom = MAX_ZOOM): number {
  if (!Number.isFinite(z)) return 9;
  return Math.max(MIN_ZOOM, Math.min(Math.min(MAX_ZOOM, maxZoom), Math.round(z)));
}

export function clampLat(lat: number): number {
  return Math.max(-85.05112878, Math.min(85.05112878, lat));
}

export function normalizeLon(lon: number): number {
  let l = lon;
  while (l < -180) l += 360;
  while (l > 180) l -= 360;
  return l;
}

// Convert lat/lon to global Web Mercator pixel coordinates at zoom z
export function latLonToWorldPixel(
  lat: number,
  lon: number,
  zoom: number,
): { x: number; y: number } {
  const scale = TILE_SIZE * Math.pow(2, zoom);
  const clampedLat = clampLat(lat);
  const rad = (clampedLat * Math.PI) / 180;
  const x = ((normalizeLon(lon) + 180) / 360) * scale;
  const y =
    ((1 - Math.log(Math.tan(rad) + 1 / Math.cos(rad)) / Math.PI) / 2) * scale;
  return { x, y };
}

// Inverse: global Web Mercator pixel coordinates to lat/lon
export function worldPixelToLatLon(
  x: number,
  y: number,
  zoom: number,
): { lat: number; lon: number } {
  const scale = TILE_SIZE * Math.pow(2, zoom);
  const lon = (x / scale) * 360 - 180;
  const n = Math.PI - (2 * Math.PI * y) / scale;
  const lat = (180 / Math.PI) * Math.atan(0.5 * (Math.exp(n) - Math.exp(-n)));
  return { lat: clampLat(lat), lon: normalizeLon(lon) };
}

// Project lat/lon to viewport screen coordinates relative to centerLat/centerLon
export function projectLatLonToScreen(
  lat: number,
  lon: number,
  centerLat: number,
  centerLon: number,
  zoom: number,
  viewWidth: number,
  viewHeight: number,
): { x: number; y: number } {
  const worldSize = TILE_SIZE * Math.pow(2, zoom);
  const center = latLonToWorldPixel(centerLat, centerLon, zoom);
  const pt = latLonToWorldPixel(lat, lon, zoom);
  let dx = pt.x - center.x;
  // Shortest wrap across antimeridian
  if (dx > worldSize / 2) dx -= worldSize;
  if (dx < -worldSize / 2) dx += worldSize;
  return {
    x: viewWidth / 2 + dx,
    y: viewHeight / 2 + (pt.y - center.y),
  };
}

// Meters per pixel at given latitude and zoom in EPSG:3857
export function metersPerPixel(lat: number, zoom: number): number {
  const earthCircumferenceM = 40_075_016.686;
  return (
    (earthCircumferenceM * Math.cos((clampLat(lat) * Math.PI) / 180)) /
    (TILE_SIZE * Math.pow(2, zoom))
  );
}

export function nmToPixels(nm: number, lat: number, zoom: number): number {
  const meters = nm * 1852;
  const mpp = metersPerPixel(lat, zoom);
  if (mpp <= 0) return 0;
  return meters / mpp;
}

// Pick an initial integer Web Mercator zoom that fits the requested radar rangeNm cleanly
export function zoomForRangeNm(rangeNm: AdsbRangeNm, lat: number, minDimPx: number): number {
  const desiredRadiusPx = Math.max(90, minDimPx * 0.42);
  let bestZ = 8;
  let bestErr = Infinity;
  for (let z = MIN_ZOOM; z <= MAX_ZOOM; z++) {
    const rPx = nmToPixels(rangeNm, lat, z);
    const err = Math.abs(Math.log(Math.max(1, rPx) / desiredRadiusPx));
    if (err < bestErr) {
      bestErr = err;
      bestZ = z;
    }
  }
  return bestZ;
}

// Enumerate visible slippy tiles for the given viewport
export function computeVisibleTiles(
  centerLat: number,
  centerLon: number,
  zoom: number,
  viewWidth: number,
  viewHeight: number,
): TileCoord[] {
  const z = clampZoom(zoom);
  const numTiles = Math.pow(2, z);
  const center = latLonToWorldPixel(centerLat, centerLon, z);
  const topLeftX = center.x - viewWidth / 2;
  const topLeftY = center.y - viewHeight / 2;
  const minTx = Math.floor(topLeftX / TILE_SIZE);
  const maxTx = Math.floor((topLeftX + viewWidth) / TILE_SIZE);
  const minTy = Math.max(0, Math.floor(topLeftY / TILE_SIZE));
  const maxTy = Math.min(numTiles - 1, Math.floor((topLeftY + viewHeight) / TILE_SIZE));

  const tiles: TileCoord[] = [];
  for (let ty = minTy; ty <= maxTy; ty++) {
    for (let tx = minTx; tx <= maxTx; tx++) {
      const wrappedX = ((tx % numTiles) + numTiles) % numTiles;
      tiles.push({
        z,
        x: wrappedX,
        y: ty,
        key: `${z}/${wrappedX}/${ty}`,
        screenX: tx * TILE_SIZE - topLeftX,
        screenY: ty * TILE_SIZE - topLeftY,
      });
    }
  }
  return tiles;
}

// Validate user-configured tile URL template (must be http(s) and contain {z}, {x}, {y})
export function validateTileUrlTemplate(raw: string): { valid: boolean; reason?: string } {
  const trimmed = raw.trim();
  if (!trimmed) return { valid: false, reason: 'URL template is empty' };
  if (!/^https?:\/\//i.test(trimmed)) {
    return { valid: false, reason: 'URL must start with https:// or http://' };
  }
  if (!trimmed.includes('{z}') || !trimmed.includes('{x}') || !trimmed.includes('{y}')) {
    return { valid: false, reason: 'Template must include {z}, {x}, and {y} placeholders' };
  }
  if (/[\s<>'"]/.test(trimmed)) {
    return { valid: false, reason: 'Template contains invalid characters' };
  }
  return { valid: true };
}

export function buildTileUrl(template: string, z: number, x: number, y: number): string {
  return template
    .replaceAll('{z}', String(z))
    .replaceAll('{x}', String(x))
    .replaceAll('{y}', String(y));
}

// Update bounded browser-side aircraft trail ring buffer (no device memory used)
export function appendAircraftTrails(
  existing: Map<number, TrailPoint[]>,
  aircraft: AdsbAircraft[],
): Map<number, TrailPoint[]> {
  const next = new Map(existing);
  const activeIcaos = new Set<number>();

  for (const ac of aircraft) {
    if (!ac.has_position || !Number.isFinite(ac.latitude) || !Number.isFinite(ac.longitude)) {
      continue;
    }
    activeIcaos.add(ac.icao);
    const prev = next.get(ac.icao) ?? [];
    const last = prev[prev.length - 1];
    const moved =
      !last ||
      Math.abs(last.lat - ac.latitude) > 0.0001 ||
      Math.abs(last.lon - ac.longitude) > 0.0001;
    if (moved) {
      const updated = [
        ...prev,
        {
          lat: ac.latitude,
          lon: ac.longitude,
          altitude_ft: ac.altitude_ft,
          timestamp_utc: ac.last_seen_utc,
        },
      ].slice(-MAX_TRAIL_POINTS_PER_AIRCRAFT);
      next.set(ac.icao, updated);
    }
  }

  // Cap total tracked ICAO trails to MAX_TRACKED_TRAILS (evict inactive entries first)
  if (next.size > MAX_TRACKED_TRAILS) {
    for (const icao of Array.from(next.keys())) {
      if (next.size <= MAX_TRACKED_TRAILS) break;
      if (!activeIcaos.has(icao)) next.delete(icao);
    }
    while (next.size > MAX_TRACKED_TRAILS) {
      const firstKey = next.keys().next().value;
      if (firstKey === undefined) break;
      next.delete(firstKey);
    }
  }

  return next;
}

export interface AdsbBrowserFilter {
  query: string;
  minAltitudeFt: number;
  hideStale: boolean;
}

export function filterAdsbAircraft(
  aircraft: AdsbAircraft[],
  filter: AdsbBrowserFilter,
): AdsbAircraft[] {
  const q = filter.query.trim().toUpperCase();
  return aircraft.filter((ac) => {
    if (filter.hideStale && ac.stale) return false;
    if (filter.minAltitudeFt > 0 && (!ac.has_altitude || ac.altitude_ft < filter.minAltitudeFt)) {
      return false;
    }
    if (q) {
      const hay = `${ac.callsign} ${ac.icao_hex} ${ac.registration} ${ac.type} ${ac.owner}`.toUpperCase();
      if (!hay.includes(q)) return false;
    }
    return true;
  });
}

export function formatLocationSourceLabel(source: ReceiverLocationSource): string {
  switch (source) {
    case 'device_verified':
      return 'DEVICE TELEMETRY (VERIFIED)';
    case 'manual_local':
      return 'MANUAL LOCAL (BROWSER)';
    case 'browser_geolocation':
      return 'BROWSER GEOLOCATION (USER-SELECTED)';
    case 'simulated_preview':
      return 'SIMULATED PREVIEW LOCATION';
    case 'unset':
    default:
      return 'LOCATION NOT SET';
  }
}
