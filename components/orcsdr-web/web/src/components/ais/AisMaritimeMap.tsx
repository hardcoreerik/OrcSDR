import React, { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import {
  Crosshair,
  Globe,
  Layers,
  LocateFixed,
  MapPin,
  Settings2,
  WifiOff,
  X,
} from 'lucide-react';
import { fetchPreviewFt8World } from '../../services/api';
import type { AisTarget, Ft8WorldDataPayload } from '../../types/orcsdr';
import {
  BUILTIN_TILE_PROVIDERS,
  MAX_ZOOM,
  MIN_ZOOM,
  TILE_SIZE,
  buildTileUrl,
  clampLat,
  clampZoom,
  computeVisibleTiles,
  formatLocationSourceLabel,
  latLonToWorldPixel,
  nmToPixels,
  normalizeLon,
  projectLatLonToScreen,
  validateTileUrlTemplate,
  worldPixelToLatLon,
  zoomForRangeNm,
  type ReceiverLocationState,
  type TileProviderId,
} from '../../utils/adsbGeoMap';
import {
  chooseAisMapCenter,
  formatAisIdentity,
  formatAisStationLabel,
  getAisStationColor,
  getAisTargetKey,
  isAisTargetPositionStale,
  normalizeAisCog,
  normalizeAisCoordinate,
  normalizeAisHeading,
  normalizeAisSog,
  normalizeAisText,
} from '../../utils/aisProtocol';

export type AisRangeNm = 10 | 25 | 50 | 100;

interface OnlineMapConfig {
  enabled: boolean;
  providerId: TileProviderId;
  customUrl: string;
  customAttribution: string;
}

interface AisMaritimeMapProps {
  location: ReceiverLocationState;
  rangeNm: AisRangeNm;
  isSimulatedData: boolean;
  targets: AisTarget[];
  selectedKey: string | null;
  onSelectTarget: (key: string) => void;
  onChangeRangeNm: (next: AisRangeNm) => void;
  onOpenLocationEdit: () => void;
  onRequestBrowserGeolocation: () => void;
  geoBusy?: boolean;
  geoError?: string | null;
}

const STORAGE_KEY = 'orcsdr_ais_online_map_v1';
const RANGES: AisRangeNm[] = [10, 25, 50, 100];

function loadSavedMapConfig(): OnlineMapConfig {
  try {
    const raw = window.localStorage.getItem(STORAGE_KEY);
    if (!raw) {
      return {
        enabled: false, // Strictly opt-in by default
        providerId: 'carto_dark',
        customUrl: '',
        customAttribution: 'Custom tile provider',
      };
    }
    const parsed = JSON.parse(raw) as Partial<OnlineMapConfig>;
    const providerId: TileProviderId =
      parsed.providerId === 'osm_standard' || parsed.providerId === 'custom'
        ? parsed.providerId
        : 'carto_dark';
    return {
      enabled: Boolean(parsed.enabled),
      providerId,
      customUrl: typeof parsed.customUrl === 'string' ? parsed.customUrl : '',
      customAttribution:
        typeof parsed.customAttribution === 'string' && parsed.customAttribution.trim()
          ? parsed.customAttribution
          : 'Custom tile provider',
    };
  } catch {
    return {
      enabled: false,
      providerId: 'carto_dark',
      customUrl: '',
      customAttribution: 'Custom tile provider',
    };
  }
}

export const AisMaritimeMap: React.FC<AisMaritimeMapProps> = ({
  location,
  rangeNm,
  isSimulatedData,
  targets,
  selectedKey,
  onSelectTarget,
  onChangeRangeNm,
  onOpenLocationEdit,
  onRequestBrowserGeolocation,
  geoBusy = false,
  geoError = null,
}) => {
  const containerRef = useRef<HTMLDivElement | null>(null);
  const [size, setSize] = useState({ width: 760, height: 420 });

  const [mapConfig, setMapConfig] = useState<OnlineMapConfig>(loadSavedMapConfig);
  const [settingsOpen, setSettingsOpen] = useState(false);
  const [showTrails, setShowTrails] = useState(true);
  const [showLabels, setShowLabels] = useState(true);
  const [showStaleOnMap, setShowStaleOnMap] = useState(true);

  const [worldData, setWorldData] = useState<Ft8WorldDataPayload | null>(null);
  const [anchorKey, setAnchorKey] = useState<string | null>(null);

  // Tile load health tracking for honest offline/error fallback
  const [tileErrors, setTileErrors] = useState(0);
  const [tileLoadedCount, setTileLoadedCount] = useState(0);

  // Native map centering policy (ais_map_policy.hpp:32-62)
  const autoCenter = useMemo(
    () =>
      chooseAisMapCenter({
        receiverConfigured: location.configured,
        receiverLat: location.latitude,
        receiverLon: location.longitude,
        targets,
        selectedKey,
        anchorKey,
      }),
    [location.configured, location.latitude, location.longitude, targets, selectedKey, anchorKey],
  );

  // Remember anchored AIS station so snapshot reordering doesn't jump map center
  useEffect(() => {
    if (autoCenter.origin === 'ais_target' && autoCenter.targetKey && !anchorKey) {
      setAnchorKey(autoCenter.targetKey);
    }
  }, [autoCenter.origin, autoCenter.targetKey, anchorKey]);

  const [panOverride, setPanOverride] = useState<{ lat: number; lon: number } | null>(null);
  const [zoomOverride, setZoomOverride] = useState<number | null>(null);

  const dragRef = useRef<{
    active: boolean;
    startX: number;
    startY: number;
    startCenterX: number;
    startCenterY: number;
    zoom: number;
  } | null>(null);

  // Persist user's opt-in online map preferences locally
  useEffect(() => {
    try {
      window.localStorage.setItem(STORAGE_KEY, JSON.stringify(mapConfig));
    } catch {
      // Ignore private-browsing storage failures
    }
  }, [mapConfig]);

  // Load Natural Earth coarse coastline vectors for offline basemap fallback
  useEffect(() => {
    let active = true;
    void fetchPreviewFt8World().then((data) => {
      if (active && data) setWorldData(data);
    });
    return () => {
      active = false;
    };
  }, []);

  // Responsive container measurement
  useEffect(() => {
    const el = containerRef.current;
    if (!el) return;
    const measure = () => {
      const rect = el.getBoundingClientRect();
      if (rect.width > 80 && rect.height > 80) {
        setSize({ width: Math.round(rect.width), height: Math.round(rect.height) });
      }
    };
    measure();
    if (typeof ResizeObserver !== 'undefined') {
      const ro = new ResizeObserver(measure);
      ro.observe(el);
      return () => ro.disconnect();
    }
    window.addEventListener('resize', measure);
    return () => window.removeEventListener('resize', measure);
  }, []);

  // Reset tile counters on provider/toggle change
  useEffect(() => {
    setTileErrors(0);
    setTileLoadedCount(0);
  }, [mapConfig.enabled, mapConfig.providerId, mapConfig.customUrl]);

  const hasValidCenter = autoCenter.origin !== 'none';
  const viewLat = panOverride ? panOverride.lat : autoCenter.lat;
  const viewLon = panOverride ? panOverride.lon : autoCenter.lon;

  const autoZoom = useMemo(
    () => zoomForRangeNm(rangeNm, hasValidCenter ? viewLat : 44, Math.min(size.width, size.height)),
    [rangeNm, hasValidCenter, viewLat, size.width, size.height],
  );
  const zoom = zoomOverride !== null ? clampZoom(zoomOverride) : autoZoom;

  const activeProvider = useMemo(
    () =>
      BUILTIN_TILE_PROVIDERS.find((p) => p.id === mapConfig.providerId) ??
      BUILTIN_TILE_PROVIDERS[0],
    [mapConfig.providerId],
  );

  const activeUrlTemplate =
    mapConfig.providerId === 'custom' ? mapConfig.customUrl.trim() : activeProvider.urlTemplate;
  const urlValidation = useMemo(
    () => validateTileUrlTemplate(activeUrlTemplate),
    [activeUrlTemplate],
  );

  const onlineTilesActive = mapConfig.enabled && hasValidCenter && urlValidation.valid;

  const visibleTiles = useMemo(() => {
    if (!onlineTilesActive) return [];
    return computeVisibleTiles(viewLat, viewLon, zoom, size.width, size.height);
  }, [onlineTilesActive, viewLat, viewLon, zoom, size.width, size.height]);

  const offlineCoastPaths = useMemo(() => {
    if (!worldData || !hasValidCenter) return [];
    const paths: Array<{ d: string; kind: number }> = [];
    for (const seg of worldData.segments) {
      const pts = seg.points;
      if (pts.length < 4) continue;
      let d = '';
      let prevX = 0;
      let prevY = 0;
      let hasAnyInBounds = false;
      for (let i = 0; i < pts.length; i += 2) {
        const lon = pts[i];
        const lat = pts[i + 1];
        const p = projectLatLonToScreen(lat, lon, viewLat, viewLon, zoom, size.width, size.height);
        if (
          p.x >= -140 &&
          p.x <= size.width + 140 &&
          p.y >= -140 &&
          p.y <= size.height + 140
        ) {
          hasAnyInBounds = true;
        }
        const jumped = i > 0 && (Math.abs(p.x - prevX) > size.width * 0.8 || Math.abs(p.y - prevY) > size.height * 0.8);
        if (i === 0 || jumped) {
          d += `M${p.x.toFixed(1)},${p.y.toFixed(1)}`;
        } else {
          d += `L${p.x.toFixed(1)},${p.y.toFixed(1)}`;
        }
        prevX = p.x;
        prevY = p.y;
      }
      if (hasAnyInBounds && d) {
        paths.push({ d, kind: seg.kind });
      }
    }
    return paths;
  }, [worldData, hasValidCenter, viewLat, viewLon, zoom, size.width, size.height]);

  const receiverScreen = useMemo(() => {
    if (!location.configured) return null;
    return projectLatLonToScreen(
      location.latitude,
      location.longitude,
      viewLat,
      viewLon,
      zoom,
      size.width,
      size.height,
    );
  }, [location.configured, location.latitude, location.longitude, viewLat, viewLon, zoom, size.width, size.height]);

  const rangeRings = useMemo(() => {
    if (!hasValidCenter) return [];
    const anchorScreen = receiverScreen ?? { x: size.width / 2, y: size.height / 2 };
    const anchorLat = location.configured ? location.latitude : viewLat;
    return [0.25, 0.5, 0.75, 1].map((frac) => {
      const nm = Number((rangeNm * frac).toFixed(1));
      const rPx = nmToPixels(nm, anchorLat, zoom);
      return { nm, rPx, cx: anchorScreen.x, cy: anchorScreen.y };
    });
  }, [hasValidCenter, receiverScreen, size.width, size.height, location.configured, location.latitude, viewLat, rangeNm, zoom]);

  // Project targets with valid coordinates (distinguishing fresh vs stale!)
  const projectedTargets = useMemo(() => {
    if (!hasValidCenter) return [];
    return targets
      .map((t) => {
        if (!t.has_position) return null;
        const coord = normalizeAisCoordinate(t.lat_e7, t.lon_e7);
        if (!coord.mapValid) return null;
        const stale = isAisTargetPositionStale(t);
        if (stale && !showStaleOnMap) return null;
        const pt = projectLatLonToScreen(
          coord.lat,
          coord.lon,
          viewLat,
          viewLon,
          zoom,
          size.width,
          size.height,
        );
        const trailPoints =
          showTrails && t.history.length >= 2
            ? t.history
                .map((fix) => {
                  const fc = normalizeAisCoordinate(fix.lat_e7, fix.lon_e7);
                  if (!fc.mapValid) return null;
                  return projectLatLonToScreen(
                    fc.lat,
                    fc.lon,
                    viewLat,
                    viewLon,
                    zoom,
                    size.width,
                    size.height,
                  );
                })
                .filter((p): p is { x: number; y: number } => p !== null)
            : [];
        const hdg = normalizeAisHeading(t.heading_deg, t.has_heading);
        const cog = normalizeAisCog(t.course_tenths_deg, t.has_course);
        const sog = normalizeAisSog(t.speed_tenths_kn, t.has_speed);
        const orientationDeg = hdg.valid
          ? hdg.degrees
          : cog.valid && (sog.knots ?? 0) > 0.2
            ? cog.degrees
            : null;
        return {
          target: t,
          key: getAisTargetKey(t),
          x: pt.x,
          y: pt.y,
          stale,
          color: getAisStationColor(t.station),
          orientationDeg,
          trailPoints,
          label: normalizeAisText(t.name) ?? formatAisIdentity(t.identity_kind, t.mmsi, t.source_id28).value,
        };
      })
      .filter((item): item is NonNullable<typeof item> => item !== null);
  }, [hasValidCenter, targets, showStaleOnMap, showTrails, viewLat, viewLon, zoom, size.width, size.height]);

  const handlePointerDown = useCallback(
    (e: React.PointerEvent<HTMLDivElement>) => {
      if (!hasValidCenter || e.button !== 0) return;
      if ((e.target as HTMLElement).closest('button, input, select, [data-ais-marker="true"]')) {
        return;
      }
      e.currentTarget.setPointerCapture(e.pointerId);
      const centerWorld = latLonToWorldPixel(viewLat, viewLon, zoom);
      dragRef.current = {
        active: true,
        startX: e.clientX,
        startY: e.clientY,
        startCenterX: centerWorld.x,
        startCenterY: centerWorld.y,
        zoom,
      };
    },
    [hasValidCenter, viewLat, viewLon, zoom],
  );

  const handlePointerMove = useCallback((e: React.PointerEvent<HTMLDivElement>) => {
    const drag = dragRef.current;
    if (!drag || !drag.active) return;
    const dx = e.clientX - drag.startX;
    const dy = e.clientY - drag.startY;
    const next = worldPixelToLatLon(
      drag.startCenterX - dx,
      drag.startCenterY - dy,
      drag.zoom,
    );
    setPanOverride({ lat: clampLat(next.lat), lon: normalizeLon(next.lon) });
  }, []);

  const handlePointerUp = useCallback((e: React.PointerEvent<HTMLDivElement>) => {
    if (dragRef.current?.active) {
      dragRef.current = null;
      try {
        e.currentTarget.releasePointerCapture(e.pointerId);
      } catch {
        // Ignore if not captured
      }
    }
  }, []);

  const handleWheel = useCallback(
    (e: React.WheelEvent<HTMLDivElement>) => {
      if (!hasValidCenter) return;
      e.preventDefault();
      const delta = e.deltaY < 0 ? 1 : -1;
      setZoomOverride((prev) => clampZoom((prev ?? zoom) + delta));
    },
    [hasValidCenter, zoom],
  );

  const handleRecenter = useCallback(() => {
    setPanOverride(null);
    setZoomOverride(null);
  }, []);

  const handleZoomStep = useCallback(
    (dir: 1 | -1) => {
      setZoomOverride((prev) => clampZoom((prev ?? zoom) + dir));
    },
    [zoom],
  );

  const tilesFailing = onlineTilesActive && tileErrors > 0 && tileLoadedCount === 0;
  const attributionText =
    mapConfig.providerId === 'custom'
      ? mapConfig.customAttribution.trim() || 'Custom tile server'
      : activeProvider.attribution;

  return (
    <div className="flex flex-col border border-[#00bfff]/55 bg-black">
      {/* Map Header & Controls Bar */}
      <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#00bfff]/55 px-3 py-2 font-mono text-xs">
        <div className="flex flex-wrap items-center gap-x-3 gap-y-1">
          <span className="font-semibold tracking-wider text-[#2ee8ff]">LOCAL MARITIME MAP</span>
          <span className="text-[11px] text-[#9c9e9c]">
            {formatLocationSourceLabel(location.source)}
          </span>
          {location.configured && (
            <span className="text-[11px] text-white orc-tabular">
              {location.latitude.toFixed(4)}°, {location.longitude.toFixed(4)}°
            </span>
          )}
        </div>

        <div className="flex flex-wrap items-center gap-1.5">
          {/* Native 10/25/50/100 NM range selector */}
          <div className="flex items-center border border-[#00bfff]/55 bg-black">
            {RANGES.map((r) => (
              <button
                key={r}
                type="button"
                onClick={() => {
                  setZoomOverride(null);
                  onChangeRangeNm(r);
                }}
                className={`min-h-[32px] whitespace-nowrap px-2 font-mono text-[11px] transition-colors ${
                  rangeNm === r && zoomOverride === null
                    ? 'bg-[#102914] font-semibold text-[#6bff42]'
                    : 'text-[#9c9e9c] hover:text-white'
                }`}
              >
                {r}NM
              </button>
            ))}
          </div>

          <button
            type="button"
            onClick={() => handleZoomStep(-1)}
            disabled={!hasValidCenter || zoom <= MIN_ZOOM}
            title="Zoom out"
            className="min-h-[32px] min-w-[32px] border border-[#00bfff]/55 bg-black px-2 font-mono text-xs font-bold text-white hover:border-[#2ee8ff] disabled:opacity-40"
          >
            −
          </button>
          <button
            type="button"
            onClick={() => handleZoomStep(1)}
            disabled={!hasValidCenter || zoom >= MAX_ZOOM}
            title="Zoom in"
            className="min-h-[32px] min-w-[32px] border border-[#00bfff]/55 bg-black px-2 font-mono text-xs font-bold text-white hover:border-[#2ee8ff] disabled:opacity-40"
          >
            +
          </button>
          <button
            type="button"
            onClick={handleRecenter}
            disabled={!hasValidCenter}
            title="Re-center map"
            className="inline-flex min-h-[32px] items-center gap-1 whitespace-nowrap border border-[#00bfff]/55 bg-black px-2.5 text-[11px] text-white hover:border-[#2ee8ff] disabled:opacity-40"
          >
            <Crosshair className="h-3.5 w-3.5 text-[#2ee8ff]" />
            CENTER
          </button>

          <button
            type="button"
            onClick={() => setShowTrails((v) => !v)}
            className={`min-h-[32px] whitespace-nowrap border px-2 text-[11px] ${
              showTrails
                ? 'border-[#2ee8ff]/70 bg-[#081a24] text-[#2ee8ff]'
                : 'border-[#00bfff]/55 bg-black text-[#9c9e9c]'
            }`}
          >
            TRAILS {showTrails ? 'ON' : 'OFF'}
          </button>
          <button
            type="button"
            onClick={() => setShowLabels((v) => !v)}
            className={`min-h-[32px] whitespace-nowrap border px-2 text-[11px] ${
              showLabels
                ? 'border-[#2ee8ff]/70 bg-[#081a24] text-[#2ee8ff]'
                : 'border-[#00bfff]/55 bg-black text-[#9c9e9c]'
            }`}
          >
            LABELS
          </button>
          <button
            type="button"
            onClick={() => setShowStaleOnMap((v) => !v)}
            className={`min-h-[32px] whitespace-nowrap border px-2 text-[11px] ${
              showStaleOnMap
                ? 'border-[#ff9a2e]/60 bg-[#1a1106] text-[#ff9a2e]'
                : 'border-[#00bfff]/55 bg-black text-[#9c9e9c]'
            }`}
          >
            STALE {showStaleOnMap ? 'ON' : 'OFF'}
          </button>

          <button
            type="button"
            onClick={() => setSettingsOpen((o) => !o)}
            className={`inline-flex min-h-[32px] items-center gap-1 whitespace-nowrap border px-2.5 text-[11px] font-semibold ${
              mapConfig.enabled
                ? 'border-[#6bff42] bg-[#102914] text-[#6bff42]'
                : 'border-[#00bfff]/55 bg-black text-white hover:border-[#2ee8ff]'
            }`}
          >
            {mapConfig.enabled ? <Globe className="h-3.5 w-3.5" /> : <Layers className="h-3.5 w-3.5" />}
            {mapConfig.enabled ? 'ONLINE MAP: ON' : 'OFFLINE MAP'}
            <Settings2 className="h-3 w-3 opacity-80" />
          </button>
        </div>
      </div>

      {/* Collapsible Opt-in Online Map & Receiver Location Drawer */}
      {settingsOpen && (
        <div className="border-b border-[#00bfff]/55 bg-[#05090e] p-3 font-mono text-xs">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="font-semibold text-white">
              BASEMAP & RECEIVER LOCATION (BROWSER-DIRECT · ZERO DEVICE PROXYING)
            </span>
            <button
              type="button"
              onClick={() => setSettingsOpen(false)}
              aria-label="Close map settings"
              className="inline-flex min-h-[28px] min-w-[28px] items-center justify-center border border-[#00bfff]/55 text-[#9c9e9c] hover:text-white"
            >
              <X className="h-3.5 w-3.5" />
            </button>
          </div>

          <div className="mt-2.5 grid grid-cols-1 gap-3 lg:grid-cols-12">
            {/* Online tile opt-in & provider choice */}
            <div className="space-y-2 border border-[#1d2d3d] bg-black p-2.5 lg:col-span-7">
              <div className="flex flex-wrap items-center justify-between gap-2">
                <label className="flex cursor-pointer items-center gap-2 text-white">
                  <input
                    type="checkbox"
                    checked={mapConfig.enabled}
                    onChange={(e) =>
                      setMapConfig((prev) => ({ ...prev, enabled: e.target.checked }))
                    }
                    className="h-4 w-4 accent-[#6bff42]"
                  />
                  <span className="font-semibold">
                    Enable browser-direct online map tiles (Opt-In)
                  </span>
                </label>
                <span className="text-[10px] text-[#ff9a2e]">DEFAULT OFF · OFFLINE SAFE</span>
              </div>

              <p className="text-[11px] leading-relaxed text-[#9c9e9c]">
                Privacy &amp; network notice: When enabled, your browser fetches remote XYZ map
                tiles directly over your internet connection (never proxied through ESP32-P4). Tile
                requests expose your approximate viewed map coordinates and client IP to the
                selected tile provider. When offline or on direct device AP Wi-Fi, the map
                automatically falls back to local Natural Earth coastline vectors and nautical range
                rings.
              </p>

              <div className="grid grid-cols-1 gap-1.5 sm:grid-cols-3">
                {BUILTIN_TILE_PROVIDERS.map((p) => (
                  <button
                    key={p.id}
                    type="button"
                    onClick={() => setMapConfig((prev) => ({ ...prev, providerId: p.id }))}
                    className={`min-h-[34px] border px-2 text-left text-[11px] ${
                      mapConfig.providerId === p.id
                        ? 'border-[#2ee8ff] bg-[#081a24] text-[#2ee8ff]'
                        : 'border-[#00bfff]/55 bg-[#060b10] text-[#d8e1ea] hover:border-[#3d546a]'
                    }`}
                  >
                    <div className="truncate font-semibold">{p.name}</div>
                  </button>
                ))}
              </div>

              <div className="text-[10px] text-[#9c9e9c]">
                Policy &amp; license: {activeProvider.policyNote}
              </div>

              {mapConfig.providerId === 'custom' && (
                <div className="grid grid-cols-1 gap-2 pt-1 sm:grid-cols-2">
                  <div>
                    <label className="block text-[10px] text-[#9c9e9c]">
                      CUSTOM XYZ TEMPLATE (NO EMBEDDED SECRETS)
                    </label>
                    <input
                      type="text"
                      value={mapConfig.customUrl}
                      onChange={(e) =>
                        setMapConfig((prev) => ({ ...prev, customUrl: e.target.value }))
                      }
                      placeholder="https://tiles.example.org/{z}/{x}/{y}.png"
                      className="mt-1 min-h-[34px] w-full border border-[#00bfff]/55 bg-black px-2 text-[11px] text-white outline-none focus:border-[#2ee8ff]"
                    />
                    {!urlValidation.valid && (
                      <div className="mt-0.5 text-[10px] text-[#ff9a2e]">{urlValidation.reason}</div>
                    )}
                  </div>
                  <div>
                    <label className="block text-[10px] text-[#9c9e9c]">CUSTOM ATTRIBUTION</label>
                    <input
                      type="text"
                      value={mapConfig.customAttribution}
                      onChange={(e) =>
                        setMapConfig((prev) => ({ ...prev, customAttribution: e.target.value }))
                      }
                      placeholder="© Your Tile Provider"
                      className="mt-1 min-h-[34px] w-full border border-[#00bfff]/55 bg-black px-2 text-[11px] text-white outline-none focus:border-[#2ee8ff]"
                    />
                  </div>
                </div>
              )}
            </div>

            {/* Receiver location source controls */}
            <div className="flex flex-col justify-between space-y-2 border border-[#1d2d3d] bg-black p-2.5 lg:col-span-5">
              <div>
                <div className="text-[11px] font-semibold text-white">RECEIVER LOCATION</div>
                <div className="mt-1 text-[11px] text-[#9c9e9c]">
                  Current source:{' '}
                  <span className="text-white">{formatLocationSourceLabel(location.source)}</span>
                </div>
                <p className="mt-1 text-[10px] leading-relaxed text-[#9c9e9c]">
                  Firmware `web_console.cpp` does not expose `/api/location` yet. Without a
                  configured location, AIS follows native `ais_map_policy.hpp` and centers on a
                  valid decoded AIS target when available. Browser geolocation runs only on click.
                </p>
                {geoError && (
                  <div className="mt-1.5 text-[10px] text-[#ff9a2e]">{geoError}</div>
                )}
              </div>

              <div className="flex flex-wrap gap-1.5 pt-1">
                <button
                  type="button"
                  onClick={onOpenLocationEdit}
                  className="inline-flex min-h-[34px] items-center gap-1 whitespace-nowrap border border-[#00bfff]/55 bg-black px-2.5 text-[11px] font-semibold text-[#2ee8ff] hover:border-[#2ee8ff]"
                >
                  <MapPin className="h-3.5 w-3.5" />
                  EDIT MANUAL LAT/LON
                </button>
                <button
                  type="button"
                  disabled={geoBusy}
                  onClick={onRequestBrowserGeolocation}
                  className="inline-flex min-h-[34px] items-center gap-1 whitespace-nowrap border border-[#00bfff]/55 bg-black px-2.5 text-[11px] font-semibold text-[#6bff42] hover:border-[#6bff42] disabled:opacity-45"
                >
                  <LocateFixed className="h-3.5 w-3.5" />
                  {geoBusy ? 'LOCATING...' : 'USE BROWSER GPS'}
                </button>
              </div>
            </div>
          </div>
        </div>
      )}

      {/* Map Viewport */}
      <div
        ref={containerRef}
        onPointerDown={handlePointerDown}
        onPointerMove={handlePointerMove}
        onPointerUp={handlePointerUp}
        onPointerCancel={handlePointerUp}
        onWheel={handleWheel}
        className="relative h-[360px] w-full select-none overflow-hidden bg-[#04080e] sm:h-[420px] lg:h-[460px]"
        style={{ touchAction: 'none', cursor: hasValidCenter ? 'grab' : 'default' }}
      >
        {/* Opt-in Online Slippy Tiles Layer (browser-direct, never ESP32-proxied) */}
        {onlineTilesActive && (
          <div className="pointer-events-none absolute inset-0 overflow-hidden">
            {visibleTiles.map((tile) => {
              const url = buildTileUrl(activeUrlTemplate, tile.z, tile.x, tile.y);
              return (
                <img
                  key={tile.key}
                  src={url}
                  alt=""
                  draggable={false}
                  referrerPolicy="no-referrer"
                  onLoad={() => setTileLoadedCount((c) => c + 1)}
                  onError={() => setTileErrors((c) => c + 1)}
                  style={{
                    position: 'absolute',
                    left: `${tile.screenX}px`,
                    top: `${tile.screenY}px`,
                    width: `${TILE_SIZE}px`,
                    height: `${TILE_SIZE}px`,
                    opacity: 0.78,
                  }}
                />
              );
            })}
          </div>
        )}

        {/* Vector Overlay: Offline Coastlines, Range Rings, Actual Track Trails, Receiver, AIS Stations */}
        <svg
          width={size.width}
          height={size.height}
          viewBox={`0 0 ${size.width} ${size.height}`}
          className="absolute inset-0"
        >
          {/* Offline Natural Earth coastlines (shown when online tiles off or failing) */}
          {(!onlineTilesActive || tilesFailing) &&
            offlineCoastPaths.map((p, idx) => (
              <path
                key={idx}
                d={p.d}
                fill="none"
                stroke={p.kind === 0 ? '#2b5244' : '#1b2c3b'}
                strokeWidth={p.kind === 0 ? 1.4 : 0.8}
              />
            ))}

          {/* Nautical range rings centered on receiver (or target anchor) */}
          {rangeRings.map((ring) => (
            <g key={ring.nm}>
              <circle
                cx={ring.cx}
                cy={ring.cy}
                r={ring.rPx}
                fill="none"
                stroke="#1f3548"
                strokeDasharray="4 4"
                strokeWidth={1}
              />
              <text
                x={ring.cx + 4}
                y={ring.cy - ring.rPx + 12}
                fill="#7690a6"
                fontSize="10"
                fontFamily="monospace"
              >
                {ring.nm} NM
              </text>
            </g>
          ))}

          {/* Receiver own-position marker (only when verified or user-configured) */}
          {receiverScreen && (
            <g transform={`translate(${receiverScreen.x.toFixed(1)}, ${receiverScreen.y.toFixed(1)})`}>
              <line x1={-8} y1={0} x2={8} y2={0} stroke="#2ee8ff" strokeWidth={1.2} />
              <line x1={0} y1={-8} x2={0} y2={8} stroke="#2ee8ff" strokeWidth={1.2} />
              <circle cx={0} cy={0} r={4} fill="#080d14" stroke="#2ee8ff" strokeWidth={1.5} />
              <text x={8} y={-6} fill="#2ee8ff" fontSize="10" fontFamily="monospace">
                RX
              </text>
            </g>
          )}

          {/* Actual received bounded position history trails (never extrapolated!) */}
          {projectedTargets.map((item) => {
            if (item.trailPoints.length < 2) return null;
            const ptsStr = item.trailPoints
              .map((p) => `${p.x.toFixed(1)},${p.y.toFixed(1)}`)
              .join(' ');
            const isSel = item.key === selectedKey;
            return (
              <polyline
                key={`trail-${item.key}`}
                points={ptsStr}
                fill="none"
                stroke={item.color}
                strokeWidth={isSel ? 2.2 : 1.3}
                strokeOpacity={item.stale ? 0.35 : isSel ? 0.9 : 0.55}
                strokeDasharray={item.stale ? '3 4' : undefined}
              />
            );
          })}

          {/* AIS Station Markers */}
          {projectedTargets.map((item) => {
            const isSel = item.key === selectedKey;
            const st = item.target.station;
            const opacity = item.stale ? 0.52 : 1;
            const rot = item.orientationDeg ?? 0;

            return (
              <g
                key={item.key}
                data-ais-marker="true"
                transform={`translate(${item.x.toFixed(1)}, ${item.y.toFixed(1)})`}
                onClick={(e) => {
                  e.stopPropagation();
                  onSelectTarget(item.key);
                }}
                style={{ cursor: 'pointer', opacity }}
              >
                {/* Invisible generous hit target for touch */}
                <circle r={18} fill="transparent" />

                {isSel && (
                  <circle
                    r={14}
                    fill="none"
                    stroke="#ffffff"
                    strokeWidth={1.6}
                    strokeDasharray={item.stale ? '3 2' : undefined}
                  />
                )}

                {st === 'base_station' ? (
                  <rect
                    x={-6}
                    y={-6}
                    width={12}
                    height={12}
                    fill={item.color}
                    stroke="#04080e"
                    strokeWidth={1.2}
                  />
                ) : st === 'aid_physical' || st === 'aid_virtual' || st === 'aid_2026' ? (
                  <polygon
                    points="0,-8 7,0 0,8 -7,0"
                    fill={st === 'aid_physical' ? item.color : '#080d14'}
                    stroke={item.color}
                    strokeWidth={1.8}
                    strokeDasharray={st === 'aid_virtual' || st === 'aid_2026' ? '2 2' : undefined}
                  />
                ) : st === 'sar_aircraft' ? (
                  <g transform={`rotate(${rot})`}>
                    <polygon
                      points="0,-9 7,6 0,2 -7,6"
                      fill={item.color}
                      stroke="#ffffff"
                      strokeWidth={1}
                    />
                  </g>
                ) : item.orientationDeg !== null ? (
                  /* Directional vessel triangle using True Heading (or COG if moving) */
                  <g transform={`rotate(${rot})`}>
                    <polygon
                      points="0,-9 5.5,7 0,4.5 -5.5,7"
                      fill={item.color}
                      stroke="#04080e"
                      strokeWidth={1.1}
                    />
                  </g>
                ) : (
                  <circle
                    r={6}
                    fill={item.color}
                    stroke="#04080e"
                    strokeWidth={1.2}
                  />
                )}

                {showLabels && (
                  <text
                    x={10}
                    y={3}
                    fill={isSel ? '#ffffff' : item.stale ? '#ff9a2e' : '#d8e1ea'}
                    fontSize="10"
                    fontFamily="monospace"
                    fontWeight={isSel ? 'bold' : 'normal'}
                  >
                    {item.label.slice(0, 18)}
                    {item.stale ? ' [STALE]' : ''}
                  </text>
                )}
              </g>
            );
          })}
        </svg>

        {/* Top-left Status Overlays (mirroring ais_dashboard.cpp:177-182) */}
        <div className="pointer-events-none absolute top-2 left-2 flex flex-col gap-1 font-mono text-[10px]">
          {isSimulatedData && (
            <div className="border border-[#ff9a2e]/70 bg-[#1a1106]/90 px-2 py-0.5 font-semibold text-[#ff9a2e]">
              SIMULATED PREVIEW / EXAMPLE VESSELS — NOT LIVE RF
            </div>
          )}
          {autoCenter.origin === 'ais_target' && (
            <div className="border border-[#ff9a2e]/60 bg-black px-2 py-0.5 text-[#ff9a2e]">
              AIS TARGET CENTER / RECEIVER POSITION UNKNOWN
            </div>
          )}
          {tilesFailing && (
            <div className="inline-flex items-center gap-1 border border-[#ff9a2e]/60 bg-[#1a1106]/90 px-2 py-0.5 text-[#ff9a2e]">
              <WifiOff className="h-3 w-3" />
              ONLINE TILES UNAVAILABLE — OFFLINE VECTOR + RANGE RING FALLBACK
            </div>
          )}
        </div>

        {/* Empty / No valid position overlay */}
        {!hasValidCenter && (
          <div className="pointer-events-none absolute inset-0 flex flex-col items-center justify-center bg-[#04080e]/85 p-4 text-center font-mono">
            <div className="text-sm font-bold text-[#ff9a2e]">
              NO VALID RECEIVER OR AIS TARGET POSITION
            </div>
            <div className="mt-1.5 max-w-md text-xs text-[#9c9e9c]">
              Set a manual receiver location or wait for a valid AIS position report to center the
              maritime map. Synthetic coordinates are never fabricated in hardware mode.
            </div>
            <div className="pointer-events-auto mt-3 flex flex-wrap justify-center gap-2">
              <button
                type="button"
                onClick={onOpenLocationEdit}
                className="min-h-[36px] border border-[#2ee8ff] bg-[#081a24] px-3 text-xs font-semibold text-[#2ee8ff] hover:bg-[#0d2735]"
              >
                SET MANUAL LOCATION
              </button>
              <button
                type="button"
                disabled={geoBusy}
                onClick={onRequestBrowserGeolocation}
                className="min-h-[36px] border border-[#00bfff]/55 bg-black px-3 text-xs font-semibold text-[#6bff42] hover:border-[#6bff42]"
              >
                USE BROWSER GPS
              </button>
            </div>
          </div>
        )}

        {/* Bottom-right Map Legend & Attribution Strip */}
        <div className="pointer-events-none absolute right-2 bottom-2 left-2 flex flex-wrap items-center justify-between gap-2 bg-[#04080e]/85 px-2 py-1 font-mono text-[10px] text-[#9c9e9c]">
          <div className="flex flex-wrap items-center gap-x-3 gap-y-0.5">
            <span className="text-[#6bff42]">▲ VESSEL</span>
            <span className="text-[#2ee8ff]">◆ PHYS AtoN</span>
            <span className="text-[#ff9a2e]">◇ VIRT / 2026 AtoN</span>
            <span className="text-[#009eff]">■ BASE</span>
            <span className="text-[#ff3b30]">▲ SAR</span>
          </div>
          <div className="truncate">
            {onlineTilesActive && !tilesFailing
              ? `${attributionText} · Z${zoom}`
              : `Offline Natural Earth coastlines · Z${zoom}`}
          </div>
        </div>
      </div>
    </div>
  );
};
