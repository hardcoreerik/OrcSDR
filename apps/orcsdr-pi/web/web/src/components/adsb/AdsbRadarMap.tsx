import React, { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import {
  Crosshair,
  Globe,
  Layers,
  LocateFixed,
  MapPin,
  Search,
  Settings2,
  WifiOff,
  X,
} from 'lucide-react';
import { fetchPreviewFt8World } from '../../services/api';
import type { AdsbAircraft, AdsbRangeNm, Ft8WorldDataPayload } from '../../types/orcsdr';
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
  type AdsbBrowserFilter,
  type ReceiverLocationState,
  type TileProviderId,
  type TrailPoint,
} from '../../utils/adsbGeoMap';

export interface OnlineMapConfig {
  enabled: boolean;
  providerId: TileProviderId;
  customUrl: string;
  customAttribution: string;
}

interface AdsbRadarMapProps {
  location: ReceiverLocationState;
  rangeNm: AdsbRangeNm;
  labelsEnabled: boolean;
  offlineMapInstalled: boolean;
  isSimulatedData: boolean;
  aircraft: AdsbAircraft[];
  trails: Map<number, TrailPoint[]>;
  selectedIcao: number;
  filter: AdsbBrowserFilter;
  onFilterChange: (next: AdsbBrowserFilter) => void;
  disabled?: boolean;
  onSelectAircraft: (icao: number) => void;
  onZoomIn: () => void;
  onZoomOut: () => void;
  onOpenLocationEdit: () => void;
  onRequestBrowserGeolocation: () => void;
  geoBusy?: boolean;
  geoError?: string | null;
}

const STORAGE_KEY = 'orcsdr_adsb_online_map_v1';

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

