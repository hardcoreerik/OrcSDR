import React, { useEffect, useMemo, useState } from 'react';
import {
  AdsbCoordinateKeypadModal,
  type AdsbCoordAxis,
} from '../components/adsb/AdsbCoordinateKeypadModal';
import { AdsbRadarMap } from '../components/adsb/AdsbRadarMap';
import type { AdsbCommandPayload } from '../services/api';
import type {
  AdsbAircraft,
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  PreviewState,
} from '../types/orcsdr';
import {
  appendAircraftTrails,
  filterAdsbAircraft,
  type AdsbBrowserFilter,
  type ReceiverLocationState,
  type TrailPoint,
} from '../utils/adsbGeoMap';

const LOCAL_LOC_STORAGE_KEY = 'orcsdr_adsb_local_location_v1';

function loadLocalLocation(): ReceiverLocationState | null {
  try {
    const raw = window.localStorage.getItem(LOCAL_LOC_STORAGE_KEY);
    if (!raw) return null;
    const parsed = JSON.parse(raw) as Partial<ReceiverLocationState>;
    if (
      parsed.configured &&
      typeof parsed.latitude === 'number' &&
      typeof parsed.longitude === 'number' &&
      Number.isFinite(parsed.latitude) &&
      Number.isFinite(parsed.longitude)
    ) {
      const src =
        parsed.source === 'browser_geolocation' ? 'browser_geolocation' : 'manual_local';
      return {
        configured: true,
        latitude: parsed.latitude,
        longitude: parsed.longitude,
        source: src,
        updatedAtMs: typeof parsed.updatedAtMs === 'number' ? parsed.updatedAtMs : null,
        accuracyMeters:
          typeof parsed.accuracyMeters === 'number' ? parsed.accuracyMeters : null,
      };
    }
  } catch {
    // Ignore storage read issues
  }
  return null;
}

type AdsbTab = 'radar' | 'list' | 'target' | 'stats' | 'settings';

const ADSB_TABS: Array<{ id: AdsbTab; label: string }> = [
  { id: 'radar', label: 'RADAR' },
  { id: 'list', label: 'LIST' },
  { id: 'target', label: 'TARGET' },
  { id: 'stats', label: 'STATS' },
  { id: 'settings', label: 'SETTINGS' },
];

