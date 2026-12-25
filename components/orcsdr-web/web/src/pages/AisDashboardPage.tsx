import React, { useCallback, useEffect, useMemo, useState } from 'react';
import { Search } from 'lucide-react';
import { AisMaritimeMap, type AisRangeNm } from '../components/ais/AisMaritimeMap';
import { AdsbCoordinateKeypadModal } from '../components/adsb/AdsbCoordinateKeypadModal';
import type { AisCommandPayload } from '../services/api';
import type {
  AisDemoScenario,
  AisPreviewState,
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
} from '../types/orcsdr';
import type { ReceiverLocationState } from '../utils/adsbGeoMap';
import {
  AIS_CENTER_HZ,
  AIS_CH1_HZ,
  AIS_CH2_HZ,
  AIS_MESSAGE_TYPES,
  AIS_SPECTRUM_BINS,
  describeAisShipType,
  filterAndSortAisTargets,
  formatAisAge,
  formatAisIdentity,
  formatAisPosition,
  formatAisStationLabel,
  getAisMessageTypeSpec,
  getAisStationColor,
  getAisTargetKey,
  isAisTargetPositionStale,
  normalizeAisCog,
  normalizeAisCoordinate,
  normalizeAisHeading,
  normalizeAisSog,
  normalizeAisText,
  type AisBrowserFilter,
  type AisStationFilter,
  type AisTargetSortBy,
} from '../utils/aisProtocol';

type AisTabId = 'map' | 'targets' | 'messages' | 'protocol' | 'signal' | 'events' | 'setup';

const AIS_TABS: Array<{ id: AisTabId; label: string; subtitle: string }> = [
  { id: 'map', label: 'LIVE MAP', subtitle: 'Vessels, AtoN, stations / browser geographic map' },
  { id: 'targets', label: 'TARGETS', subtitle: 'Identity, movement, freshness, static/voyage data' },
  { id: 'messages', label: 'MESSAGES', subtitle: 'RF-valid and interpreted AIS packet journal' },
  { id: 'protocol', label: 'PROTOCOL', subtitle: 'All 28 ITU-R M.1371-6 message types' },
  { id: 'signal', label: 'SIGNAL', subtitle: 'Dual-channel 161.975 / 162.025 MHz IQ & CRC metrics' },
  { id: 'events', label: 'EVENTS', subtitle: 'Notable AIS traffic / not a safety-of-life system' },
  { id: 'setup', label: 'SETUP', subtitle: 'Receiver, channel status, output & firmware contract' },
];

const DEMO_SCENARIOS: Array<{ id: AisDemoScenario; label: string; hint: string }> = [
  { id: 'mixed', label: 'MIXED FLEET', hint: 'Class A/B, AtoN, Type 28, Base, SAR, stale & no-pos' },
  { id: 'events_and_spectrum', label: 'EVENTS + FFT', hint: 'Adds example events & measured channel traces' },
  { id: 'no_receiver_location', label: 'UNSET RX LOC', hint: 'Tests native AIS-target map centering fallback' },
  { id: 'empty', label: 'EMPTY', hint: 'Settled receiver with 0 decoded stations' },
  { id: 'tuning', label: 'TUNING', hint: 'Receiver settling on 162.000 MHz / 240 kS/s' },
  { id: 'disconnected', label: 'DISCONNECTED', hint: 'No RF link / cleared store' },
];

const LOCAL_LOC_STORAGE_KEY = 'orcsdr_ais_local_location_v1';

interface SavedLocalLocation {
  latitude: number;
  longitude: number;
  source: 'manual_local' | 'browser_geolocation';
}

function loadLocalLocation(): SavedLocalLocation | null {
  try {
    const raw = window.localStorage.getItem(LOCAL_LOC_STORAGE_KEY);
    if (!raw) return null;
    const parsed = JSON.parse(raw) as Partial<SavedLocalLocation>;
    if (
      typeof parsed.latitude === 'number' &&
      typeof parsed.longitude === 'number' &&
      Number.isFinite(parsed.latitude) &&
      Number.isFinite(parsed.longitude) &&
      parsed.latitude >= -90 &&
      parsed.latitude <= 90 &&
      parsed.longitude >= -180 &&
      parsed.longitude <= 180
    ) {
      return {
        latitude: parsed.latitude,
        longitude: parsed.longitude,
        source: parsed.source === 'browser_geolocation' ? 'browser_geolocation' : 'manual_local',
      };
    }
  } catch {
    // Ignore storage read failures
  }
  return null;
}

interface AisDashboardPageProps {
  status: FirmwareStatus | null;
  ais: AisPreviewState | null;
  connectionMode: ConnectionMode;
  stale: boolean;
  onNavigate: (id: DashboardId) => void;
  onPreviewAisAction: (action: string, payload?: AisCommandPayload) => Promise<void>;
}

const TARGETS_PER_PAGE = 8;
const MESSAGES_PER_PAGE = 8;
const PROTOCOL_PER_PAGE = 10;