export const AdsbRadarMap: React.FC<AdsbRadarMapProps> = ({
  location,
  rangeNm,
  labelsEnabled,
  offlineMapInstalled,
  isSimulatedData,
  aircraft,
  trails,
  selectedIcao,
  filter,
  onFilterChange,
  disabled = false,
  onSelectAircraft,
  onZoomIn,
  onZoomOut,
  onOpenLocationEdit,
  onRequestBrowserGeolocation,
  geoBusy = false,
  geoError = null,
}) => {
  const containerRef = useRef<HTMLDivElement | null>(null);
  const [viewport, setViewport] = useState({ width: 640, height: 420 });
  const [worldData, setWorldData] = useState<Ft8WorldDataPayload | null>(null);

  // Explicit opt-in online map settings
  const [mapConfig, setMapConfig] = useState<OnlineMapConfig>(loadSavedMapConfig);
  const [showMapPanel, setShowMapPanel] = useState(false);
  const [customUrlDraft, setCustomUrlDraft] = useState(mapConfig.customUrl);
  const [customAttrDraft, setCustomAttrDraft] = useState(mapConfig.customAttribution);
  const [customUrlError, setCustomUrlError] = useState<string | null>(null);
  const [trailsEnabled, setTrailsEnabled] = useState(true);

  // Camera state (browser-side pan/zoom offloaded from device)
  const [cameraLat, setCameraLat] = useState<number>(location.configured ? location.latitude : 39.5);
  const [cameraLon, setCameraLon] = useState<number>(location.configured ? location.longitude : -98.35);
  const [zoom, setZoom] = useState<number>(() =>
    location.configured ? zoomForRangeNm(rangeNm, location.latitude, 420) : 4,
  );
  const [pannedAway, setPannedAway] = useState(false);

  // Tile load health tracking
  const [tileStatus, setTileStatus] = useState<Record<string, 'ok' | 'err'>>({});
  const [browserOnline, setBrowserOnline] = useState<boolean>(
    typeof navigator !== 'undefined' ? navigator.onLine : true,
  );
  const [pageHidden, setPageHidden] = useState<boolean>(
    typeof document !== 'undefined' ? document.hidden : false,
  );

  // Drag-to-pan state
  const dragRef = useRef<{
    active: boolean;
    pointerId: number;
    startX: number;
    startY: number;
    startWorldX: number;
    startWorldY: number;
  } | null>(null);

  // Persist online map config locally
  useEffect(() => {
    try {
      window.localStorage.setItem(STORAGE_KEY, JSON.stringify(mapConfig));
    } catch {
      // Ignore storage quota errors
    }
  }, [mapConfig]);

  // Monitor viewport size
  useEffect(() => {
    const el = containerRef.current;
    if (!el) return;
    const measure = () => {
      const rect = el.getBoundingClientRect();
      if (rect.width > 80 && rect.height > 80) {
        setViewport({ width: Math.round(rect.width), height: Math.round(rect.height) });
      }
    };
    measure();
    const ro = new ResizeObserver(measure);
    ro.observe(el);
    return () => ro.disconnect();
  }, []);

  // Monitor online/offline and visibility state to pause remote tile work when hidden/offline
  useEffect(() => {
    const onOnline = () => {
      setBrowserOnline(true);
      setTileStatus({});
    };
    const onOffline = () => setBrowserOnline(false);
    const onVis = () => setPageHidden(document.hidden);
    window.addEventListener('online', onOnline);
    window.addEventListener('offline', onOffline);
    document.addEventListener('visibilitychange', onVis);
    return () => {
      window.removeEventListener('online', onOnline);
      window.removeEventListener('offline', onOffline);
      document.removeEventListener('visibilitychange', onVis);
    };
  }, []);

  // Load bundled coarse Natural Earth offline coastlines for graceful offline fallback
  useEffect(() => {
    let alive = true;
    fetchPreviewFt8World()
      .then((data) => {
        if (alive) setWorldData(data);
      })
      .catch(() => {
        // Optional coastline fallback; grid & rings remain fully functional
      });
    return () => {
      alive = false;
    };
  }, []);

  // Re-center automatically when receiver location changes (unless user intentionally panned)
  useEffect(() => {
    if (location.configured && !pannedAway) {
      setCameraLat(location.latitude);
      setCameraLon(location.longitude);
    }
  }, [location.configured, location.latitude, location.longitude, pannedAway]);

  // Sync zoom when radar rangeNm changes via device/simulator button
  useEffect(() => {
    if (location.configured) {
      const minDim = Math.min(viewport.width, viewport.height);
      setZoom(zoomForRangeNm(rangeNm, location.latitude, minDim));
    }
  }, [rangeNm, location.configured, location.latitude, viewport.width, viewport.height]);

  const activeProvider = useMemo(() => {
    const base =
      BUILTIN_TILE_PROVIDERS.find((p) => p.id === mapConfig.providerId) ?? BUILTIN_TILE_PROVIDERS[0];
    if (base.id === 'custom') {
      return {
        ...base,
        urlTemplate: mapConfig.customUrl,
        attribution: mapConfig.customAttribution || 'Custom tile provider',
      };
    }
    return base;
  }, [mapConfig]);

  const activeTemplateValid = useMemo(
    () => validateTileUrlTemplate(activeProvider.urlTemplate).valid,
    [activeProvider.urlTemplate],
  );

  // Reset tile health table when provider changes
  useEffect(() => {
    setTileStatus({});
  }, [activeProvider.id, activeProvider.urlTemplate]);

  const shouldFetchTiles =
    mapConfig.enabled && browserOnline && !pageHidden && activeTemplateValid;

  const visibleTiles = useMemo(() => {
    if (!shouldFetchTiles) return [];
    return computeVisibleTiles(cameraLat, cameraLon, zoom, viewport.width, viewport.height);
  }, [shouldFetchTiles, cameraLat, cameraLon, zoom, viewport.width, viewport.height]);

  const tileHealth = useMemo(() => {
    let ok = 0;
    let err = 0;
    for (const t of visibleTiles) {
      const st = tileStatus[`${activeProvider.urlTemplate}|${t.key}`];
      if (st === 'ok') ok += 1;
      else if (st === 'err') err += 1;
    }
    return {
      total: visibleTiles.length,
      ok,
      err,
      allFailed: visibleTiles.length > 0 && ok === 0 && err >= visibleTiles.length,
    };
  }, [visibleTiles, tileStatus, activeProvider.urlTemplate]);

  // Project Natural Earth offline coastline segments using the exact same Web Mercator camera
  const coastlinePaths = useMemo(() => {
    if (!worldData) return [];
    const margin = 120;
    const paths: Array<{ d: string; kind: number }> = [];
    for (const seg of worldData.segments) {
      const pts = seg.points;
      if (pts.length < 4) continue;
      let anyInBounds = false;
      const projected: Array<{ x: number; y: number }> = [];
      for (let i = 0; i < pts.length; i += 2) {
        const p = projectLatLonToScreen(
          pts[i + 1],
          pts[i],
          cameraLat,
          cameraLon,
          zoom,
          viewport.width,
          viewport.height,
        );
        projected.push(p);
        if (
          p.x >= -margin &&
          p.x <= viewport.width + margin &&
          p.y >= -margin &&
          p.y <= viewport.height + margin
        ) {
          anyInBounds = true;
        }
      }
      if (!anyInBounds) continue;
      const d = projected
        .map((p, idx) => `${idx === 0 ? 'M' : 'L'}${p.x.toFixed(1)},${p.y.toFixed(1)}`)
        .join(' ');
      paths.push({ d, kind: seg.kind });
    }
    return paths;
  }, [worldData, cameraLat, cameraLon, zoom, viewport.width, viewport.height]);

  // Receiver screen coordinates
  const rxScreen = useMemo(() => {
    if (!location.configured) return null;
    return projectLatLonToScreen(
      location.latitude,
      location.longitude,
      cameraLat,
      cameraLon,
      zoom,
      viewport.width,
      viewport.height,
    );
  }, [location, cameraLat, cameraLon, zoom, viewport.width, viewport.height]);

  // Pointer drag-to-pan handlers
  const handlePointerDown = useCallback(
    (e: React.PointerEvent<HTMLDivElement>) => {
      if ((e.target as HTMLElement).closest('button, input, select')) return;
      const w = latLonToWorldPixel(cameraLat, cameraLon, zoom);
      dragRef.current = {
        active: true,
        pointerId: e.pointerId,
        startX: e.clientX,
        startY: e.clientY,
        startWorldX: w.x,
        startWorldY: w.y,
      };
      e.currentTarget.setPointerCapture(e.pointerId);
    },
    [cameraLat, cameraLon, zoom],
  );

  const handlePointerMove = useCallback(
    (e: React.PointerEvent<HTMLDivElement>) => {
      const drag = dragRef.current;
      if (!drag || !drag.active) return;
      const dx = e.clientX - drag.startX;
      const dy = e.clientY - drag.startY;
      if (Math.abs(dx) > 3 || Math.abs(dy) > 3) {
        setPannedAway(true);
      }
      const next = worldPixelToLatLon(drag.startWorldX - dx, drag.startWorldY - dy, zoom);
      setCameraLat(clampLat(next.lat));
      setCameraLon(normalizeLon(next.lon));
    },
    [zoom],
  );

  const handlePointerUp = useCallback((e: React.PointerEvent<HTMLDivElement>) => {
    if (dragRef.current?.active) {
      dragRef.current = null;
      if (e.currentTarget.hasPointerCapture(e.pointerId)) {
        e.currentTarget.releasePointerCapture(e.pointerId);
      }
    }
  }, []);

  const handleWheel = useCallback(
    (e: React.WheelEvent<HTMLDivElement>) => {
      e.preventDefault();
      const delta = e.deltaY < 0 ? 1 : -1;
      setZoom((prev) => clampZoom(prev + delta, activeProvider.maxZoom));
    },
    [activeProvider.maxZoom],
  );

  const handleRecenter = () => {
    if (!location.configured) return;
    setCameraLat(location.latitude);
    setCameraLon(location.longitude);
    setZoom(zoomForRangeNm(rangeNm, location.latitude, Math.min(viewport.width, viewport.height)));
    setPannedAway(false);
  };

  const handleEnableOnline = () => {
    if (mapConfig.providerId === 'custom') {
      const check = validateTileUrlTemplate(customUrlDraft);
      if (!check.valid) {
        setCustomUrlError(check.reason ?? 'Invalid URL template');
        return;
      }
      setCustomUrlError(null);
      setMapConfig((prev) => ({
        ...prev,
        enabled: true,
        customUrl: customUrlDraft.trim(),
        customAttribution: customAttrDraft.trim() || 'Custom tile provider',
      }));
    } else {
      setMapConfig((prev) => ({ ...prev, enabled: true }));
    }
    setShowMapPanel(false);
  };

  const handleSaveCustomTemplate = () => {
    const check = validateTileUrlTemplate(customUrlDraft);
    if (!check.valid) {
      setCustomUrlError(check.reason ?? 'Invalid URL template');
      return;
    }
    setCustomUrlError(null);
    setMapConfig((prev) => ({
      ...prev,
      providerId: 'custom',
      customUrl: customUrlDraft.trim(),
      customAttribution: customAttrDraft.trim() || 'Custom tile provider',
    }));
  };

  const showOfflineTileBanner =
    mapConfig.enabled && (!browserOnline || tileHealth.allFailed || !activeTemplateValid);

  const canZoomIn = zoom < activeProvider.maxZoom;
  const canZoomOut = zoom > MIN_ZOOM;

  return (
    <div className="relative flex flex-col border border-[#00bfff]/55 bg-[#04080d]">
      {/* Top Bar: Mode, Location Source, Online Map Toggle, Trails */}
      <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#00bfff]/55 bg-black px-3 py-2">
        <div className="flex flex-wrap items-center gap-2 font-mono">
          <span className="text-xs font-semibold tracking-wider text-white">LIVE TRAFFIC</span>
          <span
            className={`border px-1.5 py-0.5 text-[10px] font-bold tracking-wider ${
              isSimulatedData
                ? 'border-[#ff9a2e]/70 bg-[#ff9a2e]/10 text-[#ff9a2e]'
                : 'border-[#00bfff]/55 bg-black text-[#9c9e9c]'
            }`}
          >
            {isSimulatedData ? 'SYNTHETIC PREVIEW TRAFFIC' : 'DEVICE FEED (NO /api/adsb)'}
          </span>
        </div>

        <div className="flex flex-wrap items-center gap-1.5 font-mono text-[11px]">
          <button
            type="button"
            onClick={() => setTrailsEnabled((v) => !v)}
            className={`min-h-[30px] border px-2 font-semibold transition-colors ${
              trailsEnabled
                ? 'border-[#009eff]/70 bg-[#081d2e] text-[#009eff]'
                : 'border-[#00bfff]/55 bg-black text-[#9c9e9c] hover:text-white'
            }`}
          >
            TRAILS {trailsEnabled ? 'ON' : 'OFF'}
          </button>

          <button
            type="button"
            onClick={() => setShowMapPanel((v) => !v)}
            className={`inline-flex min-h-[30px] items-center gap-1.5 border px-2.5 font-semibold transition-colors ${
              mapConfig.enabled
                ? showOfflineTileBanner
                  ? 'border-[#ff9a2e] bg-[#2a1906] text-[#ff9a2e]'
                  : 'border-[#6bff42]/70 bg-[#0b4416] text-[#6bff42]'
                : 'border-[#00bfff]/55 bg-black text-[#d6e4ec] hover:border-[#009eff] hover:text-[#009eff]'
            }`}
          >
            <Globe className="h-3.5 w-3.5" />
            <span>
              {mapConfig.enabled
                ? showOfflineTileBanner
                  ? 'ONLINE MAP (OFFLINE FALLBACK)'
                  : 'ONLINE MAP ON'
                : 'ONLINE MAP OFF'}
            </span>
          </button>
        </div>
      </div>

      {/* Location Source & Browser Filter Sub-Strip */}
      <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#18232e] bg-[#060b10] px-3 py-1.5 font-mono text-[11px]">
        <div className="flex flex-wrap items-center gap-2">
          <MapPin className="h-3.5 w-3.5 text-[#009eff]" />
          {location.configured ? (
            <>
              <span className="text-white orc-tabular">
                {location.latitude.toFixed(4)}°, {location.longitude.toFixed(4)}°
              </span>
              <span className="border border-[#00bfff]/55 bg-black px-1.5 py-0.5 text-[10px] text-[#009eff]">
                {formatLocationSourceLabel(location.source)}
              </span>
              {location.accuracyMeters ? (
                <span className="text-[10px] text-[#9c9e9c]">
                  ±{Math.round(location.accuracyMeters)}m
                </span>
              ) : null}
            </>
          ) : (
            <span className="font-semibold text-[#ff9a2e]">RECEIVER LOCATION NOT SET</span>
          )}
          <button
            type="button"
            onClick={onOpenLocationEdit}
            className="text-[10px] text-[#9c9e9c] underline hover:text-white"
          >
            Edit Manual
          </button>
          <button
            type="button"
            disabled={geoBusy}
            onClick={onRequestBrowserGeolocation}
            className="inline-flex items-center gap-1 text-[10px] text-[#009eff] underline hover:text-white disabled:opacity-50"
            title="Uses your browser's geolocation API only on click; labeled as browser location, not receiver hardware GPS"
          >
            <LocateFixed className="h-3 w-3" />
            {geoBusy ? 'Locating…' : 'Use Browser Location'}
          </button>
        </div>

        {/* Browser-side aircraft filter (zero device load) */}
        <div className="flex flex-wrap items-center gap-1.5">
          <div className="relative">
            <Search className="pointer-events-none absolute left-2 top-1/2 h-3 w-3 -translate-y-1/2 text-[#7c96aa]" />
            <input
              type="text"
              value={filter.query}
              onChange={(e) => onFilterChange({ ...filter, query: e.target.value })}
              placeholder="Filter traffic..."
              aria-label="Filter ADS-B traffic"
              className="w-32 border border-[#00bfff]/55 bg-black py-1 pl-6 pr-5 font-mono text-[11px] text-white placeholder-[#5c6d77] focus:border-[#009eff] focus:outline-none sm:w-40"
            />
            {filter.query && (
              <button
                type="button"
                onClick={() => onFilterChange({ ...filter, query: '' })}
                aria-label="Clear traffic filter"
                className="absolute right-1.5 top-1/2 -translate-y-1/2 text-[#9c9e9c] hover:text-white"
              >
                <X className="h-3 w-3" />
              </button>
            )}
          </div>
          <button
            type="button"
            onClick={() => onFilterChange({ ...filter, hideStale: !filter.hideStale })}
            className={`border px-2 py-1 text-[10px] font-semibold ${
              filter.hideStale
                ? 'border-[#ff9a2e] bg-[#2a1906] text-[#ff9a2e]'
                : 'border-[#00bfff]/55 bg-black text-[#9c9e9c] hover:text-white'
            }`}
          >
            {filter.hideStale ? 'STALE HIDDEN' : 'SHOW STALE'}
          </button>
        </div>
      </div>

      {geoError && (
        <div className="border-b border-[#ff9a2e]/50 bg-[#2a1906] px-3 py-1.5 font-mono text-[11px] text-[#ffd199]">
          Browser geolocation unavailable: {geoError}
        </div>
      )}

      {/* Online Map Opt-In & Provider Configuration Panel */}
      {showMapPanel && (
        <div className="border-b border-[#009eff]/50 bg-[#07131e] p-3 font-mono text-xs">
          <div className="flex items-start justify-between gap-2">
            <div className="flex items-center gap-2 font-bold text-[#009eff]">
              <Settings2 className="h-4 w-4 shrink-0" />
              <span>GEOGRAPHIC BASEMAP &amp; ONLINE TILE SETTINGS (BROWSER-DIRECT)</span>
            </div>
            <button
              type="button"
              onClick={() => setShowMapPanel(false)}
              className="text-[#9c9e9c] hover:text-white"
              aria-label="Close map settings"
            >
              <X className="h-4 w-4" />
            </button>
          </div>

          <p className="mt-2 text-[11px] leading-relaxed text-[#cfe0ec]">
            <strong className="text-[#ff9a2e]">Privacy &amp; Network Notice:</strong> When Online Map is enabled,
            your browser fetches slippy map tiles directly from the chosen provider (the ESP32-P4 never proxies or
            renders remote tiles). Fetching remote tiles reveals your approximate viewed map area and client IP
            address to the tile provider. Requires browser internet access; a direct-device access point without
            internet falls back automatically to the offline coastline vector + radar grid.
          </p>

          <div className="mt-2.5 grid grid-cols-1 gap-2 sm:grid-cols-3">
            {BUILTIN_TILE_PROVIDERS.map((prov) => {
              const selected = mapConfig.providerId === prov.id;
              return (
                <button
                  key={prov.id}
                  type="button"
                  onClick={() => {
                    setCustomUrlError(null);
                    setMapConfig((prev) => ({ ...prev, providerId: prov.id }));
                  }}
                  className={`border p-2 text-left transition-colors ${
                    selected
                      ? 'border-[#009eff] bg-[#0a2334] text-white'
                      : 'border-[#00bfff]/55 bg-black/60 text-[#9c9e9c] hover:border-[#009eff]/60'
                  }`}
                >
                  <div className="text-[11px] font-bold text-white">{prov.name}</div>
                  <div className="mt-1 text-[10px] leading-snug text-[#9c9e9c]">{prov.policyNote}</div>
                </button>
              );
            })}
          </div>

          {mapConfig.providerId === 'custom' && (
            <div className="mt-2.5 grid grid-cols-1 gap-2 sm:grid-cols-2">
              <div>
                <label className="mb-1 block text-[10px] text-[#9c9e9c]" htmlFor="adsb-custom-tile-url">
                  XYZ TILE URL TEMPLATE (NO EMBEDDED SECRETS IN SHARED BUILDS)
                </label>
                <input
                  id="adsb-custom-tile-url"
                  type="text"
                  value={customUrlDraft}
                  onChange={(e) => setCustomUrlDraft(e.target.value)}
                  placeholder="https://tiles.example.local/{z}/{x}/{y}.png"
                  className="w-full border border-[#00bfff]/55 bg-black px-2.5 py-1.5 text-xs text-white placeholder-[#5c6d77] focus:border-[#009eff] focus:outline-none"
                />
              </div>
              <div>
                <label className="mb-1 block text-[10px] text-[#9c9e9c]" htmlFor="adsb-custom-tile-attr">
                  REQUIRED PROVIDER ATTRIBUTION
                </label>
                <div className="flex gap-1.5">
                  <input
                    id="adsb-custom-tile-attr"
                    type="text"
                    value={customAttrDraft}
                    onChange={(e) => setCustomAttrDraft(e.target.value)}
                    placeholder="© OpenStreetMap contributors"
                    className="flex-1 border border-[#00bfff]/55 bg-black px-2.5 py-1.5 text-xs text-white placeholder-[#5c6d77] focus:border-[#009eff] focus:outline-none"
                  />
                  <button
                    type="button"
                    onClick={handleSaveCustomTemplate}
                    className="border border-[#009eff] bg-[#081d2e] px-2.5 text-[11px] font-bold text-[#009eff]"
                  >
                    SAVE
                  </button>
                </div>
              </div>
              {customUrlError && (
                <p className="text-[11px] text-[#ff5a5a] sm:col-span-2">{customUrlError}</p>
              )}
            </div>
          )}

          <div className="mt-3 flex flex-wrap items-center justify-between gap-2 border-t border-[#1c3347] pt-2.5">
            <span className="text-[10px] text-[#9c9e9c]">
              Active attribution: <span className="text-white">{activeProvider.attribution}</span>
            </span>
            <div className="flex items-center gap-2">
              {mapConfig.enabled ? (
                <button
                  type="button"
                  onClick={() => setMapConfig((prev) => ({ ...prev, enabled: false }))}
                  className="min-h-[34px] border border-[#ff9a2e] bg-[#2a1906] px-3 text-[11px] font-bold text-[#ff9a2e] hover:bg-[#3b2208]"
                >
                  DISABLE ONLINE MAP (OFFLINE ONLY)
                </button>
              ) : (
                <button
                  type="button"
                  onClick={handleEnableOnline}
                  className="min-h-[34px] border border-[#6bff42] bg-[#0b4416] px-3 text-[11px] font-bold text-[#6bff42] hover:bg-[#13381f]"
                >
                  ENABLE ONLINE MAP (FETCH BROWSER TILES)
                </button>
              )}
            </div>
          </div>
        </div>
      )}

      {/* Offline / Tile Failure Banner (Never pretends remote basemap is offline) */}
      {showOfflineTileBanner && (
        <div className="flex items-center justify-between gap-2 border-b border-[#ff9a2e]/50 bg-[#2a1906] px-3 py-1.5 font-mono text-[11px] text-[#ffd199]">
          <div className="flex items-center gap-1.5">
            <WifiOff className="h-3.5 w-3.5 shrink-0 text-[#ff9a2e]" />
            <span>
              ONLINE TILES UNAVAILABLE ({!browserOnline ? 'BROWSER OFFLINE' : !activeTemplateValid ? 'INVALID CUSTOM URL' : 'TILE FETCH FAILED / BLOCKED'}) — SHOWING OFFLINE VECTOR + RADAR GRID FALLBACK
            </span>
          </div>
          <button
            type="button"
            onClick={() => setTileStatus({})}
            className="shrink-0 border border-[#ff9a2e]/60 px-2 py-0.5 text-[10px] text-[#ff9a2e] hover:bg-[#ff9a2e]/20"
          >
            RETRY
          </button>
        </div>
      )}

      {/* Interactive Geographic Map + Radar Viewport */}
      <div
        ref={containerRef}
        onPointerDown={handlePointerDown}
        onPointerMove={handlePointerMove}
        onPointerUp={handlePointerUp}
        onPointerCancel={handlePointerUp}
        onWheel={handleWheel}
        className="relative aspect-[16/10] min-h-[290px] w-full cursor-grab overflow-hidden bg-[#04090f] active:cursor-grabbing sm:min-h-[360px]"
      >
        {/* Layer 1: Browser-Direct Remote Slippy Tiles (strictly opt-in) */}
        {shouldFetchTiles && (
          <div className="pointer-events-none absolute inset-0 overflow-hidden" aria-hidden="true">
            {visibleTiles.map((tile) => {
              const url = buildTileUrl(activeProvider.urlTemplate, tile.z, tile.x, tile.y);
              const statusKey = `${activeProvider.urlTemplate}|${tile.key}`;
              const failed = tileStatus[statusKey] === 'err';
              if (failed) return null;
              return (
                <img
                  key={statusKey}
                  src={url}
                  alt=""
                  width={TILE_SIZE}
                  height={TILE_SIZE}
                  referrerPolicy="no-referrer"
                  decoding="async"
                  draggable={false}
                  onLoad={() =>
                    setTileStatus((prev) =>
                      prev[statusKey] === 'ok' ? prev : { ...prev, [statusKey]: 'ok' },
                    )
                  }
                  onError={() =>
                    setTileStatus((prev) =>
                      prev[statusKey] === 'err' ? prev : { ...prev, [statusKey]: 'err' },
                    )
                  }
                  style={{
                    position: 'absolute',
                    left: `${Math.round(tile.screenX)}px`,
                    top: `${Math.round(tile.screenY)}px`,
                    width: `${TILE_SIZE}px`,
                    height: `${TILE_SIZE}px`,
                    opacity: activeProvider.id === 'osm_standard' ? 0.55 : 0.82,
                    filter:
                      activeProvider.id === 'osm_standard'
                        ? 'invert(92%) hue-rotate(180deg) brightness(0.85) contrast(1.05)'
                        : undefined,
                  }}
                />
              );
            })}
          </div>
        )}

        {/* Layer 2: Offline Vector Coastlines + Mercator Range Rings + Trails + Aircraft SVG */}
        <svg
          width={viewport.width}
          height={viewport.height}
          viewBox={`0 0 ${viewport.width} ${viewport.height}`}
          className="relative z-10 h-full w-full select-none"
          role="img"
          aria-label={`ADS-B geographic radar map at zoom ${zoom}, range ${rangeNm} nautical miles`}
        >
          {/* Offline radar grid (subtle when online tiles loaded, crisp when offline) */}
          <defs>
            <pattern id="adsbGeoGrid" width="44" height="44" patternUnits="userSpaceOnUse">
              <path
                d="M 44 0 L 0 0 0 44"
                fill="none"
                stroke={tileHealth.ok > 0 ? 'rgba(41,199,255,0.08)' : '#0f2133'}
                strokeWidth="0.8"
              />
            </pattern>
          </defs>
          <rect x="0" y="0" width={viewport.width} height={viewport.height} fill="url(#adsbGeoGrid)" />

          {/* Natural Earth Offline Vector Coastlines (always available fallback) */}
          {coastlinePaths.map((seg, idx) => (
            <path
              key={idx}
              d={seg.d}
              fill="none"
              stroke={
                tileHealth.ok > 0
                  ? 'rgba(41, 199, 255, 0.22)'
                  : offlineMapInstalled
                    ? seg.kind === 0
                      ? '#2570a4'
                      : '#173e5c'
                    : seg.kind === 0
                      ? '#1f537a'
                      : '#13314a'
              }
              strokeWidth={tileHealth.ok > 0 ? 0.8 : 1.3}
            />
          ))}

          {/* Receiver-centered crosshair & true Mercator range rings */}
          {rxScreen && location.configured && (
            <g>
              <line
                x1={rxScreen.x}
                y1="0"
                x2={rxScreen.x}
                y2={viewport.height}
                stroke="rgba(41,199,255,0.22)"
                strokeWidth="1"
              />
              <line
                x1="0"
                y1={rxScreen.y}
                x2={viewport.width}
                y2={rxScreen.y}
                stroke="rgba(41,199,255,0.22)"
                strokeWidth="1"
              />

              {[0.25, 0.5, 0.75, 1].map((frac) => {
                const ringNm = Math.round(rangeNm * frac * 10) / 10;
                const rPx = nmToPixels(ringNm, location.latitude, zoom);
                if (rPx < 8 || rPx > Math.max(viewport.width, viewport.height) * 3) return null;
                return (
                  <g key={frac}>
                    <circle
                      cx={rxScreen.x}
                      cy={rxScreen.y}
                      r={rPx}
                      fill="none"
                      stroke={frac === 1 ? 'rgba(41,199,255,0.55)' : 'rgba(41,199,255,0.28)'}
                      strokeWidth={frac === 1 ? 1.25 : 0.9}
                      strokeDasharray={frac === 1 ? undefined : '4 4'}
                    />
                    <text
                      x={rxScreen.x + 5}
                      y={rxScreen.y - rPx + 12}
                      fill="#7fb6d4"
                      fontSize="9.5"
                      fontFamily="ui-monospace, SFMono-Regular, Menlo, monospace"
                    >
                      {ringNm} NM
                    </text>
                  </g>
                );
              })}

              {/* Receiver position marker */}
              <g transform={`translate(${rxScreen.x.toFixed(1)}, ${rxScreen.y.toFixed(1)})`}>
                <circle r="8" fill="#6bff42" fillOpacity="0.18" />
                <circle r="4" fill="#6bff42" stroke="#000000" strokeWidth="1.2" />
              </g>
            </g>
          )}

          {/* Browser-side bounded aircraft track history trails */}
          {trailsEnabled &&
            aircraft.map((ac) => {
              const pts = trails.get(ac.icao);
              if (!pts || pts.length < 2) return null;
              const isSelected = ac.icao === selectedIcao;
              const stroke = ac.stale
                ? 'rgba(255,154,46,0.55)'
                : isSelected
                  ? 'rgba(0,158,255,0.85)'
                  : 'rgba(107,255,66,0.55)';
              const d = pts
                .map((pt, idx) => {
                  const p = projectLatLonToScreen(
                    pt.lat,
                    pt.lon,
                    cameraLat,
                    cameraLon,
                    zoom,
                    viewport.width,
                    viewport.height,
                  );
                  return `${idx === 0 ? 'M' : 'L'}${p.x.toFixed(1)},${p.y.toFixed(1)}`;
                })
                .join(' ');
              return (
                <path
                  key={`trail-${ac.icao}`}
                  d={d}
                  fill="none"
                  stroke={stroke}
                  strokeWidth={isSelected ? 2 : 1.3}
                  strokeDasharray={ac.stale ? '3 3' : undefined}
                />
              );
            })}

          {/* Aircraft targets projected on Web Mercator camera */}
          {aircraft.map((ac) => {
            if (!ac.has_position) return null;
            const p = projectLatLonToScreen(
              ac.latitude,
              ac.longitude,
              cameraLat,
              cameraLon,
              zoom,
              viewport.width,
              viewport.height,
            );
            if (
              p.x < -20 ||
              p.x > viewport.width + 20 ||
              p.y < -20 ||
              p.y > viewport.height + 20
            ) {
              return null;
            }
            const isSelected = ac.icao === selectedIcao;
            const color = ac.stale ? '#ff9a2e' : isSelected ? '#009eff' : '#6bff42';
            const flLabel = ac.has_altitude ? `FL${Math.round(ac.altitude_ft / 100)}` : '';
            return (
              <g
                key={ac.icao}
                transform={`translate(${p.x.toFixed(1)}, ${p.y.toFixed(1)})`}
                onClick={() => onSelectAircraft(ac.icao)}
                className="cursor-pointer"
                role="button"
                tabIndex={0}
                aria-label={`Select aircraft ${ac.callsign}`}
                onKeyDown={(e) => {
                  if (e.key === 'Enter' || e.key === ' ') {
                    e.preventDefault();
                    onSelectAircraft(ac.icao);
                  }
                }}
              >
                <circle r="18" fill="transparent" />
                {isSelected && (
                  <circle
                    r="13"
                    fill="none"
                    stroke={color}
                    strokeWidth="1.3"
                    strokeDasharray="3 2"
                  />
                )}
                <g transform={`rotate(${ac.heading_deg})`}>
                  <path
                    d="M 0 -9 L 1.8 -3 L 9 1.5 L 9 3.5 L 1.8 1.4 L 1.4 6.5 L 4.2 8.2 L 4.2 9.6 L 0 8.5 L -4.2 9.6 L -4.2 8.2 L -1.4 6.5 L -1.8 1.4 L -9 3.5 L -9 1.5 L -1.8 -3 Z"
                    fill={color}
                    stroke="#000000"
                    strokeWidth="0.7"
                  />
                </g>

                {labelsEnabled && (
                  <g transform="translate(12, -4)">
                    <rect
                      x="-2"
                      y="-9"
                      width={Math.max(48, (ac.callsign.length + 1) * 6.5)}
                      height={flLabel ? 22 : 13}
                      fill="#04080d"
                      fillOpacity="0.86"
                      stroke={isSelected ? color : '#1c3347'}
                      strokeWidth="0.8"
                    />
                    <text
                      x="1"
                      y="0"
                      fill={color}
                      fontSize="9.5"
                      fontWeight="700"
                      fontFamily="ui-monospace, SFMono-Regular, Menlo, monospace"
                    >
                      {ac.callsign}
                    </text>
                    {flLabel && (
                      <text
                        x="1"
                        y="10"
                        fill="#b8cad6"
                        fontSize="8.5"
                        fontFamily="ui-monospace, SFMono-Regular, Menlo, monospace"
                      >
                        {flLabel}
                        {ac.stale ? ' STALE' : ''}
                      </text>
                    )}
                  </g>
                )}
              </g>
            );
          })}

          {/* North Arrow */}
          <g transform="translate(22, 24)">
            <path d="M 0 -10 L 5 5 L 0 1 L -5 5 Z" fill="#009eff" />
            <text
              x="0"
              y="18"
              textAnchor="middle"
              fill="#d6e4ec"
              fontSize="10"
              fontWeight="700"
              fontFamily="ui-monospace, SFMono-Regular, Menlo, monospace"
            >
              N
            </text>
          </g>
        </svg>

        {/* RECEIVER LOCATION NOT SET overlay */}
        {!location.configured && (
          <div className="absolute inset-0 z-20 flex flex-col items-center justify-center bg-black/65 p-4 text-center">
            <p className="font-mono text-sm font-semibold tracking-wider text-[#ff9a2e]">
              RECEIVER LOCATION NOT SET
            </p>
            <p className="mt-1 max-w-sm font-mono text-xs text-[#c3d3dc]">
              No verified receiver coordinate endpoint is available yet. Enter manual coordinates locally or click Use
              Browser Location to center the map and compute range/bearing.
            </p>
            <div className="mt-3 flex flex-wrap justify-center gap-2">
              <button
                type="button"
                onClick={onOpenLocationEdit}
                className="min-h-[42px] border border-[#009eff] bg-[#081d2e] px-4 font-mono text-xs font-semibold tracking-wider text-[#009eff] hover:bg-[#0e304d]"
              >
                SET MANUAL LOCATION
              </button>
              <button
                type="button"
                disabled={geoBusy}
                onClick={onRequestBrowserGeolocation}
                className="min-h-[42px] border border-[#00bfff]/55 bg-black px-4 font-mono text-xs font-semibold tracking-wider text-white hover:border-[#6bff42] hover:text-[#6bff42] disabled:opacity-50"
              >
                {geoBusy ? 'LOCATING…' : 'USE BROWSER LOCATION'}
              </button>
            </div>
          </div>
        )}

        {/* Floating Map Controls (Zoom In/Out, Re-center, Range Sync) */}
        <div className="absolute bottom-2.5 right-2.5 z-20 flex flex-col gap-1.5">
          {location.configured && (
            <button
              type="button"
              onClick={handleRecenter}
              aria-label="Re-center on receiver"
              title="Re-center on receiver location"
              className={`flex h-9 w-9 items-center justify-center border bg-black font-mono text-white hover:border-[#009eff] hover:text-[#009eff] ${
                pannedAway ? 'border-[#009eff] text-[#009eff]' : 'border-[#00bfff]/55'
              }`}
            >
              <Crosshair className="h-4 w-4" />
            </button>
          )}
          <button
            type="button"
            disabled={!canZoomIn}
            onClick={() => {
              setZoom((prev) => clampZoom(prev + 1, activeProvider.maxZoom));
              if (!disabled) onZoomIn();
            }}
            aria-label="Zoom map in"
            title="Zoom in"
            className="flex h-9 w-9 items-center justify-center border border-[#00bfff]/55 bg-black font-mono text-lg font-bold text-white hover:border-[#009eff] hover:text-[#009eff] disabled:cursor-not-allowed disabled:opacity-40"
          >
            +
          </button>
          <button
            type="button"
            disabled={!canZoomOut}
            onClick={() => {
              setZoom((prev) => clampZoom(prev - 1, activeProvider.maxZoom));
              if (!disabled) onZoomOut();
            }}
            aria-label="Zoom map out"
            title="Zoom out"
            className="flex h-9 w-9 items-center justify-center border border-[#00bfff]/55 bg-black font-mono text-lg font-bold text-white hover:border-[#009eff] hover:text-[#009eff] disabled:cursor-not-allowed disabled:opacity-40"
          >
            -
          </button>
        </div>

        {/* Bottom-left Attribution & Layer Status (required by tile provider policies) */}
        <div className="pointer-events-none absolute bottom-2 left-2.5 z-20 flex flex-wrap items-center gap-1.5 bg-black/80 px-2 py-0.5 font-mono text-[10px] text-[#c3d3dc]">
          <Layers className="h-3 w-3 text-[#009eff]" />
          <span>Z{zoom}</span>
          <span>·</span>
          {mapConfig.enabled && tileHealth.ok > 0 ? (
            <span>
              {activeProvider.name} · {activeProvider.attribution}
            </span>
          ) : mapConfig.enabled && showOfflineTileBanner ? (
            <span className="text-[#ff9a2e]">
              OFFLINE FALLBACK · NATURAL EARTH VECTOR + RADAR GRID
            </span>
          ) : (
            <span>
              OFFLINE VECTOR + RADAR GRID (ENABLE ONLINE MAP FOR REMOTE TILES)
            </span>
          )}
        </div>
      </div>
    </div>
  );
};