interface AdsbDashboardPageProps {
  status: FirmwareStatus | null;
  preview: PreviewState | null;
  connectionMode: ConnectionMode;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewAdsbAction: (action: string, payload?: AdsbCommandPayload) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

function formatUtcTime(epochSec: number): string {
  if (!epochSec) return '--:--:--Z';
  const d = new Date(epochSec * 1000);
  const pad = (n: number) => String(n).padStart(2, '0');
  return `${pad(d.getUTCHours())}:${pad(d.getUTCMinutes())}:${pad(d.getUTCSeconds())}Z`;
}

function formatAltShort(ac: AdsbAircraft): string {
  if (!ac.has_altitude) return '--';
  if (ac.altitude_ft >= 1000) {
    return `${Math.round(ac.altitude_ft / 1000)}k`;
  }
  return `${ac.altitude_ft}`;
}

function formatVertRate(fpm: number): { value: string; label: string } {
  if (fpm > 120) return { value: `+${fpm} fpm`, label: 'CLIMBING' };
  if (fpm < -120) return { value: `${fpm} fpm`, label: 'DESCENDING' };
  return { value: `${fpm >= 0 ? '+' : ''}${fpm} fpm`, label: 'LEVEL' };
}

function signalBarCount(dbfs: number, maxBars: number): number {
  if (!Number.isFinite(dbfs) || dbfs <= -88) return 0;
  const norm = Math.max(0, Math.min(1, (dbfs + 90) / 75));
  return Math.max(1, Math.min(maxBars, Math.round(norm * maxBars)));
}

const PlaneSilhouette: React.FC<{ headingDeg?: number; color?: string; size?: number }> = ({
  headingDeg = 0,
  color = '#6bff42',
  size = 44,
}) => (
  <svg
    width={size}
    height={size}
    viewBox="-14 -14 28 28"
    aria-hidden="true"
    className="shrink-0"
  >
    <g transform={`rotate(${headingDeg})`}>
      <path
        d="M 0 -11 L 2.2 -3.5 L 11 1.8 L 11 4.2 L 2.2 1.6 L 1.7 7.8 L 5 9.8 L 5 11.4 L 0 10 L -5 11.4 L -5 9.8 L -1.7 7.8 L -2.2 1.6 L -11 4.2 L -11 1.8 L -2.2 -3.5 Z"
        fill={color}
      />
    </g>
  </svg>
);

export const AdsbDashboardPage: React.FC<AdsbDashboardPageProps> = ({
  status,
  preview,
  connectionMode,
  onPreviewAdsbAction,
  onNavigate,
}) => {
  const [activeTab, setActiveTab] = useState<AdsbTab>('radar');
  const [keypadAxis, setKeypadAxis] = useState<AdsbCoordAxis | null>(null);
  const [localLocation, setLocalLocation] = useState<ReceiverLocationState | null>(loadLocalLocation);
  const [geoBusy, setGeoBusy] = useState(false);
  const [geoError, setGeoError] = useState<string | null>(null);
  const [trails, setTrails] = useState<Map<number, TrailPoint[]>>(() => new Map());
  const [filter, setFilter] = useState<AdsbBrowserFilter>({
    query: '',
    minAltitudeFt: 0,
    hideStale: false,
  });

  const isHardware = connectionMode === 'hardware';
  const sim = connectionMode === 'simulated' ? (preview?.adsb ?? null) : null;
  const simControlsDisabled = isHardware || !sim;

  const rawAircraft = useMemo(() => (sim ? sim.aircraft : []), [sim]);
  const aircraft = useMemo(() => filterAdsbAircraft(rawAircraft, filter), [rawAircraft, filter]);

  // Accumulate bounded browser-side aircraft track trails (paused when hidden or disconnected)
  useEffect(() => {
    if (connectionMode === 'disconnected' || rawAircraft.length === 0) {
      if (connectionMode === 'disconnected') setTrails(new Map());
      return;
    }
    if (typeof document !== 'undefined' && document.hidden) return;
    setTrails((prev) => appendAircraftTrails(prev, rawAircraft));
  }, [rawAircraft, connectionMode]);

  // Resolve honest receiver location:
  // 1) Verified device telemetry (none exists in firmware web_console.cpp yet)
  // 2) User-selected local manual or browser geolocation override
  // 3) In simulated preview ONLY: simulated preview coordinates (explicitly labeled)
  // 4) Otherwise: unset (never substitutes hardcoded Eugene, OR as actual hardware location)
  const resolvedLocation = useMemo<ReceiverLocationState>(() => {
    if (localLocation?.configured) return localLocation;
    if (sim && sim.settings.location_configured) {
      return {
        configured: true,
        latitude: sim.settings.latitude,
        longitude: sim.settings.longitude,
        source: 'simulated_preview',
        updatedAtMs: Date.now(),
        accuracyMeters: null,
      };
    }
    return {
      configured: false,
      latitude: 0,
      longitude: 0,
      source: 'unset',
      updatedAtMs: null,
      accuracyMeters: null,
    };
  }, [localLocation, sim]);

  const persistLocalLocation = (next: ReceiverLocationState | null) => {
    setLocalLocation(next);
    try {
      if (next) {
        window.localStorage.setItem(LOCAL_LOC_STORAGE_KEY, JSON.stringify(next));
      } else {
        window.localStorage.removeItem(LOCAL_LOC_STORAGE_KEY);
      }
    } catch {
      // Ignore storage errors
    }
  };

  // Browser Geolocation: invoked ONLY on explicit user click & permission
  const handleRequestBrowserGeolocation = () => {
    setGeoError(null);
    if (typeof navigator === 'undefined' || !navigator.geolocation) {
      setGeoError('Geolocation API is not supported by this browser.');
      return;
    }
    setGeoBusy(true);
    navigator.geolocation.getCurrentPosition(
      (pos) => {
        setGeoBusy(false);
        const lat = Number(pos.coords.latitude.toFixed(6));
        const lon = Number(pos.coords.longitude.toFixed(6));
        persistLocalLocation({
          configured: true,
          latitude: lat,
          longitude: lon,
          source: 'browser_geolocation',
          updatedAtMs: Date.now(),
          accuracyMeters: Number.isFinite(pos.coords.accuracy) ? pos.coords.accuracy : null,
        });
        if (sim && !simControlsDisabled) {
          void onPreviewAdsbAction('location_set', { latitude: lat, longitude: lon });
        }
      },
      (err) => {
        setGeoBusy(false);
        setGeoError(err.message || 'Location permission denied or unavailable.');
      },
      { enableHighAccuracy: false, timeout: 8000, maximumAge: 60000 },
    );
  };

  const selectedAircraft = useMemo<AdsbAircraft | null>(() => {
    if (!sim || aircraft.length === 0) return null;
    return aircraft.find((a) => a.icao === sim.selected_icao) ?? aircraft[0];
  }, [aircraft, sim]);

  // 12-bin altitude distribution (5,000 ft buckets 0..60,000 ft) matching adsb_dashboard.cpp:549-560
  const altitudeBins = useMemo(() => {
    const bins = new Array<number>(12).fill(0);
    for (const ac of aircraft) {
      if (!ac.has_altitude) continue;
      const idx = Math.max(0, Math.min(11, Math.floor(ac.altitude_ft / 5000)));
      bins[idx] += 1;
    }
    return bins;
  }, [aircraft]);
  const maxAltBin = Math.max(1, ...altitudeBins);

  const strongestDbfs = sim
    ? sim.strongest_signal_dbfs
    : typeof status?.signal_dbfs === 'number'
      ? status.signal_dbfs
      : -92;
  const receiving = sim ? sim.receiving : Boolean(status?.receiving);
  const atcListening = sim?.atc_listening ?? false;
  const sampleRateLabel =
    status?.effective_sps
      ? `${(status.effective_sps / 1_000_000).toFixed(3)} MS/s`
      : sim
        ? `${(sim.effective_sps / 1_000_000).toFixed(3)} MS/s`
        : '2.048 MS/s';

  const freqMhz = status?.frequency_hz
    ? (status.frequency_hz / 1_000_000).toFixed(3)
    : sim
      ? (sim.frequency_hz / 1_000_000).toFixed(3)
      : '1090.000';

  const handleSaveCoordinate = (value: number) => {
    const axis = keypadAxis;
    setKeypadAxis(null);
    if (!axis) return;
    const baseLat = resolvedLocation.configured ? resolvedLocation.latitude : 0;
    const baseLon = resolvedLocation.configured ? resolvedLocation.longitude : 0;
    const nextLat = axis === 'lat' ? value : baseLat;
    const nextLon = axis === 'lon' ? value : baseLon;
    persistLocalLocation({
      configured: true,
      latitude: nextLat,
      longitude: nextLon,
      source: 'manual_local',
      updatedAtMs: Date.now(),
      accuracyMeters: null,
    });
    if (sim && !simControlsDisabled) {
      void onPreviewAdsbAction('location_set', {
        latitude: nextLat,
        longitude: nextLon,
      });
    }
  };

  const renderLockButton = (ac: AdsbAircraft | null) => {
    if (!ac || !sim) return null;
    const isStale = ac.stale;
    const isLocked = sim.locked;
    const label = isStale ? 'STALE' : isLocked ? 'LOCKED' : 'LOCK';
    const cls = isStale
      ? 'border-[#ff9a2e] bg-[#2a1906] text-[#ff9a2e]'
      : isLocked
        ? 'border-[#009eff] bg-[#081d2e] text-[#009eff]'
        : 'border-[#00bfff]/55 bg-black text-white hover:border-[#009eff]';
    return (
      <button
        type="button"
        disabled={simControlsDisabled}
        onClick={() => void onPreviewAdsbAction('lock_toggle')}
        className={`min-h-[36px] whitespace-nowrap border px-3 font-mono text-xs font-semibold tracking-wider disabled:cursor-not-allowed disabled:opacity-45 ${cls}`}
      >
        {label}
      </button>
    );
  };

  const renderAtcButton = (compact = false) => {
    if (!sim) {
      return (
        <button
          type="button"
          disabled
          className="min-h-[42px] w-full whitespace-nowrap border border-[#00bfff]/55 bg-[#0b1118] px-3 font-mono text-xs font-semibold tracking-wider text-[#9c9e9c] opacity-55"
        >
          ATC AUDIO · FIRMWARE API PENDING
        </button>
      );
    }
    if (sim.atc_listening) {
      return (
        <button
          type="button"
          disabled={simControlsDisabled}
          onClick={() => void onPreviewAdsbAction('atc_resume')}
          className="min-h-[42px] w-full whitespace-nowrap border border-[#009eff] bg-[#082238] px-3 font-mono text-xs font-semibold tracking-wider text-[#009eff] hover:bg-[#0c2f4d] disabled:opacity-45"
        >
          RESUME ADS-B
        </button>
      );
    }
    if (!sim.faa_aviation_installed || sim.settings.atc_frequency_hz === 0) {
      return (
        <button
          type="button"
          disabled
          className="min-h-[42px] w-full whitespace-nowrap border border-[#00bfff]/55 bg-[#0b1118] px-3 font-mono text-xs font-semibold tracking-wider text-[#9c9e9c] opacity-60"
        >
          ATC DATA NOT INSTALLED
        </button>
      );
    }
    const atcMhz = (sim.settings.atc_frequency_hz / 1_000_000).toFixed(3);
    const label = compact
      ? `LISTEN MANUALLY (${atcMhz})`
      : `LISTEN ${sim.settings.atc_label} ${atcMhz}`;
    return (
      <button
        type="button"
        disabled={simControlsDisabled}
        onClick={() => void onPreviewAdsbAction('atc_listen')}
        className="min-h-[42px] w-full whitespace-nowrap border border-[#00bfff]/55 bg-[#0d1824] px-3 font-mono text-xs font-semibold tracking-wider text-[#6bff42] hover:border-[#6bff42] hover:bg-[#112618] disabled:opacity-45"
      >
        {label}
      </button>
    );
  };

  // ---- Screen 1: RADAR (adsb_dashboard.cpp:434-562) ----
  const renderRadarScreen = () => {
    const fiveBars = signalBarCount(strongestDbfs, 5);
    const twelveBars = signalBarCount(strongestDbfs, 12);
    const posPerMin = sim ? Math.round(sim.message_rate * 2.4) : 0;

    return (
      <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
        {/* Left Column: STATUS + STATS */}
        <div className="flex flex-col gap-3 lg:col-span-3">
          {/* STATUS card */}
          <section className="border border-[#00bfff]/55 bg-black p-3">
            <div className="border-b border-[#00bfff]/55 pb-1.5 font-mono text-xs font-semibold tracking-wider text-[#9c9e9c]">
              STATUS
            </div>
            <div className="mt-2.5 flex items-baseline justify-between">
              <span className="font-mono text-[11px] text-[#9c9e9c]">RECEIVER</span>
              <span
                className={`font-mono text-sm font-bold tracking-wider ${
                  atcListening
                    ? 'text-[#009eff]'
                    : receiving
                      ? 'text-[#6bff42]'
                      : 'text-[#ff9a2e]'
                }`}
              >
                {atcListening ? 'ATC AUDIO' : receiving ? 'RECEIVING' : 'WAITING'}
              </span>
            </div>

            {/* 5-bar SIGNAL indicator */}
            <div className="mt-3 flex items-center justify-between">
              <span className="font-mono text-[11px] text-[#9c9e9c]">SIGNAL</span>
              <div className="flex items-end gap-1">
                {[0, 1, 2, 3, 4].map((idx) => (
                  <span
                    key={idx}
                    style={{ height: `${8 + idx * 3}px` }}
                    className={`w-1.5 ${
                      idx < fiveBars ? 'bg-[#6bff42]' : 'bg-[#1a2733]'
                    }`}
                  />
                ))}
                <span className="ml-1.5 font-mono text-xs font-semibold text-white">
                  {fiveBars >= 2 ? 'GOOD' : '--'}
                </span>
              </div>
            </div>

            <button
              type="button"
              disabled={simControlsDisabled}
              onClick={() => void onPreviewAdsbAction('labels_toggle')}
              className={`mt-3 min-h-[40px] w-full whitespace-nowrap border font-mono text-xs font-semibold tracking-wider disabled:cursor-not-allowed disabled:opacity-45 ${
                sim?.labels_enabled
                  ? 'border-[#009eff] bg-[#081d2e] text-[#009eff]'
                  : 'border-[#00bfff]/55 bg-black text-[#9c9e9c] hover:text-white'
              }`}
            >
              {sim?.labels_enabled ? 'LABELS ON' : 'LABELS OFF'}
            </button>
          </section>

          {/* STATS summary card */}
          <section className="border border-[#00bfff]/55 bg-black p-3">
            <div className="border-b border-[#00bfff]/55 pb-1.5 font-mono text-xs font-semibold tracking-wider text-[#9c9e9c]">
              STATS
            </div>
            <dl className="mt-2 space-y-2 font-mono text-xs orc-tabular">
              <div className="flex justify-between">
                <dt className="text-[#9c9e9c]">AIRCRAFT</dt>
                <dd className="font-semibold text-[#6bff42]">{sim ? sim.aircraft_count : '--'}</dd>
              </div>
              <div className="flex justify-between">
                <dt className="text-[#9c9e9c]">MESSAGES</dt>
                <dd className="font-semibold text-white">
                  {sim ? sim.total_messages.toLocaleString() : '--'}
                </dd>
              </div>
              <div className="flex justify-between">
                <dt className="text-[#9c9e9c]">MSG / SEC</dt>
                <dd className="font-semibold text-[#009eff]">
                  {sim ? sim.message_rate.toFixed(1) : '--'}
                </dd>
              </div>
              <div className="flex justify-between">
                <dt className="text-[#9c9e9c]">RANGE</dt>
                <dd className="font-semibold text-white">
                  {sim ? `${sim.settings.radar_range_nm} NM` : '--'}
                </dd>
              </div>
              <div className="flex justify-between">
                <dt className="text-[#9c9e9c]">DROPS</dt>
                <dd className="font-semibold text-white">
                  {sim ? `${sim.usb_overruns} / ${sim.consumer_drops}` : '--'}
                </dd>
              </div>
            </dl>
          </section>
        </div>

        {/* Center Column: LIVE TRAFFIC Map + Bottom Telemetry Strip */}
        <div className="flex flex-col gap-3 lg:col-span-6">
          <AdsbRadarMap
            location={resolvedLocation}
            rangeNm={sim ? sim.settings.radar_range_nm : 25}
            labelsEnabled={sim ? sim.labels_enabled : true}
            offlineMapInstalled={sim ? sim.offline_map_installed : false}
            isSimulatedData={Boolean(sim)}
            aircraft={aircraft}
            trails={trails}
            selectedIcao={sim ? sim.selected_icao : 0}
            filter={filter}
            onFilterChange={setFilter}
            disabled={simControlsDisabled}
            onSelectAircraft={(icao) => void onPreviewAdsbAction('select_icao', { value: icao })}
            onZoomIn={() => void onPreviewAdsbAction('zoom_in')}
            onZoomOut={() => void onPreviewAdsbAction('zoom_out')}
            onOpenLocationEdit={() => setKeypadAxis('lat')}
            onRequestBrowserGeolocation={handleRequestBrowserGeolocation}
            geoBusy={geoBusy}
            geoError={geoError}
          />

          {/* Bottom Telemetry Strip matching adsb_dashboard.cpp:536-561 */}
          <div className="grid grid-cols-1 gap-3 sm:grid-cols-3">
            {/* SIGNAL LEVEL (12 bars: 0-6 green, 7-11 blue) */}
            <div className="border border-[#00bfff]/55 bg-black p-2.5">
              <div className="flex items-center justify-between font-mono text-[10px] text-[#9c9e9c]">
                <span>SIGNAL LEVEL</span>
                <span className="text-white orc-tabular">{strongestDbfs.toFixed(1)} dBFS</span>
              </div>
              <div className="mt-2 flex h-9 items-end gap-1">
                {Array.from({ length: 12 }, (_, idx) => {
                  const active = idx < twelveBars;
                  const barColor = idx < 7 ? 'bg-[#6bff42]' : 'bg-[#009eff]';
                  return (
                    <div
                      key={idx}
                      style={{ height: `${28 + idx * 6}%` }}
                      className={`flex-1 ${active ? barColor : 'bg-[#14202c]'}`}
                    />
                  );
                })}
              </div>
            </div>

            {/* POSITIONS / MIN */}
            <div className="flex flex-col justify-between border border-[#00bfff]/55 bg-black p-2.5">
              <span className="font-mono text-[10px] text-[#9c9e9c]">POSITIONS / MIN</span>
              <div className="mt-1 font-mono text-2xl font-bold text-[#009eff] orc-tabular">
                {sim ? posPerMin : '--'}
              </div>
              <span className="font-mono text-[10px] text-[#9c9e9c]">
                {atcListening ? 'PAUSED FOR ATC' : 'SIMULATED CPR FIXES'}
              </span>
            </div>

            {/* ALTITUDE DISTRIBUTION (12 bins x 5,000 ft) */}
            <div className="border border-[#00bfff]/55 bg-black p-2.5">
              <div className="flex items-center justify-between font-mono text-[10px] text-[#9c9e9c]">
                <span>ALTITUDE DIST</span>
                <span>0–60k ft</span>
              </div>
              <div className="mt-2 flex h-9 items-end gap-1">
                {altitudeBins.map((count, idx) => (
                  <div
                    key={idx}
                    title={`${idx * 5}k–${(idx + 1) * 5}k ft: ${count}`}
                    style={{
                      height: count > 0 ? `${Math.max(18, (count / maxAltBin) * 100)}%` : '10%',
                    }}
                    className={`flex-1 ${count > 0 ? 'bg-[#009eff]' : 'bg-[#14202c]'}`}
                  />
                ))}
              </div>
            </div>
          </div>
        </div>

        {/* Right Column: Compact AIRCRAFT LIST (kVisibleAircraft = 6) */}
        <section className="flex flex-col border border-[#00bfff]/55 bg-black lg:col-span-3">
          <div className="flex items-center justify-between border-b border-[#00bfff]/55 px-3 py-2 font-mono text-xs">
            <span className="font-semibold tracking-wider text-white">AIRCRAFT LIST</span>
            <span className="text-[#6bff42] orc-tabular">
              {sim ? `${sim.aircraft_count} RECEIVED` : '0 RECEIVED'}
            </span>
          </div>

          <div className="grid grid-cols-12 border-b border-[#00bfff]/55 bg-[#060b10] px-2.5 py-1.5 font-mono text-[10px] text-[#9c9e9c]">
            <span className="col-span-4">CALLSIGN</span>
            <span className="col-span-3 text-right">ALT</span>
            <span className="col-span-2 text-right">SPD</span>
            <span className="col-span-3 text-right">DIST</span>
          </div>

          {aircraft.length === 0 ? (
            <div className="flex flex-1 flex-col items-center justify-center p-6 text-center font-mono">
              <span className="text-xs font-semibold text-[#9c9e9c]">SEARCHING</span>
              <span className="mt-1 text-[11px] text-[#6d7680]">
                {isHardware
                  ? 'Live aircraft telemetry API not yet in firmware'
                  : 'No aircraft in the last 60 seconds'}
              </span>
            </div>
          ) : (
            <div className="divide-y divide-[#18232e]">
              {aircraft.map((ac) => {
                const isSelected = ac.icao === sim?.selected_icao;
                return (
                  <button
                    key={ac.icao}
                    type="button"
                    onClick={() => void onPreviewAdsbAction('select_icao', { value: ac.icao })}
                    onDoubleClick={() => setActiveTab('target')}
                    className={`grid w-full grid-cols-12 items-center px-2.5 py-2.5 text-left font-mono text-xs transition-colors orc-tabular ${
                      isSelected
                        ? 'bg-[#103410] text-white'
                        : 'bg-transparent text-white hover:bg-[#0d1722]'
                    }`}
                  >
                    <span
                      className={`col-span-4 truncate font-semibold ${
                        ac.stale ? 'text-[#ff9a2e]' : isSelected ? 'text-[#6bff42]' : 'text-white'
                      }`}
                    >
                      {ac.callsign}
                    </span>
                    <span className="col-span-3 text-right text-[#d8e1ea]">
                      {formatAltShort(ac)}
                    </span>
                    <span className="col-span-2 text-right text-[#9c9e9c]">
                      {ac.has_speed ? ac.speed_kts : '--'}
                    </span>
                    <span className="col-span-3 text-right text-[#009eff]">
                      {sim?.settings.location_configured && ac.has_position
                        ? `${ac.range_nm.toFixed(0)} NM`
                        : '--'}
                    </span>
                  </button>
                );
              })}
            </div>
          )}

          {selectedAircraft && (
            <div className="mt-auto border-t border-[#00bfff]/55 bg-[#060b10] p-2.5">
              <div className="flex items-center justify-between gap-2">
                <div className="min-w-0 font-mono">
                  <div className="truncate text-xs font-semibold text-[#6bff42]">
                    {selectedAircraft.callsign}
                  </div>
                  <div className="truncate text-[10px] text-[#9c9e9c]">
                    {selectedAircraft.type} · {selectedAircraft.icao_hex}
                  </div>
                </div>
                <button
                  type="button"
                  onClick={() => setActiveTab('target')}
                  className="min-h-[36px] shrink-0 whitespace-nowrap border border-[#009eff] bg-[#081d2e] px-2.5 font-mono text-[11px] font-semibold text-[#009eff] hover:bg-[#0d2c46]"
                >
                  TARGET
                </button>
              </div>
            </div>
          )}
        </section>
      </div>
    );
  };

  // ---- Screen 2: LIST (adsb_dashboard.cpp:564-605 + draw_selected_summary 374-425) ----
  const renderListScreen = () => (
    <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
      {/* Left 8 cols: Tracked Aircraft Table */}
      <section className="overflow-hidden border border-[#00bfff]/55 bg-black lg:col-span-8">
        <div className="flex items-center justify-between border-b border-[#00bfff]/55 px-3 py-2 font-mono text-xs">
          <span className="font-semibold tracking-wider text-white">TRACKED AIRCRAFT</span>
          <span className="text-[#9c9e9c] orc-tabular">
            {sim ? `${sim.visible_count} SHOWN / ${sim.aircraft_count} ACTIVE` : '0 SHOWN'}
          </span>
        </div>

        <div className="overflow-x-auto">
          <table className="w-full min-w-[600px] border-collapse font-mono text-xs orc-tabular">
            <thead>
              <tr className="border-b border-[#00bfff]/55 bg-[#060b10] text-left text-[10px] text-[#9c9e9c]">
                <th className="px-3 py-2 font-medium">CALLSIGN</th>
                <th className="px-3 py-2 font-medium">TAIL / REG</th>
                <th className="px-3 py-2 font-medium">TYPE</th>
                <th className="px-3 py-2 text-right font-medium">ALTITUDE</th>
                <th className="px-3 py-2 text-right font-medium">SPEED</th>
                <th className="px-3 py-2 text-right font-medium">RANGE</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-[#18232e]">
              {aircraft.length === 0 ? (
                <tr>
                  <td colSpan={6} className="px-4 py-10 text-center text-[#9c9e9c]">
                    <div className="text-sm font-semibold text-white">SEARCHING</div>
                    <div className="mt-1 text-xs">
                      {isHardware
                        ? 'Live aircraft tracks are not exposed by firmware web_console.cpp yet.'
                        : 'No aircraft in the last 60 seconds'}
                    </div>
                  </td>
                </tr>
              ) : (
                aircraft.map((ac) => {
                  const isSelected = ac.icao === sim?.selected_icao;
                  return (
                    <tr
                      key={ac.icao}
                      onClick={() => void onPreviewAdsbAction('select_icao', { value: ac.icao })}
                      className={`cursor-pointer transition-colors ${
                        isSelected ? 'bg-[#103410]' : 'hover:bg-[#0d1722]'
                      }`}
                    >
                      <td className="px-3 py-2.5">
                        <div
                          className={`font-semibold ${
                            ac.stale
                              ? 'text-[#ff9a2e]'
                              : isSelected
                                ? 'text-[#6bff42]'
                                : 'text-white'
                          }`}
                        >
                          {ac.callsign}
                          {ac.stale ? ' · STALE' : ''}
                        </div>
                        <div className="truncate text-[10px] text-[#9c9e9c]">{ac.owner}</div>
                      </td>
                      <td className="px-3 py-2.5">
                        <div className="text-white">{ac.registration || '--'}</div>
                        <div className="text-[10px] text-[#9c9e9c]">{ac.icao_hex}</div>
                      </td>
                      <td className="px-3 py-2.5 text-[#d8e1ea]">{ac.type}</td>
                      <td className="px-3 py-2.5 text-right text-white">
                        {ac.has_altitude ? `${ac.altitude_ft.toLocaleString()} ft` : '--'}
                      </td>
                      <td className="px-3 py-2.5 text-right text-white">
                        {ac.has_speed ? `${ac.speed_kts} kts` : '--'}
                      </td>
                      <td className="px-3 py-2.5 text-right text-[#009eff]">
                        {sim?.settings.location_configured && ac.has_position
                          ? `${ac.range_nm.toFixed(1)} NM`
                          : '--'}
                      </td>
                    </tr>
                  );
                })
              )}
            </tbody>
          </table>
        </div>
      </section>

      {/* Right 4 cols: Selected Summary Card matching draw_selected_summary (374-425) */}
      <section className="flex flex-col border border-[#00bfff]/55 bg-black p-3.5 lg:col-span-4">
        {!selectedAircraft ? (
          <div className="flex flex-1 flex-col items-center justify-center py-12 text-center font-mono">
            <span className="text-sm font-semibold text-white">SEARCHING</span>
            <span className="mt-1 text-xs text-[#9c9e9c]">
              No aircraft in the last 60 seconds
            </span>
          </div>
        ) : (
          <>
            <div className="flex items-start justify-between gap-2 border-b border-[#00bfff]/55 pb-3">
              <div className="min-w-0">
                <h2
                  className={`truncate font-mono text-xl font-bold ${
                    selectedAircraft.stale ? 'text-[#ff9a2e]' : 'text-[#6bff42]'
                  }`}
                >
                  {selectedAircraft.callsign}
                </h2>
                <p className="mt-0.5 truncate font-mono text-[11px] text-[#9c9e9c]">
                  {selectedAircraft.registration || 'UNREGISTERED'} · ICAO{' '}
                  {selectedAircraft.icao_hex}
                </p>
              </div>
              {renderLockButton(selectedAircraft)}
            </div>

            <div className="mt-3 flex items-center gap-3 border-b border-[#00bfff]/55 pb-3">
              <div className="flex h-12 w-12 items-center justify-center border border-[#00bfff]/55 bg-black">
                <PlaneSilhouette
                  headingDeg={selectedAircraft.heading_deg}
                  color={selectedAircraft.stale ? '#ff9a2e' : '#009eff'}
                  size={34}
                />
              </div>
              <div className="min-w-0 font-mono">
                <div className="truncate text-xs font-semibold text-white">
                  {selectedAircraft.type}
                </div>
                <div className="truncate text-[11px] text-[#9c9e9c]">{selectedAircraft.owner}</div>
              </div>
            </div>

            <dl className="mt-3 space-y-2 font-mono text-xs orc-tabular">
              <div className="flex justify-between">
                <dt className="text-[#9c9e9c]">ALTITUDE</dt>
                <dd className="text-white">
                  {selectedAircraft.altitude_ft.toLocaleString()} ft (FL
                  {Math.round(selectedAircraft.altitude_ft / 100)})
                </dd>
              </div>
              <div className="flex justify-between">
                <dt className="text-[#9c9e9c]">SPEED</dt>
                <dd className="text-white">{selectedAircraft.speed_kts} kts</dd>
              </div>
              <div className="flex justify-between">
                <dt className="text-[#9c9e9c]">RANGE / BEARING</dt>
                <dd className="text-[#009eff]">
                  {sim?.settings.location_configured
                    ? `${selectedAircraft.range_nm.toFixed(1)} NM / ${String(
                        selectedAircraft.bearing_deg,
                      ).padStart(3, '0')}°`
                    : '--'}
                </dd>
              </div>
              <div className="flex justify-between">
                <dt className="text-[#9c9e9c]">VERT RATE</dt>
                <dd className="text-white">
                  {formatVertRate(selectedAircraft.vertical_rate_fpm).value}
                </dd>
              </div>
              <div className="flex justify-between">
                <dt className="text-[#9c9e9c]">LAST SEEN</dt>
                <dd className={selectedAircraft.stale ? 'text-[#ff9a2e]' : 'text-[#6bff42]'}>
                  {selectedAircraft.stale ? 'STALE' : 'LIVE'} ·{' '}
                  {formatUtcTime(selectedAircraft.last_seen_utc)}
                </dd>
              </div>
              <div className="flex items-center justify-between">
                <dt className="text-[#9c9e9c]">SOURCE</dt>
                <dd className="flex items-center gap-2 text-white">
                  <span className="flex items-end gap-0.5">
                    {[0, 1, 2, 3].map((idx) => (
                      <span
                        key={idx}
                        style={{ height: `${6 + idx * 3}px` }}
                        className={`w-1 ${
                          idx < signalBarCount(selectedAircraft.signal_dbfs, 4)
                            ? 'bg-[#6bff42]'
                            : 'bg-[#1a2733]'
                        }`}
                      />
                    ))}
                  </span>
                  <span>ADS-B 1090</span>
                </dd>
              </div>
            </dl>

            <button
              type="button"
              onClick={() => setActiveTab('target')}
              className="mt-4 min-h-[42px] w-full whitespace-nowrap border border-[#009eff] bg-[#081d2e] font-mono text-xs font-semibold tracking-wider text-[#009eff] hover:bg-[#0d2e49]"
            >
              OPEN TARGET DETAILS
            </button>
          </>
        )}
      </section>
    </div>
  );

  // ---- Screen 3: TARGET (adsb_dashboard.cpp:607-698) ----
  const renderTargetScreen = () => {
    if (!selectedAircraft || !sim) {
      return (
        <section className="border border-[#00bfff]/55 bg-black p-8 text-center font-mono">
          <div className="text-sm font-semibold text-white">NO TARGET SELECTED</div>
          <p className="mt-1 text-xs text-[#9c9e9c]">
            {isHardware
              ? 'Live Mode-S target telemetry is not yet exposed by Tab5 firmware HTTP routes.'
              : 'Select an aircraft from RADAR or LIST to inspect full flight telemetry.'}
          </p>
        </section>
      );
    }

    const vert = formatVertRate(selectedAircraft.vertical_rate_fpm);
    const tenBars = signalBarCount(selectedAircraft.signal_dbfs, 10);
    const speedKmh = Math.round(selectedAircraft.speed_kts * 1.852);
    const rangeKm = (selectedAircraft.range_nm * 1.852).toFixed(1);

    return (
      <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
        {/* Left 5 cols: Identity Card */}
        <section className="flex flex-col border border-[#00bfff]/55 bg-black p-4 lg:col-span-5">
          <div className="flex items-start justify-between gap-2 border-b border-[#00bfff]/55 pb-3">
            <div className="min-w-0">
              <h2
                className={`truncate font-mono text-2xl font-bold tracking-tight ${
                  selectedAircraft.stale ? 'text-[#ff9a2e]' : 'text-[#6bff42]'
                }`}
              >
                {selectedAircraft.callsign}
              </h2>
              <p className="mt-0.5 truncate font-mono text-xs text-[#9c9e9c]">
                {selectedAircraft.owner}
              </p>
            </div>
            {renderLockButton(selectedAircraft)}
          </div>

          <dl className="mt-3 divide-y divide-[#18232e] font-mono text-xs">
            <div className="flex justify-between gap-3 py-2">
              <dt className="text-[#9c9e9c]">REGISTRATION</dt>
              <dd className="text-right text-white">{selectedAircraft.registration || '--'}</dd>
            </div>
            <div className="flex justify-between gap-3 py-2">
              <dt className="text-[#9c9e9c]">ICAO (HEX)</dt>
              <dd className="text-right text-[#009eff]">{selectedAircraft.icao_hex}</dd>
            </div>
            <div className="flex justify-between gap-3 py-2">
              <dt className="text-[#9c9e9c]">MODE-S</dt>
              <dd className="text-right text-white">DF17 / 1090ES (SIM)</dd>
            </div>
            <div className="flex justify-between gap-3 py-2">
              <dt className="text-[#9c9e9c]">AIRCRAFT</dt>
              <dd className="text-right text-white">{selectedAircraft.type}</dd>
            </div>
            <div className="flex justify-between gap-3 py-2">
              <dt className="text-[#9c9e9c]">OWNER / OPERATOR</dt>
              <dd className="truncate text-right text-white">{selectedAircraft.owner}</dd>
            </div>
          </dl>

          {/* Large Plane Silhouette */}
          <div className="my-4 flex items-center justify-center border border-[#1a2633] bg-black py-4">
            <PlaneSilhouette
              headingDeg={selectedAircraft.heading_deg}
              color={selectedAircraft.stale ? '#ff9a2e' : '#6bff42'}
              size={64}
            />
          </div>

          {/* ATC Listen / Resume Button matching adsb_dashboard.cpp:633-642 */}
          <div className="mt-auto">{renderAtcButton(false)}</div>
        </section>

        {/* Right 7 cols: 3x3 Metric Grid + Bottom Signal / Show On Map Bar */}
        <div className="flex flex-col gap-3 lg:col-span-7">
          <div className="grid grid-cols-1 gap-2.5 sm:grid-cols-3">
            <div className="border border-[#00bfff]/55 bg-black p-3 font-mono orc-tabular">
              <div className="text-[10px] text-[#9c9e9c]">ALTITUDE</div>
              <div className="mt-1 text-lg font-bold text-white">
                {selectedAircraft.altitude_ft.toLocaleString()} ft
              </div>
              <div className="text-[11px] text-[#009eff]">
                FL{Math.round(selectedAircraft.altitude_ft / 100)}
              </div>
            </div>

            <div className="border border-[#00bfff]/55 bg-black p-3 font-mono orc-tabular">
              <div className="text-[10px] text-[#9c9e9c]">SPEED</div>
              <div className="mt-1 text-lg font-bold text-white">
                {selectedAircraft.speed_kts} kts
              </div>
              <div className="text-[11px] text-[#9c9e9c]">{speedKmh} km/h</div>
            </div>

            <div className="border border-[#00bfff]/55 bg-black p-3 font-mono orc-tabular">
              <div className="text-[10px] text-[#9c9e9c]">HEADING</div>
              <div className="mt-1 text-lg font-bold text-white">
                {String(selectedAircraft.heading_deg).padStart(3, '0')}°
              </div>
              <div className="text-[11px] text-[#9c9e9c]">TRACK TRUE</div>
            </div>

            <div className="border border-[#00bfff]/55 bg-black p-3 font-mono orc-tabular">
              <div className="text-[10px] text-[#9c9e9c]">VERTICAL RATE</div>
              <div className="mt-1 text-lg font-bold text-white">{vert.value}</div>
              <div className="text-[11px] text-[#6bff42]">{vert.label}</div>
            </div>

            <div className="border border-[#00bfff]/55 bg-black p-3 font-mono orc-tabular">
              <div className="text-[10px] text-[#9c9e9c]">RANGE</div>
              <div className="mt-1 text-lg font-bold text-[#009eff]">
                {sim.settings.location_configured
                  ? `${selectedAircraft.range_nm.toFixed(1)} NM`
                  : '--'}
              </div>
              <div className="text-[11px] text-[#9c9e9c]">
                {sim.settings.location_configured ? `${rangeKm} km` : 'LOCATION NOT SET'}
              </div>
            </div>

            <div className="border border-[#00bfff]/55 bg-black p-3 font-mono orc-tabular">
              <div className="text-[10px] text-[#9c9e9c]">BEARING</div>
              <div className="mt-1 text-lg font-bold text-white">
                {sim.settings.location_configured
                  ? `${String(selectedAircraft.bearing_deg).padStart(3, '0')}°`
                  : '--'}
              </div>
              <div className="text-[11px] text-[#9c9e9c]">FROM RECEIVER</div>
            </div>

            <div className="border border-[#00bfff]/55 bg-black p-3 font-mono orc-tabular">
              <div className="text-[10px] text-[#9c9e9c]">LATITUDE</div>
              <div className="mt-1 text-base font-bold text-white">
                {selectedAircraft.latitude.toFixed(4)}°
              </div>
              <div className="text-[11px] text-[#9c9e9c]">
                {selectedAircraft.latitude >= 0 ? 'NORTH' : 'SOUTH'}
              </div>
            </div>

            <div className="border border-[#00bfff]/55 bg-black p-3 font-mono orc-tabular">
              <div className="text-[10px] text-[#9c9e9c]">LONGITUDE</div>
              <div className="mt-1 text-base font-bold text-white">
                {selectedAircraft.longitude.toFixed(4)}°
              </div>
              <div className="text-[11px] text-[#9c9e9c]">
                {selectedAircraft.longitude >= 0 ? 'EAST' : 'WEST'}
              </div>
            </div>

            <div className="border border-[#00bfff]/55 bg-black p-3 font-mono orc-tabular">
              <div className="text-[10px] text-[#9c9e9c]">LAST SEEN</div>
              <div
                className={`mt-1 text-lg font-bold ${
                  selectedAircraft.stale ? 'text-[#ff9a2e]' : 'text-[#6bff42]'
                }`}
              >
                {selectedAircraft.stale ? 'STALE' : 'LIVE'}
              </div>
              <div className="text-[11px] text-[#9c9e9c]">
                {selectedAircraft.stale
                  ? 'LOCKED TARGET'
                  : formatUtcTime(selectedAircraft.last_seen_utc)}
              </div>
            </div>
          </div>

          {/* Bottom Signal Bar + SHOW ON MAP button matching adsb_dashboard.cpp:681-697 & 1093-1097 */}
          <div className="flex flex-wrap items-center justify-between gap-3 border border-[#00bfff]/55 bg-black p-3.5">
            <div className="flex items-center gap-3">
              <span className="font-mono text-xs text-[#9c9e9c]">SIGNAL</span>
              <div className="flex items-end gap-1">
                {Array.from({ length: 10 }, (_, idx) => (
                  <span
                    key={idx}
                    className={`h-5 w-2 ${
                      idx < tenBars ? 'bg-[#6bff42]' : 'bg-[#162330]'
                    }`}
                  />
                ))}
              </div>
              <span className="font-mono text-sm font-semibold text-white orc-tabular">
                {selectedAircraft.signal_dbfs.toFixed(1)} dBFS
              </span>
            </div>

            <button
              type="button"
              disabled={simControlsDisabled}
              onClick={async () => {
                await onPreviewAdsbAction('show_on_map');
                setActiveTab('radar');
              }}
              className="min-h-[42px] whitespace-nowrap border border-[#009eff] bg-[#081d2e] px-4 font-mono text-xs font-semibold tracking-wider text-[#009eff] hover:bg-[#0d2e49] disabled:opacity-45"
            >
              SHOW ON MAP
            </button>
          </div>
        </div>
      </div>
    );
  };

  // ---- Screen 4: STATS (adsb_dashboard.cpp:700-780) + Simulated Mode-S Messages ----
  const renderStatsScreen = () => {
    const fourteenBars = signalBarCount(strongestDbfs, 14);
    const rateHist = sim?.rate_history ?? [];
    const maxRate = Math.max(10, ...rateHist);

    const rateLinePoints = rateHist
      .map((val, idx) => {
        const x = rateHist.length > 1 ? (idx / (rateHist.length - 1)) * 220 + 10 : 120;
        const y = 76 - (val / maxRate) * 62;
        return `${x.toFixed(1)},${y.toFixed(1)}`;
      })
      .join(' ');

    const readinessCards = [
      {
        title: 'FAA AIRCRAFT DB',
        detail: 'faa_aircraft.idx registration lookup',
        ready: sim ? sim.faa_aircraft_installed : false,
        readyLabel: 'READY',
        unavailLabel: 'UNAVAILABLE',
      },
      {
        title: 'FAA AVIATION DB',
        detail: 'aviation.idx airports & ATC',
        ready: sim ? sim.faa_aviation_installed : false,
        readyLabel: 'READY',
        unavailLabel: 'UNAVAILABLE',
      },
      {
        title: 'OFFLINE MAP',
        detail: 'OrcMaps .pmtiles vector pack',
        ready: sim ? sim.offline_map_installed : false,
        readyLabel: 'READY (SIM)',
        unavailLabel: 'UNAVAILABLE',
      },
      {
        title: 'LISTEN TO ATC',
        detail: sim?.atc_listening
          ? `Listening ${sim.settings.atc_label} ${(sim.settings.atc_frequency_hz / 1e6).toFixed(3)} MHz`
          : 'VHF Airband AM quick switch',
        ready: sim ? sim.faa_aviation_installed : false,
        readyLabel: sim?.atc_listening ? 'ACTIVE' : 'READY',
        unavailLabel: 'UNAVAILABLE',
      },
    ];

    return (
      <div className="space-y-3">
        {/* Top 3 telemetry cards */}
        <div className="grid grid-cols-1 gap-3 md:grid-cols-3">
          {/* SIGNAL STRENGTH (14 green bars, -100/-50/0 dBFS) */}
          <section className="border border-[#00bfff]/55 bg-black p-3.5">
            <div className="flex items-baseline justify-between font-mono">
              <span className="text-xs font-semibold text-[#9c9e9c]">SIGNAL STRENGTH</span>
              <span className="text-base font-bold text-[#6bff42] orc-tabular">
                {strongestDbfs.toFixed(1)} dBFS
              </span>
            </div>
            <div className="mt-3 flex h-16 items-end gap-1">
              {Array.from({ length: 14 }, (_, idx) => (
                <div
                  key={idx}
                  style={{ height: `${25 + idx * 5.5}%` }}
                  className={`flex-1 ${idx < fourteenBars ? 'bg-[#6bff42]' : 'bg-[#14202c]'}`}
                />
              ))}
            </div>
            <div className="mt-1.5 flex justify-between font-mono text-[10px] text-[#9c9e9c]">
              <span>-100 dBFS</span>
              <span>-50 dBFS</span>
              <span>0 dBFS</span>
            </div>
          </section>

          {/* MESSAGE RATE (12-sample blue line chart) */}
          <section className="border border-[#00bfff]/55 bg-black p-3.5">
            <div className="flex items-baseline justify-between font-mono">
              <span className="text-xs font-semibold text-[#9c9e9c]">MESSAGE RATE</span>
              <span className="text-base font-bold text-[#009eff] orc-tabular">
                {sim ? `${sim.message_rate.toFixed(1)} msg/sec` : '--'}
              </span>
            </div>
            <svg viewBox="0 0 240 86" className="mt-2 h-20 w-full bg-black/50">
              <line x1="10" y1="20" x2="230" y2="20" stroke="#162636" strokeWidth="1" />
              <line x1="10" y1="48" x2="230" y2="48" stroke="#162636" strokeWidth="1" />
              <line x1="10" y1="76" x2="230" y2="76" stroke="#23303d" strokeWidth="1" />
              {rateLinePoints && (
                <polyline
                  fill="none"
                  stroke="#009eff"
                  strokeWidth="2"
                  points={rateLinePoints}
                />
              )}
            </svg>
          </section>

          {/* MODE-S ACTIVITY (12-sample blue outlined bars) */}
          <section className="border border-[#00bfff]/55 bg-black p-3.5">
            <div className="flex items-baseline justify-between font-mono">
              <span className="text-xs font-semibold text-[#9c9e9c]">MODE-S ACTIVITY</span>
              <span className="text-[11px] text-[#9c9e9c]">12 SAMPLES</span>
            </div>
            <div className="mt-3 flex h-20 items-end gap-1.5 bg-black/40 p-2">
              {(rateHist.length > 0 ? rateHist : new Array<number>(12).fill(0)).map((val, idx) => (
                <div
                  key={idx}
                  style={{ height: `${Math.max(10, (val / maxRate) * 100)}%` }}
                  className="flex-1 border border-[#009eff] bg-[#009eff]/20"
                />
              ))}
            </div>
          </section>
        </div>

        {/* Middle 5 metric cards matching adsb_dashboard.cpp:748-755 */}
        <div className="grid grid-cols-2 gap-2.5 sm:grid-cols-3 lg:grid-cols-5">
          {[
            { label: 'AIRCRAFT', val: sim ? String(sim.aircraft_count) : '--', cls: 'text-[#6bff42]' },
            {
              label: 'MESSAGES',
              val: sim ? sim.total_messages.toLocaleString() : '--',
              cls: 'text-white',
            },
            {
              label: 'STRONGEST',
              val: `${strongestDbfs.toFixed(1)} dBFS`,
              cls: 'text-[#009eff]',
            },
            { label: 'SAMPLE RATE', val: sampleRateLabel, cls: 'text-white' },
            {
              label: 'USB / DSP DROPS',
              val: sim ? `${sim.usb_overruns} / ${sim.consumer_drops}` : '--',
              cls: 'text-white',
            },
          ].map((m) => (
            <div
              key={m.label}
              className="border border-[#00bfff]/55 bg-black p-3 font-mono orc-tabular"
            >
              <div className="text-[10px] text-[#9c9e9c]">{m.label}</div>
              <div className={`mt-1 text-base font-bold ${m.cls}`}>{m.val}</div>
            </div>
          ))}
        </div>

        {/* Bottom 4 data readiness cards matching adsb_dashboard.cpp:757-778 */}
        <div className="grid grid-cols-1 gap-2.5 sm:grid-cols-2 lg:grid-cols-4">
          {readinessCards.map((c) => (
            <div key={c.title} className="border border-[#00bfff]/55 bg-black p-3 font-mono">
              <div className="flex items-center justify-between gap-2">
                <span className="text-xs font-semibold text-white">{c.title}</span>
                <span
                  className={`text-[11px] font-bold ${
                    c.readyLabel === 'ACTIVE'
                      ? 'text-[#009eff]'
                      : c.ready
                        ? 'text-[#6bff42]'
                        : 'text-[#ff9a2e]'
                  }`}
                >
                  {c.ready ? c.readyLabel : c.unavailLabel}
                </span>
              </div>
              <p className="mt-1 text-[11px] text-[#9c9e9c]">{c.detail}</p>
            </div>
          ))}
        </div>

        {/* Simulated Mode-S DF17/DF11 message inspection table */}
        <section className="overflow-hidden border border-[#00bfff]/55 bg-black">
          <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#00bfff]/55 px-3 py-2 font-mono text-xs">
            <span className="font-semibold tracking-wider text-white">
              MODE-S DF17 / DF11 MESSAGE LOG
            </span>
            <span className="text-[11px] text-[#ff9a2e]">
              SIMULATED PREVIEW FRAMES · NOT LIVE 1090 MHz RF
            </span>
          </div>
          <div className="overflow-x-auto">
            <table className="w-full min-w-[680px] border-collapse font-mono text-[11px] orc-tabular">
              <thead>
                <tr className="border-b border-[#00bfff]/55 bg-[#060b10] text-left text-[10px] text-[#9c9e9c]">
                  <th className="px-3 py-1.5 font-medium">UTC</th>
                  <th className="px-3 py-1.5 font-medium">DF / TC</th>
                  <th className="px-3 py-1.5 font-medium">ICAO</th>
                  <th className="px-3 py-1.5 font-medium">CALLSIGN</th>
                  <th className="px-3 py-1.5 font-medium">RAW HEX (SIM)</th>
                  <th className="px-3 py-1.5 font-medium">DECODED SUMMARY</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-[#15202b]">
                {!sim || sim.recent_messages.length === 0 ? (
                  <tr>
                    <td colSpan={6} className="px-3 py-6 text-center text-[#9c9e9c]">
                      No Mode-S messages available.
                    </td>
                  </tr>
                ) : (
                  sim.recent_messages.map((msg) => (
                    <tr key={msg.id} className="hover:bg-black">
                      <td className="px-3 py-1.5 text-[#9c9e9c]">
                        {formatUtcTime(msg.timestamp_utc)}
                      </td>
                      <td className="px-3 py-1.5 text-[#009eff]">
                        DF{msg.df}
                        {msg.df === 17 ? `/TC${msg.type_code}` : ''}
                      </td>
                      <td className="px-3 py-1.5 text-white">{msg.icao_hex}</td>
                      <td className="px-3 py-1.5 text-[#6bff42]">{msg.callsign}</td>
                      <td className="px-3 py-1.5 text-[#9c9e9c]">{msg.raw_hex}</td>
                      <td className="px-3 py-1.5 text-[#d8e1ea]">{msg.summary}</td>
                    </tr>
                  ))
                )}
              </tbody>
            </table>
          </div>
        </section>
      </div>
    );
  };

  // ---- Screen 5: SETTINGS (adsb_dashboard.cpp:782-882) ----
  const renderSettingsScreen = () => {
    const gainDb = sim ? (sim.settings.gain_tenth_db / 10).toFixed(1) : '--';

    return (
      <div className="space-y-3">
        <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
          {/* Left 6 cols: ADS-B SETTINGS */}
          <section className="border border-[#00bfff]/55 bg-black p-4 lg:col-span-6">
            <div className="border-b border-[#00bfff]/55 pb-2 font-mono text-xs font-semibold tracking-wider text-white">
              ADS-B SETTINGS
            </div>

            <div className="mt-3 divide-y divide-[#18232e] font-mono text-xs">
              {/* RECEIVER LATITUDE */}
              <div className="flex flex-wrap items-center justify-between gap-2 py-2.5">
                <div>
                  <div className="text-[#9c9e9c]">RECEIVER LATITUDE</div>
                  <div className="mt-0.5 text-sm font-semibold text-white orc-tabular">
                    {resolvedLocation.configured
                      ? `${resolvedLocation.latitude.toFixed(4)}°`
                      : 'NOT SET'}
                  </div>
                  <div className="mt-0.5 text-[10px] text-[#9c9e9c]">
                    SOURCE: {resolvedLocation.source.toUpperCase()}
                    {isHardware && resolvedLocation.configured ? ' (BROWSER-LOCAL ONLY)' : ''}
                  </div>
                </div>
                <button
                  type="button"
                  onClick={() => setKeypadAxis('lat')}
                  className="min-h-[40px] whitespace-nowrap border border-[#00bfff]/55 bg-black px-3.5 text-xs font-semibold text-[#009eff] hover:border-[#009eff]"
                >
                  {isHardware ? 'EDIT LOCAL LAT' : 'EDIT LATITUDE'}
                </button>
              </div>

              {/* RECEIVER LONGITUDE */}
              <div className="flex flex-wrap items-center justify-between gap-2 py-2.5">
                <div>
                  <div className="text-[#9c9e9c]">RECEIVER LONGITUDE</div>
                  <div className="mt-0.5 text-sm font-semibold text-white orc-tabular">
                    {resolvedLocation.configured
                      ? `${resolvedLocation.longitude.toFixed(4)}°`
                      : 'NOT SET'}
                  </div>
                </div>
                <div className="flex flex-wrap items-center gap-1.5">
                  <button
                    type="button"
                    onClick={() => setKeypadAxis('lon')}
                    className="min-h-[40px] whitespace-nowrap border border-[#00bfff]/55 bg-black px-3.5 text-xs font-semibold text-[#009eff] hover:border-[#009eff]"
                  >
                    {isHardware ? 'EDIT LOCAL LON' : 'EDIT LONGITUDE'}
                  </button>
                  <button
                    type="button"
                    onClick={handleRequestBrowserGeolocation}
                    className="min-h-[40px] whitespace-nowrap border border-[#00bfff]/55 bg-black px-3 text-xs font-semibold text-[#6bff42] hover:border-[#6bff42]"
                  >
                    USE BROWSER GPS
                  </button>
                  {localLocation && (
                    <button
                      type="button"
                      onClick={() => persistLocalLocation(null)}
                      className="min-h-[40px] whitespace-nowrap border border-[#00bfff]/55 bg-black px-3 text-xs font-semibold text-[#ff9a2e] hover:border-[#ff9a2e]"
                    >
                      CLEAR LOCAL
                    </button>
                  )}
                </div>
              </div>

              {/* RADAR RANGE */}
              <div className="flex flex-wrap items-center justify-between gap-2 py-2.5">
                <div>
                  <div className="text-[#9c9e9c]">RADAR RANGE</div>
                  <div className="mt-0.5 text-sm font-semibold text-[#009eff] orc-tabular">
                    {sim ? `${sim.settings.radar_range_nm} NM` : '--'}
                  </div>
                </div>
                <button
                  type="button"
                  disabled={simControlsDisabled}
                  onClick={() => void onPreviewAdsbAction('range_cycle')}
                  className="min-h-[40px] whitespace-nowrap border border-[#00bfff]/55 bg-black px-3.5 text-xs font-semibold text-white hover:border-[#009eff] disabled:cursor-not-allowed disabled:opacity-45"
                >
                  {isHardware ? 'SERIAL ONLY' : 'CYCLE 10/25/50/100'}
                </button>
              </div>

              {/* RF GAIN (AUTO + 0.0..49.6 dB slider) */}
              <div className="py-3">
                <div className="flex flex-wrap items-center justify-between gap-2">
                  <div>
                    <div className="text-[#9c9e9c]">RF GAIN</div>
                    <div className="mt-0.5 text-sm font-semibold text-white orc-tabular">
                      {sim ? (sim.settings.gain_auto ? 'AUTO' : `${gainDb} dB`) : '--'}
                    </div>
                  </div>
                  <button
                    type="button"
                    disabled={simControlsDisabled}
                    onClick={() => void onPreviewAdsbAction('gain_auto')}
                    className={`min-h-[38px] whitespace-nowrap border px-3 text-xs font-semibold disabled:cursor-not-allowed disabled:opacity-45 ${
                      sim?.settings.gain_auto
                        ? 'border-[#6bff42] bg-[#102914] text-[#6bff42]'
                        : 'border-[#00bfff]/55 bg-black text-white hover:border-[#009eff]'
                    }`}
                  >
                    {sim?.settings.gain_auto ? 'AUTO ACTIVE' : 'USE AUTO'}
                  </button>
                </div>
                <div className="mt-2.5 flex items-center gap-3">
                  <span className="text-[10px] text-[#9c9e9c]">0.0</span>
                  <input
                    type="range"
                    min={0}
                    max={496}
                    step={2}
                    disabled={simControlsDisabled}
                    value={sim ? sim.settings.gain_tenth_db : 0}
                    aria-label="ADS-B RF Gain in tenths of dB"
                    onChange={(e) =>
                      void onPreviewAdsbAction('gain_tenth_db', {
                        value: Number(e.target.value),
                      })
                    }
                    className="h-2 flex-1 accent-[#009eff] disabled:opacity-40"
                  />
                  <span className="text-[10px] text-[#9c9e9c]">49.6 dB</span>
                </div>
              </div>
            </div>

            {/* EXIT ADS-B (Verified live firmware route POST /api/action open=home) */}
            <div className="mt-3 border-t border-[#00bfff]/55 pt-3">
              <button
                type="button"
                onClick={() => onNavigate('home')}
                className="min-h-[44px] w-full whitespace-nowrap border border-[#c93b3b] bg-[#3a0f12] font-mono text-xs font-semibold tracking-wider text-white hover:bg-[#57171c]"
              >
                EXIT ADS-B (RETURN HOME)
              </button>
            </div>

            {/* Preview-only simulation helpers */}
            {!isHardware && sim && (
              <div className="mt-4 border border-[#1d2d3d] bg-[#05090e] p-3">
                <div className="font-mono text-[10px] font-semibold tracking-wider text-[#ff9a2e]">
                  PREVIEW SIMULATION SCENARIOS (NOT ON HARDWARE)
                </div>
                <div className="mt-2 grid grid-cols-1 gap-2 sm:grid-cols-2">
                  <button
                    type="button"
                    onClick={() => {
                      if (resolvedLocation.configured) {
                        persistLocalLocation(null);
                        void onPreviewAdsbAction('location_clear');
                      } else {
                        persistLocalLocation(null);
                        void onPreviewAdsbAction('location_set', {
                          latitude: 44.0521,
                          longitude: -123.0868,
                        });
                      }
                    }}
                    className="min-h-[38px] border border-[#00bfff]/55 bg-[#0b131c] px-2.5 font-mono text-[11px] text-white hover:border-[#009eff]"
                  >
                    {resolvedLocation.configured
                      ? 'TEST UNSET LOCATION'
                      : 'RESTORE SIM LOCATION'}
                  </button>
                  <button
                    type="button"
                    onClick={() => void onPreviewAdsbAction('simulate_dropout_toggle')}
                    className="min-h-[38px] border border-[#00bfff]/55 bg-[#0b131c] px-2.5 font-mono text-[11px] text-white hover:border-[#ff9a2e]"
                  >
                    TOGGLE TARGET DROPOUT (STALE)
                  </button>
                </div>
              </div>
            )}
          </section>

          {/* Right 6 cols: 2x2 Data & ATC Cards matching adsb_dashboard.cpp:832-881 */}
          <div className="grid grid-cols-1 gap-3 sm:grid-cols-2 lg:col-span-6">
            <section className="flex flex-col justify-between border border-[#00bfff]/55 bg-black p-4 font-mono">
              <div>
                <div className="flex items-center justify-between gap-2">
                  <h3 className="text-xs font-semibold text-white">FAA AIRCRAFT DATABASE</h3>
                  <span
                    className={`text-[11px] font-bold ${
                      sim?.faa_aircraft_installed ? 'text-[#6bff42]' : 'text-[#ff9a2e]'
                    }`}
                  >
                    {sim?.faa_aircraft_installed ? 'READY' : 'NOT INSTALLED'}
                  </span>
                </div>
                <p className="mt-2 text-[11px] text-[#9c9e9c]">
                  Resolves Mode-S ICAO hex to tail registration, aircraft model, and owner from SD
                  card `faa_aircraft.idx`.
                </p>
              </div>
              <button
                type="button"
                disabled={simControlsDisabled}
                onClick={() => void onPreviewAdsbAction('faa_aircraft_toggle')}
                className="mt-4 min-h-[40px] w-full whitespace-nowrap border border-[#00bfff]/55 bg-black px-3 text-xs font-semibold text-white hover:border-[#009eff] disabled:cursor-not-allowed disabled:opacity-45"
              >
                {isHardware ? 'DEVICE SD ONLY' : 'MANAGE FAA DATA (SIM)'}
              </button>
            </section>

            <section className="flex flex-col justify-between border border-[#00bfff]/55 bg-black p-4 font-mono">
              <div>
                <div className="flex items-center justify-between gap-2">
                  <h3 className="text-xs font-semibold text-white">FAA AVIATION DATABASE</h3>
                  <span
                    className={`text-[11px] font-bold ${
                      sim?.faa_aviation_installed ? 'text-[#6bff42]' : 'text-[#ff9a2e]'
                    }`}
                  >
                    {sim?.faa_aviation_installed ? 'READY' : 'NOT INSTALLED'}
                  </span>
                </div>
                <p className="mt-2 text-[11px] text-[#9c9e9c]">
                  Provides nearby airport & tower ATC frequencies from `aviation.idx` for TARGET
                  voice switching.
                </p>
              </div>
              <button
                type="button"
                disabled={simControlsDisabled}
                onClick={() => void onPreviewAdsbAction('faa_aviation_toggle')}
                className="mt-4 min-h-[40px] w-full whitespace-nowrap border border-[#00bfff]/55 bg-black px-3 text-xs font-semibold text-white hover:border-[#009eff] disabled:cursor-not-allowed disabled:opacity-45"
              >
                {isHardware ? 'DEVICE SD ONLY' : 'MANAGE AVIATION DATA (SIM)'}
              </button>
            </section>

            <section className="flex flex-col justify-between border border-[#00bfff]/55 bg-black p-4 font-mono">
              <div>
                <div className="flex items-center justify-between gap-2">
                  <h3 className="text-xs font-semibold text-white">OFFLINE MAP</h3>
                  <span
                    className={`text-[11px] font-bold ${
                      sim?.offline_map_installed ? 'text-[#6bff42]' : 'text-[#ff9a2e]'
                    }`}
                  >
                    {sim?.offline_map_installed ? 'READY (SIM)' : 'NOT INSTALLED'}
                  </span>
                </div>
                <p className="mt-2 text-[11px] text-[#9c9e9c]">
                  Tab5 renders local OrcMaps `.pmtiles` packs via `map_view.cpp`. External tile
                  packs are not bundled in this web preview.
                </p>
              </div>
              <button
                type="button"
                disabled={simControlsDisabled}
                onClick={() => void onPreviewAdsbAction('offline_map_toggle')}
                className="mt-4 min-h-[40px] w-full whitespace-nowrap border border-[#00bfff]/55 bg-black px-3 text-xs font-semibold text-white hover:border-[#009eff] disabled:cursor-not-allowed disabled:opacity-45"
              >
                {isHardware ? 'DEVICE SD ONLY' : 'MANAGE OFFLINE MAP (SIM)'}
              </button>
            </section>

            <section className="flex flex-col justify-between border border-[#00bfff]/55 bg-black p-4 font-mono">
              <div>
                <div className="flex items-center justify-between gap-2">
                  <h3 className="text-xs font-semibold text-white">ATC AUDIO</h3>
                  <span
                    className={`text-[11px] font-bold ${
                      sim?.atc_listening ? 'text-[#009eff]' : 'text-[#9c9e9c]'
                    }`}
                  >
                    {sim?.atc_listening ? 'LISTENING' : 'STANDBY'}
                  </span>
                </div>
                <p className="mt-2 text-[11px] text-[#9c9e9c]">
                  Temporarily pauses 1090 MHz ADS-B decoding to monitor local VHF AM ATC voice, then
                  resumes 2.048 MS/s Mode-S capture.
                </p>
              </div>
              <div className="mt-4">{renderAtcButton(true)}</div>
            </section>
          </div>
        </div>

        {/* Concise Firmware API Contract Reference */}
        <section className="border border-[#00bfff]/55 bg-[#060b10] p-3.5 font-mono text-[11px] text-[#9c9e9c]">
          <div className="font-semibold text-white">
            FIRMWARE WEB API CONTRACT (apps/orcsdr-tab5/ui/web_console.cpp · serial_adsb.cpp)
          </div>
          <div className="mt-1.5 grid grid-cols-1 gap-2 md:grid-cols-2">
            <div>
              <span className="text-[#6bff42]">VERIFIED LIVE ROUTES:</span> `POST /api/action`
              `open=adsb` (1090 MHz @ 2.048 MS/s) & `open=home`, `GET /api/status`. Audio WS and
              FFT spectrum are intentionally skipped in `RtlBand::adsb` (`main.cpp:8380, 8428`).
            </div>
            <div>
              <span className="text-[#ff9a2e]">PREVIEW-ONLY / MISSING HTTP APIs:</span> Tracked
              aircraft list, DF17/DF11 frames, message rate/drops, RF gain, FAA/OrcMaps status, and
              ATC toggle have no HTTP routes yet; coordinates & range are serial-only
              (`RTL_ADSB_LOCATION`, `RTL_ADSB_RANGE`).
            </div>
          </div>
        </section>
      </div>
    );
  };

  return (
    <div className="mx-auto flex w-full max-w-[1440px] flex-col gap-3 pb-20 lg:pb-6">
      {/* Top ADS-B 1090 Bar + Desktop 5-Tab Navigation */}
      <header className="flex flex-wrap items-center justify-between gap-3 border border-[#00bfff]/55 bg-black px-3.5 py-2.5">
        <div className="flex flex-wrap items-baseline gap-x-3 gap-y-1">
          <h1 className="orc-pixel text-lg font-bold tracking-wider text-white">ADS-B 1090</h1>
          <span className="font-mono text-xs text-[#009eff] orc-tabular">
            {freqMhz} MHz · {atcListening ? 'AM VOICE' : sampleRateLabel}
          </span>
          <span className="font-mono text-[11px] text-[#9c9e9c]">
            {isHardware
              ? 'Device (Capabilities Unverified) · No /api/adsb Endpoint'
              : 'Simulated Preview · Not Live 1090 MHz RF'}
          </span>
        </div>

        {/* Desktop 5-tab bar mirroring adsb_dashboard.cpp:347-363 */}
        <nav
          aria-label="ADS-B screens"
          className="hidden items-center gap-1 lg:flex"
        >
          {ADSB_TABS.map((tab) => {
            const selected = activeTab === tab.id;
            return (
              <button
                key={tab.id}
                type="button"
                onClick={() => setActiveTab(tab.id)}
                className={`min-h-[38px] whitespace-nowrap border-x border-b border-t-[3px] px-4 font-mono text-xs font-semibold tracking-wider transition-colors ${
                  selected
                    ? 'border-x-[#23303d] border-b-[#00bfff]/45 border-t-[#009eff] bg-[#081420] text-[#009eff]'
                    : 'border-x-transparent border-b-transparent border-t-transparent bg-transparent text-[#9c9e9c] hover:bg-black hover:text-white'
                }`}
              >
                {tab.label}
              </button>
            );
          })}
        </nav>
      </header>

      {/* Honest Simulation / Hardware Mode Disclosure Strip */}
      {isHardware ? (
        <div className="border border-[#ff9a2e]/50 bg-[#1a1106] px-3.5 py-2 font-mono text-xs text-[#ffd09b]">
          Non-preview device mode (capabilities unverified): `POST /api/action` `open=adsb` queues
          entry into `RtlBand::adsb` (1090 MHz, 2.048 MS/s). Live aircraft tracks, device location
          telemetry, RF gain, and ATC switching are unavailable because `web_console.cpp` does not
          expose `/api/adsb` or `/api/location` yet; manual/browser map coordinates stay local to
          this browser.
        </div>
      ) : (
        <div className="flex flex-wrap items-center justify-between gap-2 border border-[#00bfff]/55 bg-black px-3.5 py-1.5 font-mono text-[11px] text-[#9c9e9c]">
          <span>
            <strong className="text-[#ff9a2e]">SIMULATED PREVIEW:</strong> Aircraft tracks,
            coordinates, timestamps, and Mode-S DF17/DF11 frames are synthetic preview data. No
            live 1090 MHz RF decoding; online map tiles are optional browser-direct opt-in (default
            OFF).
          </span>
          {atcListening && (
            <button
              type="button"
              onClick={() => void onPreviewAdsbAction('atc_resume')}
              className="whitespace-nowrap font-semibold text-[#009eff] underline hover:text-white"
            >
              ATC Listening Active — Resume ADS-B
            </button>
          )}
        </div>
      )}

      {/* Active ADS-B Screen */}
      {activeTab === 'radar' && renderRadarScreen()}
      {activeTab === 'list' && renderListScreen()}
      {activeTab === 'target' && renderTargetScreen()}
      {activeTab === 'stats' && renderStatsScreen()}
      {activeTab === 'settings' && renderSettingsScreen()}

      {/* Mobile / Tablet Bottom 5-Tab Bar matching Tab5 layout */}
      <nav
        aria-label="ADS-B mobile screens"
        className="fixed right-0 bottom-0 left-0 z-30 grid grid-cols-5 border-t border-[#00bfff]/55 bg-black lg:hidden"
      >
        {ADSB_TABS.map((tab) => {
          const selected = activeTab === tab.id;
          return (
            <button
              key={tab.id}
              type="button"
              onClick={() => setActiveTab(tab.id)}
              className={`min-h-[48px] border-t-[3px] px-1 font-mono text-[11px] font-semibold tracking-wide ${
                selected
                  ? 'border-t-[#009eff] bg-[#081420] text-[#009eff]'
                  : 'border-t-transparent text-[#9c9e9c]'
              }`}
            >
              {tab.label}
            </button>
          );
        })}
      </nav>

      {/* Coordinate Keypad Modal (EDIT LATITUDE / EDIT LONGITUDE — works locally in hardware or preview mode) */}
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
          onSave={handleSaveCoordinate}
          onCancel={() => setKeypadAxis(null)}
        />
      )}
    </div>
  );
};