export const AisDashboardPage: React.FC<AisDashboardPageProps> = ({
  status,
  ais,
  connectionMode,
  stale,
  onNavigate,
  onPreviewAisAction,
}) => {
  const [activeTab, setActiveTab] = useState<AisTabId>('map');
  const [rangeNm, setRangeNm] = useState<AisRangeNm>(25);
  const [selectedTargetKey, setSelectedTargetKey] = useState<string | null>(null);
  const [selectedMessageIdx, setSelectedMessageIdx] = useState<number>(0);
  const [selectedProtocolType, setSelectedProtocolType] = useState<number>(1);
  const [targetPage, setTargetPage] = useState(0);
  const [messagePage, setMessagePage] = useState(0);
  const [protocolPage, setProtocolPage] = useState(0);

  const [filter, setFilter] = useState<AisBrowserFilter>({
    query: '',
    stationGroup: 'all',
    hideStale: false,
    withPositionOnly: false,
    sortBy: 'recent',
  });

  // Local browser manual / geolocation receiver position (never sent as verified hardware telemetry)
  const [localLocation, setLocalLocation] = useState<SavedLocalLocation | null>(loadLocalLocation);
  const [keypadAxis, setKeypadAxis] = useState<'lat' | 'lon' | null>(null);
  const [geoBusy, setGeoBusy] = useState(false);
  const [geoError, setGeoError] = useState<string | null>(null);

  const isPreviewMode = connectionMode === 'simulated' && Boolean(ais?.simulated);
  const isHardwareOrUnverified = connectionMode === 'hardware';
  const isDisconnected = connectionMode === 'disconnected';

  // Strict source separation: NEVER show preview targets/messages outside verified simulated preview
  const liveTargets = useMemo(() => (isPreviewMode && ais ? ais.targets : []), [isPreviewMode, ais]);
  const liveMessages = useMemo(() => (isPreviewMode && ais ? ais.messages : []), [isPreviewMode, ais]);
  const liveEvents = useMemo(() => (isPreviewMode && ais ? ais.events : []), [isPreviewMode, ais]);

  const persistLocalLocation = useCallback((next: SavedLocalLocation | null) => {
    setLocalLocation(next);
    try {
      if (next) {
        window.localStorage.setItem(LOCAL_LOC_STORAGE_KEY, JSON.stringify(next));
      } else {
        window.localStorage.removeItem(LOCAL_LOC_STORAGE_KEY);
      }
    } catch {
      // Ignore private browsing failures
    }
  }, []);

  // Resolve honest receiver location: local manual/browser choice -> preview ref location (only in preview!) -> unset
  const resolvedLocation = useMemo<ReceiverLocationState>(() => {
    if (localLocation) {
      return {
        configured: true,
        latitude: localLocation.latitude,
        longitude: localLocation.longitude,
        source: localLocation.source,
        updatedAtMs: Date.now(),
      };
    }
    if (isPreviewMode && ais && ais.coordinates_valid) {
      const norm = normalizeAisCoordinate(ais.receiver_lat_e7, ais.receiver_lon_e7);
      if (norm.mapValid) {
        return {
          configured: true,
          latitude: norm.lat,
          longitude: norm.lon,
          source: 'simulated_preview',
          updatedAtMs: Date.now(),
        };
      }
    }
    return { configured: false, latitude: 0, longitude: 0, source: 'unset', updatedAtMs: null };
  }, [localLocation, isPreviewMode, ais]);

  const handleRequestBrowserGeolocation = useCallback(() => {
    setGeoError(null);
    if (typeof navigator === 'undefined' || !navigator.geolocation) {
      setGeoError('Browser Geolocation API is unavailable in this environment.');
      return;
    }
    setGeoBusy(true);
    navigator.geolocation.getCurrentPosition(
      (pos) => {
        setGeoBusy(false);
        persistLocalLocation({
          latitude: Number(pos.coords.latitude.toFixed(6)),
          longitude: Number(pos.coords.longitude.toFixed(6)),
          source: 'browser_geolocation',
        });
      },
      (err) => {
        setGeoBusy(false);
        setGeoError(`Geolocation declined or unavailable (${err.message || 'permission denied'}).`);
      },
      { enableHighAccuracy: false, timeout: 8000, maximumAge: 60_000 },
    );
  }, [persistLocalLocation]);

  const handleSaveCoordinate = useCallback(
    (axis: 'lat' | 'lon', value: number) => {
      const baseLat = resolvedLocation.configured ? resolvedLocation.latitude : 0;
      const baseLon = resolvedLocation.configured ? resolvedLocation.longitude : 0;
      const nextLat = axis === 'lat' ? value : baseLat;
      const nextLon = axis === 'lon' ? value : baseLon;
      persistLocalLocation({
        latitude: nextLat,
        longitude: nextLon,
        source: 'manual_local',
      });
      setKeypadAxis(null);
    },
    [resolvedLocation, persistLocalLocation],
  );

  // Filtered and sorted vessel list (computed in browser, bounded by kTargets=32)
  const filteredTargets = useMemo(
    () => filterAndSortAisTargets(liveTargets, filter),
    [liveTargets, filter],
  );

  // Clamp pagination when filtered list shrinks
  useEffect(() => {
    const maxPage = Math.max(0, Math.ceil(filteredTargets.length / TARGETS_PER_PAGE) - 1);
    if (targetPage > maxPage) setTargetPage(maxPage);
  }, [filteredTargets.length, targetPage]);

  useEffect(() => {
    const maxPage = Math.max(0, Math.ceil(liveMessages.length / MESSAGES_PER_PAGE) - 1);
    if (messagePage > maxPage) setMessagePage(maxPage);
    if (selectedMessageIdx >= liveMessages.length && liveMessages.length > 0) {
      setSelectedMessageIdx(0);
    }
  }, [liveMessages.length, messagePage, selectedMessageIdx]);

  // Selected target lookup: NEVER substitute another vessel if old selected target disappears (ais_dashboard.cpp:138)
  const selectedTarget = useMemo(() => {
    if (!selectedTargetKey) return null;
    return liveTargets.find((t) => getAisTargetKey(t) === selectedTargetKey) ?? null;
  }, [liveTargets, selectedTargetKey]);

  const selectedMessage = liveMessages[selectedMessageIdx] ?? null;

  const receiverStateText = useMemo(() => {
    if (isDisconnected) return 'LINK DISCONNECTED';
    if (isHardwareOrUnverified) return 'DEVICE TELEMETRY UNAVAILABLE (NO /api/ais)';
    if (!ais) return 'NO RECEIVER';
    if (ais.receiver === 'disconnected') return 'RECEIVER DISCONNECTED';
    if (ais.receiver === 'unavailable') return 'RECEIVER UNAVAILABLE';
    return ais.receiver_settled ? 'RECEIVING (162.000 MHz / 240 kS/s)' : 'TUNING / SETTLING';
  }, [isDisconnected, isHardwareOrUnverified, ais]);

  const activeTabMeta = AIS_TABS.find((t) => t.id === activeTab) ?? AIS_TABS[0];

  const renderChannelTraceSvg = (channelIdx: 0 | 1) => {
    const valid = isPreviewMode && ais ? ais.spectrum_valid[channelIdx] : false;
    const bins = isPreviewMode && ais ? ais.spectrum_dbfs[channelIdx] : [];
    const stroke = channelIdx === 0 ? '#2ee8ff' : '#ff9a2e';

    if (!valid || bins.length < 2) {
      return (
        <div className="flex h-[140px] flex-col items-center justify-center border border-[#00bfff]/55 bg-black p-3 text-center font-mono">
          <div className="text-xs font-semibold text-[#9c9e9c]">NO MEASURED FFT DATA</div>
          <div className="mt-1 text-[11px] text-[#708090]">
            Native `ais_dashboard.cpp:351` plots only when real channel IQ metrics set `spectrum_valid`.
          </div>
        </div>
      );
    }

    const w = 520;
    const h = 140;
    const pts = bins
      .slice(0, AIS_SPECTRUM_BINS)
      .map((raw, i) => {
        const clamped = Math.max(-1100, Math.min(-100, raw));
        const x = 6 + (i / (AIS_SPECTRUM_BINS - 1)) * (w - 12);
        const y = h - 8 - ((clamped + 1100) / 1000) * (h - 16);
        return `${x.toFixed(1)},${y.toFixed(1)}`;
      })
      .join(' ');

    return (
      <div className="border border-[#00bfff]/55 bg-black p-2">
        <svg viewBox={`0 0 ${w} ${h}`} className="h-[132px] w-full">
          {[0.25, 0.5, 0.75].map((frac) => (
            <line
              key={frac}
              x1={0}
              y1={h * frac}
              x2={w}
              y2={h * frac}
              stroke="#1b2733"
              strokeWidth={1}
            />
          ))}
          <polyline points={pts} fill="none" stroke={stroke} strokeWidth={1.8} />
          <text x={8} y={14} fill="#708090" fontSize="10" fontFamily="monospace">
            -10 dBFS
          </text>
          <text x={8} y={h - 6} fill="#708090" fontSize="10" fontFamily="monospace">
            -110 dBFS · SIMULATED PREVIEW TRACE
          </text>
        </svg>
      </div>
    );
  };

  // ---- Screen 1: LIVE MAP (ais_dashboard.cpp:160-218, ais_1_map.png) ----
  const renderMapScreen = () => {
    const ch1Ok = isPreviewMode && ais ? ais.crc_ok[0] : null;
    const ch2Ok = isPreviewMode && ais ? ais.crc_ok[1] : null;
    const totalOk = ch1Ok !== null && ch2Ok !== null ? ch1Ok + ch2Ok : null;

    const selName = selectedTarget ? normalizeAisText(selectedTarget.name) : null;
    const selId = selectedTarget
      ? formatAisIdentity(selectedTarget.identity_kind, selectedTarget.mmsi, selectedTarget.source_id28)
      : null;
    const selSog = selectedTarget
      ? normalizeAisSog(selectedTarget.speed_tenths_kn, selectedTarget.has_speed)
      : null;
    const selCog = selectedTarget
      ? normalizeAisCog(selectedTarget.course_tenths_deg, selectedTarget.has_course)
      : null;
    const selHdg = selectedTarget
      ? normalizeAisHeading(selectedTarget.heading_deg, selectedTarget.has_heading)
      : null;
    const selStale = selectedTarget ? isAisTargetPositionStale(selectedTarget) : false;

    return (
      <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
        {/* Main Maritime Map (8 cols on desktop, matching 768px / 1280px Tab5 ratio) */}
        <div className="lg:col-span-8">
          <AisMaritimeMap
            location={resolvedLocation}
            rangeNm={rangeNm}
            isSimulatedData={isPreviewMode && liveTargets.length > 0}
            targets={liveTargets}
            selectedKey={selectedTargetKey}
            onSelectTarget={(key) => setSelectedTargetKey(key)}
            onChangeRangeNm={(next) => setRangeNm(next)}
            onOpenLocationEdit={() => setKeypadAxis('lat')}
            onRequestBrowserGeolocation={handleRequestBrowserGeolocation}
            geoBusy={geoBusy}
            geoError={geoError}
          />
        </div>

        {/* Right Telemetry Rail (4 cols: LIVE ACTIVITY + SELECTED TARGET) */}
        <div className="flex flex-col gap-3 lg:col-span-4">
          <section className="border border-[#00bfff]/55 bg-black p-3.5 font-mono">
            <div className="flex items-center justify-between border-b border-[#00bfff]/55 pb-2">
              <span className="text-xs font-semibold tracking-wider text-[#2ee8ff]">
                LIVE ACTIVITY
              </span>
              <span className="text-[11px] text-[#9c9e9c]">
                {(AIS_CENTER_HZ / 1e6).toFixed(3)} MHz
              </span>
            </div>

            <div className="mt-2.5 grid grid-cols-2 gap-x-3 gap-y-2 text-xs orc-tabular">
              <div>
                <div className="text-[10px] text-[#9c9e9c]">TARGETS (MAX 32)</div>
                <div className="text-lg font-bold text-[#6bff42]">
                  {isPreviewMode ? liveTargets.length : '—'}
                </div>
              </div>
              <div>
                <div className="text-[10px] text-[#9c9e9c]">VALID MESSAGES</div>
                <div className="text-lg font-bold text-[#6bff42]">
                  {totalOk !== null ? totalOk.toLocaleString() : '—'}
                </div>
              </div>
              <div>
                <div className="text-[10px] text-[#9c9e9c]">AIS 1 (161.975) CRC</div>
                <div className="text-sm font-semibold text-[#2ee8ff]">
                  {ch1Ok !== null ? ch1Ok.toLocaleString() : '—'}
                </div>
              </div>
              <div>
                <div className="text-[10px] text-[#9c9e9c]">AIS 2 (162.025) CRC</div>
                <div className="text-sm font-semibold text-[#2ee8ff]">
                  {ch2Ok !== null ? ch2Ok.toLocaleString() : '—'}
                </div>
              </div>
            </div>

            <div className="mt-2.5 border-t border-[#1a2531] pt-2 text-[11px] text-[#9c9e9c]">
              Simultaneous dual-channel passband (`162.000 MHz` @ `240 kS/s` CU8 IQ).
            </div>
          </section>

          <section className="flex flex-1 flex-col justify-between border border-[#00bfff]/55 bg-black p-3.5 font-mono">
            <div>
              <div className="flex items-center justify-between border-b border-[#00bfff]/55 pb-2">
                <span className="text-xs font-semibold tracking-wider text-[#2ee8ff]">
                  SELECTED TARGET
                </span>
                {selectedTarget && (
                  <button
                    type="button"
                    onClick={() => setActiveTab('targets')}
                    className="text-[11px] text-[#6bff42] underline hover:text-white"
                  >
                    FULL DETAILS
                  </button>
                )}
              </div>

              {selectedTarget && selId ? (
                <div className="mt-2.5 space-y-1.5 text-xs orc-tabular">
                  <div className="flex items-baseline justify-between gap-2">
                    <span className="truncate text-sm font-bold text-white">
                      {selName ?? 'NAME NOT TRANSMITTED'}
                    </span>
                    <span
                      className="shrink-0 text-[11px] font-semibold"
                      style={{ color: getAisStationColor(selectedTarget.station) }}
                    >
                      {formatAisStationLabel(selectedTarget.station)}
                    </span>
                  </div>

                  <div className="text-[11px] text-[#9c9e9c]">{selId.full}</div>

                  <div className="grid grid-cols-2 gap-x-3 gap-y-1.5 pt-1 text-[11px]">
                    <div>
                      <span className="text-[#9c9e9c]">SOG: </span>
                      <span className="text-white">{selSog?.label ?? 'UNAVAILABLE'}</span>
                    </div>
                    <div>
                      <span className="text-[#9c9e9c]">COG: </span>
                      <span className="text-white">{selCog?.label ?? 'UNAVAILABLE'}</span>
                    </div>
                    <div>
                      <span className="text-[#9c9e9c]">HDG (TRUE): </span>
                      <span className="text-white">{selHdg?.label ?? 'UNAVAILABLE'}</span>
                    </div>
                    <div>
                      <span className="text-[#9c9e9c]">LAST RX: </span>
                      <span className="text-white">{formatAisAge(selectedTarget.heard_age_s)}</span>
                    </div>
                  </div>

                  <div className="pt-1 text-[11px]">
                    <span className="text-[#9c9e9c]">POS: </span>
                    <span className={selStale ? 'text-[#ff9a2e]' : 'text-white'}>
                      {selectedTarget.has_position
                        ? formatAisPosition(selectedTarget.lat_e7, selectedTarget.lon_e7)
                        : 'NOT TRANSMITTED'}
                    </span>
                    {selStale && (
                      <span className="ml-1.5 font-semibold text-[#ff9a2e]">[STALE]</span>
                    )}
                  </div>

                  <div className="text-[11px] text-[#9c9e9c]">
                    TRACK FIXES: {selectedTarget.history.length} / 8 · LAST MSG TYPE{' '}
                    {selectedTarget.last_type || '—'}
                  </div>
                </div>
              ) : (
                <div className="mt-4 space-y-1.5 text-xs text-[#9c9e9c]">
                  <div className="text-white">SELECT A VESSEL OR AIS STATION</div>
                  <div>
                    {isPreviewMode
                      ? ais?.receiver_settled
                        ? 'Click any map marker or open TARGETS to inspect vessel telemetry.'
                        : receiverStateText
                      : 'No live AIS target telemetry endpoint exists in firmware yet.'}
                  </div>
                </div>
              )}
            </div>

            {selectedTarget && (
              <div className="mt-3 flex gap-2 border-t border-[#1a2531] pt-2.5">
                <button
                  type="button"
                  onClick={() => setActiveTab('targets')}
                  className="min-h-[36px] flex-1 border border-[#2ee8ff] bg-[#081a24] px-2 text-[11px] font-semibold text-[#2ee8ff] hover:bg-[#0d2735]"
                >
                  INSPECT STATION
                </button>
                <button
                  type="button"
                  onClick={() => setSelectedTargetKey(null)}
                  className="min-h-[36px] border border-[#00bfff]/55 bg-black px-3 text-[11px] text-[#9c9e9c] hover:text-white"
                >
                  CLEAR
                </button>
              </div>
            )}
          </section>
        </div>
      </div>
    );
  };

  // ---- Screen 2: TARGETS (ais_dashboard.cpp:219-264, ais_2_targets.png) ----
  const renderTargetsScreen = () => {
    const pageStart = targetPage * TARGETS_PER_PAGE;
    const pageItems = filteredTargets.slice(pageStart, pageStart + TARGETS_PER_PAGE);
    const totalPages = Math.max(1, Math.ceil(filteredTargets.length / TARGETS_PER_PAGE));

    const t = selectedTarget;
    const tName = t ? normalizeAisText(t.name) : null;
    const tCall = t ? normalizeAisText(t.callsign) : null;
    const tDest = t ? normalizeAisText(t.destination) : null;
    const tNav = t ? normalizeAisText(t.nav_status) : null;
    const tId = t ? formatAisIdentity(t.identity_kind, t.mmsi, t.source_id28) : null;
    const tSog = t ? normalizeAisSog(t.speed_tenths_kn, t.has_speed) : null;
    const tCog = t ? normalizeAisCog(t.course_tenths_deg, t.has_course) : null;
    const tHdg = t ? normalizeAisHeading(t.heading_deg, t.has_heading) : null;
    const tShip = t ? describeAisShipType(t.ship_type) : null;
    const tStale = t ? isAisTargetPositionStale(t) : false;

    return (
      <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
        {/* Left 7 cols: Filterable / Sortable AIS STATIONS table */}
        <section className="flex flex-col border border-[#00bfff]/55 bg-black p-3.5 font-mono lg:col-span-7">
          <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#00bfff]/55 pb-2">
            <span className="text-xs font-semibold tracking-wider text-[#2ee8ff]">
              AIS STATIONS
            </span>
            <span className="text-xs text-[#6bff42] orc-tabular">
              VISIBLE {filteredTargets.length} / {liveTargets.length} (CAP 32)
            </span>
          </div>

          {/* Browser-side Filter & Sort Controls */}
          <div className="mt-2.5 flex flex-wrap items-center gap-2 text-[11px]">
            <div className="relative min-w-[180px] flex-1">
              <Search className="pointer-events-none absolute top-1/2 left-2.5 h-3.5 w-3.5 -translate-y-1/2 text-[#9c9e9c]" />
              <input
                type="text"
                value={filter.query}
                onChange={(e) => {
                  setTargetPage(0);
                  setFilter((f) => ({ ...f, query: e.target.value }));
                }}
                placeholder="Filter name, MMSI, Source ID, callsign, dest..."
                className="min-h-[34px] w-full border border-[#00bfff]/55 bg-black pr-2 pl-8 text-xs text-white outline-none focus:border-[#2ee8ff]"
              />
            </div>

            <div className="flex items-center border border-[#00bfff]/55 bg-black">
              {(
                [
                  { id: 'all', label: 'ALL' },
                  { id: 'vessels', label: 'VESSELS' },
                  { id: 'aton', label: 'AtoN' },
                  { id: 'base_sar', label: 'BASE/SAR' },
                ] as Array<{ id: AisStationFilter; label: string }>
              ).map((grp) => (
                <button
                  key={grp.id}
                  type="button"
                  onClick={() => {
                    setTargetPage(0);
                    setFilter((f) => ({ ...f, stationGroup: grp.id }));
                  }}
                  className={`min-h-[34px] whitespace-nowrap px-2.5 text-[11px] ${
                    filter.stationGroup === grp.id
                      ? 'bg-[#102914] font-semibold text-[#6bff42]'
                      : 'text-[#9c9e9c] hover:text-white'
                  }`}
                >
                  {grp.label}
                </button>
              ))}
            </div>

            <select
              aria-label="Sort AIS stations"
              value={filter.sortBy}
              onChange={(e) =>
                setFilter((f) => ({ ...f, sortBy: e.target.value as AisTargetSortBy }))
              }
              className="min-h-[34px] border border-[#00bfff]/55 bg-black px-2 text-[11px] text-white outline-none focus:border-[#2ee8ff]"
            >
              <option value="recent">SORT: RECENT</option>
              <option value="name">SORT: NAME</option>
              <option value="speed">SORT: SOG</option>
              <option value="id">SORT: ID</option>
            </select>

            <button
              type="button"
              onClick={() => {
                setTargetPage(0);
                setFilter((f) => ({ ...f, hideStale: !f.hideStale }));
              }}
              className={`min-h-[34px] whitespace-nowrap border px-2.5 text-[11px] ${
                filter.hideStale
                  ? 'border-[#ff9a2e] bg-[#1a1106] text-[#ff9a2e]'
                  : 'border-[#00bfff]/55 bg-black text-[#9c9e9c] hover:text-white'
              }`}
            >
              {filter.hideStale ? 'HIDING STALE' : 'SHOWING STALE'}
            </button>
          </div>

          {/* Table */}
          <div className="mt-2.5 overflow-x-auto">
            <table className="w-full min-w-[540px] border-collapse text-xs orc-tabular">
              <thead>
                <tr className="border-b border-[#00bfff]/55 text-left text-[10px] text-[#9c9e9c]">
                  <th className="py-1.5 pr-2 font-medium">NAME</th>
                  <th className="py-1.5 pr-2 font-medium">ID</th>
                  <th className="py-1.5 pr-2 font-medium">TYPE</th>
                  <th className="py-1.5 pr-2 font-medium">SOG</th>
                  <th className="py-1.5 text-right font-medium">AGE</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-[#1a2531]">
                {pageItems.length === 0 ? (
                  <tr>
                    <td colSpan={5} className="py-8 text-center text-xs text-[#9c9e9c]">
                      {liveTargets.length === 0
                        ? isPreviewMode
                          ? 'NO AIS STATIONS DECODED'
                          : 'NO LIVE AIS TARGETS (FIRMWARE /api/ais NOT EXPOSED)'
                        : 'NO STATIONS MATCH CURRENT FILTER'}
                    </td>
                  </tr>
                ) : (
                  pageItems.map((row) => {
                    const key = getAisTargetKey(row);
                    const isSel = key === selectedTargetKey;
                    const rowName = normalizeAisText(row.name) ?? 'UNNAMED AIS STATION';
                    const rowId = formatAisIdentity(row.identity_kind, row.mmsi, row.source_id28);
                    const rowSog = normalizeAisSog(row.speed_tenths_kn, row.has_speed);
                    const rowStale = isAisTargetPositionStale(row);
                    return (
                      <tr
                        key={key}
                        onClick={() => setSelectedTargetKey(key)}
                        className={`cursor-pointer transition-colors ${
                          isSel ? 'bg-[#102030]' : 'hover:bg-black'
                        }`}
                      >
                        <td
                          className="max-w-[200px] truncate py-2 pr-2 font-semibold"
                          style={{ color: getAisStationColor(row.station) }}
                        >
                          {rowName}
                          {rowStale && (
                            <span className="ml-1.5 text-[10px] text-[#ff9a2e]">[STALE]</span>
                          )}
                          {!row.has_position && (
                            <span className="ml-1.5 text-[10px] text-[#9c9e9c]">[NO POS]</span>
                          )}
                        </td>
                        <td className="py-2 pr-2 text-[11px] text-[#d8e1ea]">
                          {row.identity_kind === 'source_id28' ? `SRC ${rowId.value}` : rowId.value}
                        </td>
                        <td className="py-2 pr-2 text-[11px] text-[#9c9e9c]">
                          {formatAisStationLabel(row.station)}
                        </td>
                        <td className="py-2 pr-2 text-[11px] text-white">
                          {rowSog.valid ? rowSog.label : '—'}
                        </td>
                        <td className="py-2 text-right text-[11px] text-[#9c9e9c]">
                          {formatAisAge(row.heard_age_s)}
                        </td>
                      </tr>
                    );
                  })
                )}
              </tbody>
            </table>
          </div>

          {/* Native-style UP / DOWN pagination */}
          <div className="mt-3 flex items-center justify-between border-t border-[#00bfff]/55 pt-2.5 text-xs">
            <div className="flex gap-2">
              <button
                type="button"
                disabled={targetPage <= 0}
                onClick={() => setTargetPage((p) => Math.max(0, p - 1))}
                className="min-h-[38px] min-w-[84px] border border-[#00bfff]/55 bg-black px-3 font-semibold text-white hover:border-[#2ee8ff] disabled:opacity-40"
              >
                UP
              </button>
              <button
                type="button"
                disabled={targetPage >= totalPages - 1}
                onClick={() => setTargetPage((p) => Math.min(totalPages - 1, p + 1))}
                className="min-h-[38px] min-w-[84px] border border-[#00bfff]/55 bg-black px-3 font-semibold text-white hover:border-[#2ee8ff] disabled:opacity-40"
              >
                DOWN
              </button>
            </div>
            <span className="text-[11px] text-[#9c9e9c] orc-tabular">
              PAGE {targetPage + 1} / {totalPages}
            </span>
          </div>
        </section>

        {/* Right 5 cols: STATION DETAILS */}
        <section className="border border-[#00bfff]/55 bg-black p-3.5 font-mono lg:col-span-5">
          <div className="flex items-center justify-between border-b border-[#00bfff]/55 pb-2">
            <span className="text-xs font-semibold tracking-wider text-[#2ee8ff]">
              STATION DETAILS
            </span>
            {t && (
              <button
                type="button"
                onClick={() => setActiveTab('map')}
                className="text-[11px] text-[#6bff42] underline hover:text-white"
              >
                SHOW ON MAP
              </button>
            )}
          </div>

          {!t || !tId ? (
            <div className="py-10 text-xs text-[#9c9e9c]">
              TAP OR CLICK A STATION ROW TO INSPECT IDENTITY, MOVEMENT, AND TRACK HISTORY.
            </div>
          ) : (
            <div className="mt-3 space-y-2 text-xs orc-tabular">
              <div className="text-base font-bold text-white">
                {tName ?? 'UNNAMED AIS STATION'}
              </div>

              {tStale && (
                <div className="border border-[#ff9a2e]/60 bg-[#1a1106] px-2.5 py-1.5 text-[11px] font-semibold text-[#ff9a2e]">
                  POSITION IS STALE (AGE {formatAisAge(t.position_age_s)} &gt;= 6m THRESHOLD)
                </div>
              )}

              <dl className="divide-y divide-[#18232e] text-xs">
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">{tId.label}</dt>
                  <dd className="font-semibold text-white">{tId.value}</dd>
                </div>
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">STATION CLASS</dt>
                  <dd style={{ color: getAisStationColor(t.station) }} className="font-semibold">
                    {formatAisStationLabel(t.station)}
                  </dd>
                </div>
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">SHIP TYPE</dt>
                  <dd className="text-white">{tShip ?? 'NOT TRANSMITTED'}</dd>
                </div>
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">CALLSIGN</dt>
                  <dd className="text-white">{tCall ?? 'NOT TRANSMITTED'}</dd>
                </div>
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">NAV STATUS</dt>
                  <dd className="text-white">{tNav ?? 'NOT DEFINED / N/A'}</dd>
                </div>
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">POSITION</dt>
                  <dd className={tStale ? 'text-[#ff9a2e]' : 'text-white'}>
                    {t.has_position ? formatAisPosition(t.lat_e7, t.lon_e7) : 'NOT TRANSMITTED'}
                  </dd>
                </div>
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">SPEED OVER GROUND (SOG)</dt>
                  <dd className="text-white">{tSog?.label ?? 'UNAVAILABLE'}</dd>
                </div>
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">COURSE OVER GROUND (COG)</dt>
                  <dd className="text-white">{tCog?.label ?? 'UNAVAILABLE'}</dd>
                </div>
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">TRUE HEADING (HDG)</dt>
                  <dd className="text-white">{tHdg?.label ?? 'UNAVAILABLE'}</dd>
                </div>
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">DESTINATION</dt>
                  <dd className="text-white">{tDest ?? 'NOT TRANSMITTED'}</dd>
                </div>
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">LAST MESSAGE TYPE</dt>
                  <dd className="text-white">
                    {t.last_type ? `TYPE ${t.last_type}` : 'UNKNOWN'}
                  </dd>
                </div>
                <div className="flex justify-between gap-2 py-1.5">
                  <dt className="text-[#9c9e9c]">LAST RX / POS AGE</dt>
                  <dd className="text-white">
                    {formatAisAge(t.heard_age_s)} (
                    {t.has_position
                      ? `POS: ${formatAisAge(t.position_age_s)}${tStale ? ' STALE' : ''}`
                      : 'NO POSITION'}
                    )
                  </dd>
                </div>
              </dl>

              {/* Bounded Actual Received Track Fixes (TrackFix[8]) */}
              <div className="border-t border-[#00bfff]/55 pt-2">
                <div className="text-[10px] font-semibold text-[#2ee8ff]">
                  RECEIVED POSITION HISTORY ({t.history.length} / 8 · NEVER EXTRAPOLATED)
                </div>
                {t.history.length === 0 ? (
                  <div className="mt-1 text-[11px] text-[#9c9e9c]">
                    No historical position fixes recorded.
                  </div>
                ) : (
                  <div className="mt-1.5 max-h-[112px] overflow-y-auto border border-[#1a2531] bg-black p-1.5 text-[11px]">
                    {t.history.map((fix, idx) => (
                      <div key={idx} className="flex justify-between py-0.5 text-[#d8e1ea]">
                        <span>{formatAisPosition(fix.lat_e7, fix.lon_e7)}</span>
                        <span className="text-[#9c9e9c]">{formatAisAge(fix.age_s)} ago</span>
                      </div>
                    ))}
                  </div>
                )}
              </div>
            </div>
          )}
        </section>
      </div>
    );
  };

  // ---- Screen 3: MESSAGES (ais_dashboard.cpp:265-300, ais_3_messages.png) ----
  const renderMessagesScreen = () => {
    const start = messagePage * MESSAGES_PER_PAGE;
    const rows = liveMessages.slice(start, start + MESSAGES_PER_PAGE);
    const totalPages = Math.max(1, Math.ceil(liveMessages.length / MESSAGES_PER_PAGE));

    const m = selectedMessage;
    const mId = m ? formatAisIdentity(m.identity_kind, m.mmsi, m.source_id28) : null;

    return (
      <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
        <section className="flex flex-col border border-[#00bfff]/55 bg-black p-3.5 font-mono lg:col-span-8">
          <div className="flex items-center justify-between border-b border-[#00bfff]/55 pb-2">
            <span className="text-xs font-semibold tracking-wider text-[#2ee8ff]">
              LIVE AIS MESSAGE JOURNAL
            </span>
            <span className="text-[11px] text-[#9c9e9c] orc-tabular">
              {liveMessages.length} / 16 BOUNDED
            </span>
          </div>

          <div className="mt-2 overflow-x-auto">
            <table className="w-full min-w-[600px] border-collapse text-xs orc-tabular">
              <thead>
                <tr className="border-b border-[#00bfff]/55 text-left text-[10px] text-[#9c9e9c]">
                  <th className="py-1.5 pr-2 font-medium">AGE</th>
                  <th className="py-1.5 pr-2 font-medium">CH</th>
                  <th className="py-1.5 pr-2 font-medium">TYPE</th>
                  <th className="py-1.5 pr-2 font-medium">ID</th>
                  <th className="py-1.5 font-medium">DECODED SUMMARY</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-[#1a2531]">
                {rows.length === 0 ? (
                  <tr>
                    <td colSpan={5} className="py-8 text-center text-xs text-[#9c9e9c]">
                      {isPreviewMode
                        ? 'NO VALIDATED MESSAGES YET'
                        : 'NO LIVE MESSAGE JOURNAL (FIRMWARE /api/ais NOT EXPOSED)'}
                    </td>
                  </tr>
                ) : (
                  rows.map((msg, idx) => {
                    const globalIdx = start + idx;
                    const isSel = globalIdx === selectedMessageIdx;
                    const idFmt = formatAisIdentity(msg.identity_kind, msg.mmsi, msg.source_id28);
                    return (
                      <tr
                        key={`${globalIdx}-${msg.type}-${idFmt.value}`}
                        onClick={() => setSelectedMessageIdx(globalIdx)}
                        className={`cursor-pointer transition-colors ${
                          isSel ? 'bg-[#102030]' : 'hover:bg-black'
                        }`}
                      >
                        <td className="py-2 pr-2 text-[#9c9e9c]">
                          {formatAisAge(Math.floor(msg.age_ms / 1000))}
                        </td>
                        <td className="py-2 pr-2 font-semibold text-[#2ee8ff]">
                          {msg.channel || '?'}
                        </td>
                        <td className="py-2 pr-2 font-semibold text-white">{msg.type}</td>
                        <td className="py-2 pr-2 text-[11px] text-[#d8e1ea]">
                          {msg.identity_kind === 'source_id28' ? `SRC ${idFmt.value}` : idFmt.value}
                        </td>
                        <td
                          className={`max-w-[280px] truncate py-2 text-[11px] ${
                            msg.crc_ok ? 'text-[#6bff42]' : 'text-[#ff9a2e]'
                          }`}
                        >
                          {msg.summary}
                        </td>
                      </tr>
                    );
                  })
                )}
              </tbody>
            </table>
          </div>

          <div className="mt-3 flex items-center justify-between border-t border-[#00bfff]/55 pt-2.5 text-xs">
            <div className="flex gap-2">
              <button
                type="button"
                disabled={messagePage <= 0}
                onClick={() => setMessagePage((p) => Math.max(0, p - 1))}
                className="min-h-[38px] min-w-[84px] border border-[#00bfff]/55 bg-black px-3 font-semibold text-white hover:border-[#2ee8ff] disabled:opacity-40"
              >
                UP
              </button>
              <button
                type="button"
                disabled={messagePage >= totalPages - 1}
                onClick={() => setMessagePage((p) => Math.min(totalPages - 1, p + 1))}
                className="min-h-[38px] min-w-[84px] border border-[#00bfff]/55 bg-black px-3 font-semibold text-white hover:border-[#2ee8ff] disabled:opacity-40"
              >
                DOWN
              </button>
            </div>
            <span className="text-[11px] text-[#9c9e9c] orc-tabular">
              PAGE {messagePage + 1} / {totalPages}
            </span>
          </div>
        </section>

        {/* Right 4 cols: PACKET INSPECTOR */}
        <section className="flex flex-col justify-between border border-[#00bfff]/55 bg-black p-3.5 font-mono lg:col-span-4">
          <div>
            <div className="border-b border-[#00bfff]/55 pb-2 text-xs font-semibold tracking-wider text-[#2ee8ff]">
              PACKET INSPECTOR
            </div>
            {!m || !mId ? (
              <div className="py-10 text-xs text-[#9c9e9c]">SELECT A MESSAGE TO INSPECT</div>
            ) : (
              <div className="mt-3 space-y-2 text-xs orc-tabular">
                <div className="text-sm font-bold text-white">
                  TYPE {m.type} / AIS {m.channel || '?'}
                </div>
                <div className="text-[#9c9e9c]">{mId.full}</div>
                <div className={m.crc_ok ? 'font-semibold text-[#6bff42]' : 'font-semibold text-[#ff9a2e]'}>
                  {m.crc_ok ? 'RF CRC PASS' : 'RF CRC NOT VALIDATED'}
                </div>
                <div className="pt-1 text-[11px] text-[#d8e1ea]">{m.summary}</div>

                <div className="pt-2">
                  <div className="text-[10px] text-[#9c9e9c]">RAW PACKET HEX (BOUNDED)</div>
                  <div className="mt-1 break-all border border-[#1a2531] bg-black p-2.5 text-[11px] leading-relaxed text-white">
                    {m.raw_hex || 'NOT SUPPLIED'}
                  </div>
                  {m.raw_truncated && (
                    <div className="mt-1 text-[11px] text-[#ff9a2e]">RAW DISPLAY TRUNCATED</div>
                  )}
                </div>
              </div>
            )}
          </div>
          <div className="mt-4 border-t border-[#1a2531] pt-2 text-[11px] text-[#9c9e9c]">
            NMEA IS GENERATED SEPARATELY
          </div>
        </section>
      </div>
    );
  };

  // ---- Screen 4: PROTOCOL (ais_dashboard.cpp:301-346, ais_4_protocol.png) ----
  const renderProtocolScreen = () => {
    const start = protocolPage * PROTOCOL_PER_PAGE;
    const rows = AIS_MESSAGE_TYPES.slice(start, start + PROTOCOL_PER_PAGE);
    const totalPages = Math.ceil(AIS_MESSAGE_TYPES.length / PROTOCOL_PER_PAGE);

    const spec = getAisMessageTypeSpec(selectedProtocolType) ?? AIS_MESSAGE_TYPES[0];
    const matchingMsgs = liveMessages.filter((m) => m.type === spec.type && m.crc_ok);
    const newest = matchingMsgs[0] ?? null;
    const newestId = newest
      ? formatAisIdentity(newest.identity_kind, newest.mmsi, newest.source_id28)
      : null;

    return (
      <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
        <section className="flex flex-col border border-[#00bfff]/55 bg-black p-3.5 font-mono lg:col-span-5">
          <div className="border-b border-[#00bfff]/55 pb-2">
            <div className="text-xs font-semibold tracking-wider text-[#2ee8ff]">
              ALL 28 AIS MESSAGE TYPES
            </div>
            <div className="mt-0.5 text-[11px] text-[#9c9e9c]">ITU-R M.1371-6 (02/2026)</div>
          </div>

          <div className="mt-2 divide-y divide-[#1a2531]">
            {rows.map((item) => {
              const isSel = item.type === spec.type;
              return (
                <button
                  key={item.type}
                  type="button"
                  onClick={() => setSelectedProtocolType(item.type)}
                  className={`flex min-h-[36px] w-full items-center justify-between gap-2 px-2 text-left text-xs transition-colors ${
                    isSel
                      ? 'bg-[#102030] font-semibold text-[#6bff42]'
                      : 'text-white hover:bg-black'
                  }`}
                >
                  <span className="truncate orc-tabular">
                    {String(item.type).padStart(2, '0')} &nbsp;{item.name}
                  </span>
                  <span className="shrink-0 text-[10px] text-[#9c9e9c]">
                    {item.nativeCoverage === 'header_only' ? 'HDR' : 'FULL'}
                  </span>
                </button>
              );
            })}
          </div>

          <div className="mt-3 flex items-center justify-between border-t border-[#00bfff]/55 pt-2.5 text-xs">
            <div className="flex gap-2">
              <button
                type="button"
                disabled={protocolPage <= 0}
                onClick={() => setProtocolPage((p) => Math.max(0, p - 1))}
                className="min-h-[38px] min-w-[84px] border border-[#00bfff]/55 bg-black px-3 font-semibold text-white hover:border-[#2ee8ff] disabled:opacity-40"
              >
                UP
              </button>
              <button
                type="button"
                disabled={protocolPage >= totalPages - 1}
                onClick={() => setProtocolPage((p) => Math.min(totalPages - 1, p + 1))}
                className="min-h-[38px] min-w-[84px] border border-[#00bfff]/55 bg-black px-3 font-semibold text-white hover:border-[#2ee8ff] disabled:opacity-40"
              >
                DOWN
              </button>
            </div>
            <span className="text-[11px] text-[#9c9e9c] orc-tabular">
              PAGE {protocolPage + 1} / {totalPages}
            </span>
          </div>
        </section>

        <section className="border border-[#00bfff]/55 bg-black p-3.5 font-mono lg:col-span-7">
          <div className="border-b border-[#00bfff]/55 pb-2 text-xs font-semibold tracking-wider text-[#2ee8ff]">
            MESSAGE TYPE INSPECTOR
          </div>

          <div className="mt-3 text-base font-bold text-white orc-tabular">
            TYPE {String(spec.type).padStart(2, '0')} &nbsp; {spec.name}
          </div>

          <dl className="mt-3 divide-y divide-[#1a2531] text-xs orc-tabular">
            <div className="flex justify-between gap-2 py-2">
              <dt className="text-[#9c9e9c]">SPECIFICATION</dt>
              <dd className="text-[#2ee8ff]">ITU-R M.1371-6 ANNEX 7</dd>
            </div>
            <div className="flex justify-between gap-2 py-2">
              <dt className="text-[#9c9e9c]">CLASSIFICATION</dt>
              <dd className="text-white">{spec.classification}</dd>
            </div>
            <div className="flex justify-between gap-2 py-2">
              <dt className="text-[#9c9e9c]">BIT LENGTH RANGE</dt>
              <dd className="text-white">
                {spec.minBits === spec.maxBits
                  ? `${spec.minBits} bits`
                  : `${spec.minBits} – ${spec.maxBits} bits`}
              </dd>
            </div>
            <div className="flex justify-between gap-2 py-2">
              <dt className="text-[#9c9e9c]">NATIVE PARSER COVERAGE (`ais_protocol.cpp`)</dt>
              <dd
                className={
                  spec.nativeCoverage === 'header_only' ? 'text-[#ff9a2e]' : 'text-[#6bff42]'
                }
              >
                {spec.nativeCoverage === 'header_only'
                  ? 'HEADER ONLY (TYPE / REPEAT / SOURCE ID)'
                  : `DECODED (${spec.nativeCoverage.toUpperCase()})`}
              </dd>
            </div>
            <div className="flex justify-between gap-2 py-2">
              <dt className="text-[#9c9e9c]">VALID PACKETS IN JOURNAL</dt>
              <dd className="font-semibold text-[#6bff42]">{matchingMsgs.length} visible</dd>
            </div>
          </dl>

          <div className="mt-3 border-t border-[#00bfff]/55 pt-3">
            <div className="text-xs font-semibold text-[#9c9e9c]">DECODER FIELD INTERPRETATION</div>
            {newest && newestId ? (
              <div className="mt-2 space-y-1.5 text-xs">
                <div className="text-white">
                  {newestId.full} / CHANNEL {newest.channel || '?'}
                </div>
                <div className="text-[#6bff42]">{newest.summary}</div>
                <button
                  type="button"
                  onClick={() => setActiveTab('messages')}
                  className="mt-1 text-[11px] text-[#2ee8ff] underline hover:text-white"
                >
                  OPEN MESSAGES FOR RAW PACKET
                </button>
              </div>
            ) : (
              <div className="mt-2 space-y-1 text-xs">
                <div className="font-semibold text-[#ff9a2e]">
                  NO VALIDATED PACKET OF THIS TYPE
                </div>
                <div className="text-[#9c9e9c]">
                  THE STANDARD DEFINES ITS FIELDS; NO DATA IS INVENTED.
                </div>
              </div>
            )}
          </div>

          {spec.note && (
            <div className="mt-4 border border-[#00bfff]/55 bg-black p-2.5 text-[11px] text-[#2ee8ff]">
              {spec.note}
            </div>
          )}
        </section>
      </div>
    );
  };

  // ---- Screen 5: SIGNAL (ais_dashboard.cpp:347-385) ----
  const renderSignalScreen = () => {
    const sps = isPreviewMode && ais ? ais.sample_rate_sps : 0;
    const c1 = isPreviewMode && ais ? ais.crc_ok[0] : null;
    const c2 = isPreviewMode && ais ? ais.crc_ok[1] : null;
    const fail = isPreviewMode && ais ? ais.crc_failed[0] + ais.crc_failed[1] : null;
    const drops = isPreviewMode && ais ? ais.iq_drops : null;

    return (
      <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
        <div className="space-y-3 lg:col-span-7">
          <section className="border border-[#00bfff]/55 bg-black p-3.5 font-mono">
            <div className="mb-2 flex items-center justify-between">
              <span className="text-xs font-semibold tracking-wider text-[#2ee8ff]">
                AIS 1 / {(AIS_CH1_HZ / 1e6).toFixed(3)} MHz (-25 kHz)
              </span>
              <span className="text-[11px] text-[#9c9e9c]">CHANNEL 87B · GMSK 9600 bps</span>
            </div>
            {renderChannelTraceSvg(0)}
          </section>

          <section className="border border-[#00bfff]/55 bg-black p-3.5 font-mono">
            <div className="mb-2 flex items-center justify-between">
              <span className="text-xs font-semibold tracking-wider text-[#ff9a2e]">
                AIS 2 / {(AIS_CH2_HZ / 1e6).toFixed(3)} MHz (+25 kHz)
              </span>
              <span className="text-[11px] text-[#9c9e9c]">CHANNEL 88B · GMSK 9600 bps</span>
            </div>
            {renderChannelTraceSvg(1)}
          </section>
        </div>

        <section className="flex flex-col justify-between border border-[#00bfff]/55 bg-black p-3.5 font-mono lg:col-span-5">
          <div>
            <div className="border-b border-[#00bfff]/55 pb-2 text-xs font-semibold tracking-wider text-[#2ee8ff]">
              RECEPTION DIAGNOSTICS
            </div>
            <div
              className={`mt-2.5 text-xs font-semibold ${
                isPreviewMode && ais?.receiver_settled ? 'text-[#6bff42]' : 'text-[#ff9a2e]'
              }`}
            >
              {receiverStateText}
            </div>

            <dl className="mt-3 divide-y divide-[#1a2531] text-xs orc-tabular">
              <div className="flex justify-between py-2">
                <dt className="text-[#9c9e9c]">RF CENTER</dt>
                <dd className="text-white">{(AIS_CENTER_HZ / 1e6).toFixed(3)} MHz</dd>
              </div>
              <div className="flex justify-between py-2">
                <dt className="text-[#9c9e9c]">IQ SAMPLES/S</dt>
                <dd className="text-white">{isPreviewMode ? sps.toLocaleString() : 'UNAVAILABLE'}</dd>
              </div>
              <div className="flex justify-between py-2">
                <dt className="text-[#9c9e9c]">AIS 1 CRC PASS</dt>
                <dd className="text-[#2ee8ff]">{c1 !== null ? c1.toLocaleString() : '—'}</dd>
              </div>
              <div className="flex justify-between py-2">
                <dt className="text-[#9c9e9c]">AIS 2 CRC PASS</dt>
                <dd className="text-[#2ee8ff]">{c2 !== null ? c2.toLocaleString() : '—'}</dd>
              </div>
              <div className="flex justify-between py-2">
                <dt className="text-[#9c9e9c]">CRC FAIL</dt>
                <dd className="text-white">{fail !== null ? fail.toLocaleString() : '—'}</dd>
              </div>
              <div className="flex justify-between py-2">
                <dt className="text-[#9c9e9c]">IQ DROPS</dt>
                <dd className="text-white">{drops !== null ? drops.toLocaleString() : '—'}</dd>
              </div>
              <div className="flex justify-between py-2">
                <dt className="text-[#9c9e9c]">TRANSPORT</dt>
                <dd className="text-white">
                  {isPreviewMode && ais ? (ais.rtl_tcp ? 'RTL_TCP' : 'LOCAL / USB') : 'UNVERIFIED'}
                </dd>
              </div>
              <div className="flex justify-between py-2">
                <dt className="text-[#9c9e9c]">AUDIO MODE</dt>
                <dd className="text-[#9c9e9c]">DATA ONLY (NO VOICE AUDIO)</dd>
              </div>
            </dl>
          </div>

          <div className="mt-4 border-t border-[#1a2531] pt-2 text-[11px] text-[#9c9e9c]">
            NO SIGNAL GRAPH WITHOUT REAL IQ METRICS · 39-TAP FIR (&gt;50 dB ADJACENT REJECTION)
          </div>
        </section>
      </div>
    );
  };

  // ---- Screen 6: EVENTS (ais_dashboard.cpp:386-414) ----
  const renderEventsScreen = () => {
    const collected = isPreviewMode && ais ? ais.events_collected : false;
    return (
      <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
        <section className="border border-[#00bfff]/55 bg-black p-3.5 font-mono lg:col-span-7">
          <div className="flex items-center justify-between border-b border-[#00bfff]/55 pb-2">
            <span className="text-xs font-semibold tracking-wider text-[#2ee8ff]">
              MARITIME ACTIVITY &amp; SAFETY EVENTS
            </span>
            <span className="text-[11px] text-[#9c9e9c] orc-tabular">
              {liveEvents.length} / 14 BOUNDED
            </span>
          </div>

          {liveEvents.length === 0 ? (
            <div className="py-10 text-xs">
              {collected ? (
                <div className="text-[#9c9e9c]">NO EVENTS OBSERVED</div>
              ) : (
                <div className="space-y-1.5">
                  <div className="font-semibold text-[#ff9a2e]">
                    EVENT COLLECTION NOT AVAILABLE IN THIS BUILD.
                  </div>
                  <div className="text-[#9c9e9c]">
                    MESSAGES SHOWS ALL VALIDATED PACKETS (`ais_dashboard.cpp:400-401`).
                  </div>
                </div>
              )}
            </div>
          ) : (
            <div className="mt-2 divide-y divide-[#1a2531]">
              {liveEvents.map((ev, idx) => (
                <div
                  key={`${idx}-${ev.type}-${ev.title}`}
                  className={`py-2.5 ${ev.safety_related ? 'bg-[#2a1508] px-2' : ''}`}
                >
                  <div className="flex items-center justify-between gap-2 text-xs">
                    <span
                      className={
                        ev.safety_related ? 'font-bold text-[#ff9a2e]' : 'font-semibold text-white'
                      }
                    >
                      {ev.title}
                    </span>
                    <span className="shrink-0 text-[11px] text-[#9c9e9c] orc-tabular">
                      {formatAisAge(ev.age_s)} ago
                    </span>
                  </div>
                  <div className="mt-0.5 text-[11px] text-[#9c9e9c]">{ev.detail}</div>
                </div>
              ))}
            </div>
          )}
        </section>

        <section className="border border-[#00bfff]/55 bg-black p-3.5 font-mono lg:col-span-5">
          <div className="border-b border-[#00bfff]/55 pb-2 text-xs font-semibold tracking-wider text-[#2ee8ff]">
            EVENT CLASSIFICATION &amp; SAFETY NOTICE
          </div>
          <ul className="mt-3 space-y-2 text-xs">
            <li className="text-[#ff9a2e]">SAFETY / DISTRESS TEXT (TYPES 12, 14, 9)</li>
            <li className="text-[#d8e1ea]">NEW STATION / CHANGED STATE</li>
            <li className="text-[#d8e1ea]">AtoN / VIRTUAL AtoN CHANGES (TYPES 21, 28)</li>
            <li className="text-[#d8e1ea]">BASE STATION &amp; CONTROL (TYPE 4)</li>
          </ul>
          <div className="mt-4 space-y-1.5 border-t border-[#00bfff]/55 pt-3 text-xs">
            <div className="text-[#2ee8ff]">ALL EVENTS COME FROM REAL PACKETS.</div>
            <div className="font-semibold text-[#ff9a2e]">NOT A CERTIFIED NAVIGATION TOOL.</div>
            <div className="text-[#9c9e9c]">
              NO COLLISION CLAIMS WITHOUT VERIFIED OWN-VESSEL MOTION / POSITION.
            </div>
          </div>
        </section>
      </div>
    );
  };

  // ---- Screen 7: SETUP (ais_dashboard.cpp:419-437 + Firmware Contract Handoff) ----
  const renderSetupScreen = () => {
    return (
      <div className="space-y-3 font-mono">
        <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
          {/* Left: RECEIVER / RF CONFIGURATION */}
          <section className="border border-[#00bfff]/55 bg-black p-4 lg:col-span-6">
            <div className="border-b border-[#00bfff]/55 pb-2 text-xs font-semibold tracking-wider text-[#2ee8ff]">
              RECEIVER / RF CONFIGURATION
            </div>

            <dl className="mt-2 divide-y divide-[#1a2531] text-xs">
              <div className="flex items-center justify-between py-2.5">
                <dt className="text-[#d8e1ea]">AIS 1 — 161.975 MHz (Ch 87B)</dt>
                <dd className="font-semibold text-[#6bff42]">
                  {isPreviewMode && ais ? (ais.ais1_enabled ? 'ON (FIXED)' : 'OFF') : 'UNVERIFIED'}
                </dd>
              </div>
              <div className="flex items-center justify-between py-2.5">
                <dt className="text-[#d8e1ea]">AIS 2 — 162.025 MHz (Ch 88B)</dt>
                <dd className="font-semibold text-[#6bff42]">
                  {isPreviewMode && ais ? (ais.ais2_enabled ? 'ON (FIXED)' : 'OFF') : 'UNVERIFIED'}
                </dd>
              </div>
              <div className="flex items-center justify-between py-2.5">
                <dt className="text-[#d8e1ea]">LONG RANGE — Ch 75/76 (156.775 / 156.825)</dt>
                <dd className="text-[#9c9e9c]">NOT AVAILABLE</dd>
              </div>
              <div className="flex items-center justify-between py-2.5">
                <dt className="text-[#d8e1ea]">RF CENTER / SAMPLE RATE</dt>
                <dd className="text-white orc-tabular">162.000 MHz / 240 kS/s CU8</dd>
              </div>
              <div className="flex items-center justify-between py-2.5">
                <dt className="text-[#d8e1ea]">INPUT TRANSPORT</dt>
                <dd className="text-white">
                  {isPreviewMode && ais
                    ? ais.rtl_tcp
                      ? 'RTL_TCP'
                      : 'LOCAL USB'
                    : 'NOT EXPOSED VIA HTTP'}
                </dd>
              </div>
            </dl>

            <div className="mt-3 space-y-1 text-[11px]">
              <div className="text-[#ff9a2e]">
                LONG RANGE (156.8 MHz) NEEDS A RETUNE OR 2ND RADIO.
              </div>
              <div className="text-[#9c9e9c]">
                DISPLAY ONLY: NATIVE AIS 1/2 SETTINGS ARE FIXED ON (`ais_app.cpp:204-206`). GENERIC
                `tune=` IS INTENTIONALLY DISABLED HERE BECAUSE `main.cpp:13628` SWITCHES BANDS.
              </div>
            </div>
          </section>

          {/* Right: DATA & STORAGE */}
          <section className="border border-[#00bfff]/55 bg-black p-4 lg:col-span-6">
            <div className="border-b border-[#00bfff]/55 pb-2 text-xs font-semibold tracking-wider text-[#2ee8ff]">
              DATA &amp; STORAGE
            </div>

            <dl className="mt-2 divide-y divide-[#1a2531] text-xs">
              <div className="flex items-center justify-between py-2.5">
                <dt className="text-[#d8e1ea]">NMEA AIVDM OUTPUT</dt>
                <dd className="text-[#9c9e9c]">NOT AVAILABLE</dd>
              </div>
              <div className="flex items-center justify-between py-2.5">
                <dt className="text-[#d8e1ea]">MESSAGE JOURNAL (SD)</dt>
                <dd className="text-[#9c9e9c]">NOT AVAILABLE</dd>
              </div>
              <div className="flex items-center justify-between py-2.5">
                <dt className="text-[#d8e1ea]">SD CARD</dt>
                <dd className={isPreviewMode && ais?.sd_available ? 'text-[#6bff42]' : 'text-[#9c9e9c]'}>
                  {isPreviewMode && ais
                    ? ais.sd_available
                      ? 'AVAILABLE (PREVIEW)'
                      : 'NOT FOUND'
                    : 'UNVERIFIED'}
                </dd>
              </div>
              <div className="flex items-center justify-between py-2.5">
                <dt className="text-[#d8e1ea]">AIS STANDARD</dt>
                <dd className="font-semibold text-[#6bff42]">ITU-R M.1371-6 (02/2026)</dd>
              </div>
              <div className="flex items-center justify-between py-2.5">
                <dt className="text-[#d8e1ea]">LOCAL BROWSER LOCATION</dt>
                <dd className="flex items-center gap-2">
                  <button
                    type="button"
                    onClick={() => setKeypadAxis('lat')}
                    className="border border-[#00bfff]/55 bg-black px-2 py-1 text-[11px] text-[#2ee8ff] hover:border-[#2ee8ff]"
                  >
                    EDIT LAT/LON
                  </button>
                  {localLocation && (
                    <button
                      type="button"
                      onClick={() => persistLocalLocation(null)}
                      className="border border-[#00bfff]/55 bg-black px-2 py-1 text-[11px] text-[#ff9a2e] hover:border-[#ff9a2e]"
                    >
                      CLEAR
                    </button>
                  )}
                </dd>
              </div>
            </dl>

            <div className="mt-3 space-y-1 text-[11px]">
              <div className="text-[#2ee8ff]">RECEIVE ONLY / NO AIS TRANSMISSIONS.</div>
              <div className="text-[#9c9e9c]">
                NO PUBLIC UPLOAD WITHOUT USER OPT-IN · TAPS ARE NOT APPLIED IN THIS BUILD.
              </div>
            </div>
          </section>
        </div>

        {/* Isolated Preview Controls (rendered ONLY in simulated preview mode) */}
        {isPreviewMode && ais && (
          <section className="border border-[#ff9a2e]/40 bg-[#110d06] p-4">
            <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#3a2a14] pb-2">
              <span className="text-xs font-semibold tracking-wider text-[#ff9a2e]">
                SIMULATED PREVIEW CONTROLS (ISOLATED FROM REAL HARDWARE)
              </span>
              <div className="flex flex-wrap gap-2">
                <button
                  type="button"
                  onClick={() => void onPreviewAisAction('set_demo_mode', { value: !ais.demo_mode })}
                  className={`min-h-[34px] border px-3 text-[11px] font-semibold ${
                    ais.demo_mode
                      ? 'border-[#6bff42] bg-[#102914] text-[#6bff42]'
                      : 'border-[#ff9a2e] bg-[#2a1508] text-[#ff9a2e]'
                  }`}
                >
                  DEMO MODE: {ais.demo_mode ? 'ON' : 'OFF (DISCONNECTED)'}
                </button>
                <button
                  type="button"
                  disabled={!ais.demo_mode || !ais.receiver_settled}
                  onClick={() => void onPreviewAisAction('inject_packet')}
                  className="min-h-[34px] border border-[#00bfff]/55 bg-black px-3 text-[11px] text-white hover:border-[#2ee8ff] disabled:opacity-40"
                >
                  INJECT PACKET
                </button>
                <button
                  type="button"
                  onClick={() => {
                    persistLocalLocation(null);
                    void onPreviewAisAction('reset_defaults');
                  }}
                  className="min-h-[34px] border border-[#00bfff]/55 bg-black px-3 text-[11px] text-[#9c9e9c] hover:text-white"
                >
                  RESET PREVIEW
                </button>
              </div>
            </div>

            <div className="mt-3 grid grid-cols-2 gap-2 sm:grid-cols-3 lg:grid-cols-6">
              {DEMO_SCENARIOS.map((sc) => (
                <button
                  key={sc.id}
                  type="button"
                  onClick={() => {
                    if (sc.id === 'no_receiver_location') persistLocalLocation(null);
                    void onPreviewAisAction('set_scenario', { value: sc.id });
                  }}
                  title={sc.hint}
                  className={`min-h-[42px] border px-2.5 py-1.5 text-left text-[11px] transition-colors ${
                    ais.demo_scenario === sc.id
                      ? 'border-[#6bff42] bg-[#102914] text-[#6bff42]'
                      : 'border-[#00bfff]/55 bg-black text-[#d8e1ea] hover:border-[#2ee8ff]'
                  }`}
                >
                  <div className="font-semibold">{sc.label}</div>
                </button>
              ))}
            </div>
          </section>
        )}

        {/* Firmware Integration Contract Handoff */}
        <section className="border border-[#00bfff]/55 bg-[#060b10] p-4 text-[11px] text-[#9c9e9c]">
          <div className="font-semibold text-white">
            VERIFIED FIRMWARE CONTRACT &amp; MISSING INTERFACES (`web_console.cpp` · `web_command.hpp`)
          </div>
          <div className="mt-2 grid grid-cols-1 gap-3 md:grid-cols-2">
            <div>
              <span className="font-semibold text-[#6bff42]">VERIFIED TODAY:</span> `GET /api/status`
              (device summary, `mode`, `volume`, `battery_percent`), `POST /api/action` (`open=home`
              etc., 1-slot `CommandSlot` returning `202 Accepted` = queued for 400 ms main-loop
              dispatch, or `409 Conflict` when busy). Native Tab5 AIS receiver runs simultaneously on
              `161.975 / 162.025 MHz` (`162.000 MHz` @ `240 kS/s`, `ais_receiver.hpp:11-13`).
            </div>
            <div>
              <span className="font-semibold text-[#ff9a2e]">MISSING FOR REAL HARDWARE WEB AIS:</span>{' '}
              `open=ais` in `web_command.hpp` (currently returns `400`), versioned `GET /api/capabilities`,
              `GET /api/ais` returning bounded `ais_ui::Snapshot` (`targets[&lt;=32]`, `messages[&lt;=16]`,
              `crc_ok[2]`, `crc_failed[2]`, `iq_drops`, `receiver_settled`), and `GET /api/location`
              exposing `receiver_location::Snapshot`.
            </div>
          </div>
          <div className="mt-3 flex flex-wrap gap-2">
            <button
              type="button"
              onClick={() => onNavigate('home')}
              className="min-h-[38px] border border-[#00bfff]/55 bg-black px-4 text-xs font-semibold text-white hover:border-[#2ee8ff]"
            >
              RETURN HOME
            </button>
          </div>
        </section>
      </div>
    );
  };

  return (
    <div className="mx-auto flex w-full max-w-[1440px] flex-col gap-3 pb-20 lg:pb-6">
      {/* Top AIS Header + Desktop 7-Tab Strip */}
      <header className="flex flex-wrap items-center justify-between gap-3 border border-[#00bfff]/55 bg-black px-3.5 py-2.5">
        <div className="flex flex-wrap items-baseline gap-x-3 gap-y-1 font-mono">
          <h1 className="orc-pixel text-lg font-bold tracking-wider text-[#2ee8ff]">AIS</h1>
          <span className="text-xs text-white orc-tabular">
            161.975 / 162.025 MHz · 240 kS/s
          </span>
          <span className="text-[11px] text-[#9c9e9c]">
            {isPreviewMode
              ? 'Simulated Preview · Example Maritime Data'
              : isHardwareOrUnverified
                ? 'Device (Capabilities Unverified) · No /api/ais Endpoint'
                : 'Disconnected'}
          </span>
        </div>

        <nav aria-label="AIS screens" className="hidden items-center gap-1 lg:flex">
          {AIS_TABS.map((tab) => {
            const selected = activeTab === tab.id;
            return (
              <button
                key={tab.id}
                type="button"
                onClick={() => setActiveTab(tab.id)}
                className={`min-h-[36px] whitespace-nowrap border px-3 font-mono text-xs font-semibold tracking-wider transition-colors ${
                  selected
                    ? 'border-[#6bff42] bg-[#0c1d10] text-[#6bff42]'
                    : 'border-[#00bfff]/55 bg-[#05090e] text-[#d8e1ea] hover:border-[#2ee8ff] hover:text-white'
                }`}
              >
                {tab.label}
              </button>
            );
          })}
        </nav>
      </header>

      {/* Native-style Context Titlebar + Honest Mode / Stale Disclosure */}
      <div className="flex flex-wrap items-center justify-between gap-2 border border-[#00bfff]/55 bg-black px-3.5 py-1.5 font-mono text-xs">
        <div className="flex flex-wrap items-center gap-x-3 gap-y-0.5">
          <span className="font-bold text-[#6bff42]">{activeTabMeta.label}</span>
          {isPreviewMode ? (
            <span className="font-semibold text-[#ff9a2e]">
              SIMULATED PREVIEW / TEST REPLAY DATA — NOT LIVE RF
            </span>
          ) : (
            <span className="text-[#9c9e9c]">{activeTabMeta.subtitle}</span>
          )}
        </div>
        <div className="text-[11px] text-[#9c9e9c] orc-tabular">
          {stale
            ? 'TELEMETRY STALE (>3.5s)'
            : status
              ? `DEVICE MODE: ${status.mode}`
              : 'WAITING FOR STATUS'}
        </div>
      </div>

      {/* Hardware / Disconnected Honest Banner (never falls back to simulated vessels!) */}
      {(isHardwareOrUnverified || isDisconnected) && (
        <div className="border border-[#ff9a2e]/60 bg-[#1a1106] px-3.5 py-2 font-mono text-xs text-[#ffd09b]">
          {isDisconnected
            ? 'Receiver connection lost. Cached/simulated AIS traffic is not substituted; waiting for device telemetry.'
            : 'Non-preview device mode (capabilities unverified): firmware `web_console.cpp` does not expose `/api/ais`, `/api/location`, or `open=ais` yet. Vessel list, message journal, and signal diagnostics remain empty rather than displaying fake traffic. You may still set a manual browser location for the map.'}
        </div>
      )}

      {/* Active AIS Screen */}
      {activeTab === 'map' && renderMapScreen()}
      {activeTab === 'targets' && renderTargetsScreen()}
      {activeTab === 'messages' && renderMessagesScreen()}
      {activeTab === 'protocol' && renderProtocolScreen()}
      {activeTab === 'signal' && renderSignalScreen()}
      {activeTab === 'events' && renderEventsScreen()}
      {activeTab === 'setup' && renderSetupScreen()}

      {/* Mobile / Tablet Bottom 7-Tab Scrollable Bar */}
      <nav
        aria-label="AIS mobile screens"
        className="fixed right-0 bottom-0 left-0 z-30 flex overflow-x-auto border-t border-[#00bfff]/55 bg-black lg:hidden"
      >
        {AIS_TABS.map((tab) => {
          const selected = activeTab === tab.id;
          return (
            <button
              key={tab.id}
              type="button"
              onClick={() => setActiveTab(tab.id)}
              className={`min-h-[46px] shrink-0 flex-1 whitespace-nowrap border-t-[3px] px-2.5 font-mono text-[11px] font-semibold ${
                selected
                  ? 'border-t-[#6bff42] bg-[#0c1d10] text-[#6bff42]'
                  : 'border-t-transparent text-[#9c9e9c]'
              }`}
            >
              {tab.label}
            </button>
          );
        })}
      </nav>

      {/* Manual Receiver Latitude / Longitude Coordinate Modal (reused from ADS-B) */}
      {keypadAxis && (
        <AdsbCoordinateKeypadModal
          axis={keypadAxis}
          initialValue={
            resolvedLocation.configured
              ? keypadAxis === 'lat'
                ? resolvedLocation.latitude
                : resolvedLocation.longitude
              : null
          }
          onSave={(val) => handleSaveCoordinate(keypadAxis, val)}
          onCancel={() => setKeypadAxis(null)}
        />
      )}
    </div>
  );
};
