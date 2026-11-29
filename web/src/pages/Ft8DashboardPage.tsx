import React, { useCallback, useEffect, useMemo, useState } from 'react';
import {
  Radio,
  List,
  Globe2,
  Radar,
  Users,
  SlidersHorizontal,
  Info,
  Clock,
  ChevronLeft,
  ChevronRight,
  Trash2,
  Play,
  Square,
  Crosshair,
  Check,
  Sparkles,
  MapPin,
} from 'lucide-react';
import {
  FT8_DECODE_FLAGS,
  FT8_DECODER_CAPS,
  type ConnectionMode,
  type DashboardId,
  type FirmwareStatus,
  type Ft8Decode,
  type Ft8DigitalMode,
  type Ft8HeardInfo,
  type Ft8PreviewState,
  type Ft8WaterfallPayload,
  type Ft8WorldDataPayload,
  type PreviewState,
} from '../types/orcsdr';
import {
  fetchPreviewFt8Waterfall,
  fetchPreviewFt8World,
} from '../services/api';
import {
  FT8_BANDS,
  JS8_SUBMODES,
  SECTOR_NAMES,
  bearingSector,
  clockChipText,
  clockLongText,
  computeConditions,
  decoderStateName,
  distanceBearing,
  familyAvailable,
  familyTitle,
  formatDialMhz,
  formatUtcTime,
  hunterEvidenceName,
  hunterModeName,
  hunterPhaseName,
  kindName,
  maidenheadCenter,
  maidenheadValid,
  modeDialHz,
  modeFamilyIndex,
  modeFamilyName,
  modeIsJs8,
  modeName,
  modeSupported,
  standardFacts,
  type Ft8TabId,
} from '../utils/ft8Geo';
import { Ft8WaterfallCanvas } from '../components/ft8/Ft8WaterfallCanvas';
import { Ft8SlotDial } from '../components/ft8/Ft8SlotDial';
import { Ft8WorldMapCanvas } from '../components/ft8/Ft8WorldMapCanvas';
import {
  Ft8ClockModal,
  Ft8ExpertTuneModal,
  Ft8GainModal,
  Ft8InfoModal,
  Ft8ModeQuickModal,
  Ft8StationModal,
} from '../components/ft8/Ft8Overlays';

interface Ft8DashboardPageProps {
  status: FirmwareStatus | null;
  preview: PreviewState | null;
  connectionMode: ConnectionMode;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewFt8Action: (
    action: string,
    value?: number | string | boolean,
  ) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

const FT8_TABS: Array<{
  id: Ft8TabId;
  label: string;
  icon: React.ComponentType<{ className?: string }>;
}> = [
  { id: 'live', label: 'LIVE', icon: Radio },
  { id: 'decodes', label: 'DECODES', icon: List },
  { id: 'map', label: 'MAP', icon: Globe2 },
  { id: 'hunter', label: 'HUNTER', icon: Radar },
  { id: 'heard', label: 'HEARD', icon: Users },
  { id: 'setup', label: 'SETUP', icon: SlidersHorizontal },
];

const ROWS_PER_PAGE = 8; // Matches kRowsPerPage in ft8_dashboard.cpp:678

function createFallbackFt8State(status: FirmwareStatus | null): Ft8PreviewState {
  const dialHz = status?.frequency_hz ?? 14074000;
  return {
    utc_ms: Date.now(),
    clock_valid: true,
    clock_sync_level: 'unsynced',
    clock_sync_age_s: 0,
    receiver_running: Boolean(status?.receiving),
    gain_auto: true,
    gain_tenth_db: 280,
    gain_available: false,
    gain_steps_tenth_db: [],
    rtl_agc_available: false,
    rtl_agc: false,
    iq_dbfs: -38,
    iq_clip_pct: 0,
    candidate_count: 0,
    last_slot_decodes: 0,
    selected_band: 5,
    mode: 'ft8',
    decoder_capabilities:
      FT8_DECODER_CAPS.ft8 | FT8_DECODER_CAPS.ft4 | FT8_DECODER_CAPS.js8_normal,
    decoder_state: 'unbound',
    mem_free: 0,
    mem_largest: 0,
    mem_needed: 0,
    mem_holders: '',
    expert_tuning: false,
    dial_custom: false,
    dial_hz: dialHz,
    station_known: false,
    station_latitude: 0,
    station_longitude: 0,
    station_grid: '',
    map_labels: true,
    hunter: {
      mode: 'fast',
      phase: 'idle',
      current_band: null,
      best_band: null,
      slots_per_band: 1,
      results: FT8_BANDS.map((b) => ({
        enabled: b.common,
        visited: false,
        evidence: 'quiet',
        slots_observed: 0,
        sync_candidates: 0,
        valid_decodes: 0,
        best_snr_db: -30,
        peak_dbfs: -60,
      })),
    },
    decodes: [],
    heard_db: {},
    wf_sequence: 0,
    wf_rows: 112,
    wf_bins: 128,
  };
}

function isHunterActivePhase(phase: Ft8PreviewState['hunter']['phase']): boolean {
  return (
    phase === 'tuning' ||
    phase === 'waiting_slot' ||
    phase === 'observing' ||
    phase === 'decoding'
  );
}

function decoderTone(state: Ft8PreviewState['decoder_state']): string {
  switch (state) {
    case 'armed':
    case 'listening':
    case 'ready':
      return 'text-[#6bff00]';
    case 'decoding':
      return 'text-[#ffe633]';
    case 'error':
    case 'no_memory':
      return 'text-[#ff3b3b]';
    case 'unbound':
    default:
      return 'text-[#ff9a2e]';
  }
}

function chipToneClass(tone: 'green' | 'cyan' | 'amber' | 'red' | 'white'): string {
  switch (tone) {
    case 'green':
      return 'text-[#6bff00]';
    case 'cyan':
      return 'text-[#29c7ff]';
    case 'amber':
      return 'text-[#ff9a2e]';
    case 'red':
      return 'text-[#ff3b3b]';
    case 'white':
    default:
      return 'text-white';
  }
}

function rowFlagMarker(flags: number): { colorClass: string; label: string } {
  if (flags & FT8_DECODE_FLAGS.worked) {
    return { colorClass: 'bg-[#ff9a2e]', label: 'Worked' };
  }
  if (flags & FT8_DECODE_FLAGS.heard_before) {
    return { colorClass: 'bg-[#29c7ff]', label: 'Heard before' };
  }
  if (flags & FT8_DECODE_FLAGS.new_station) {
    return { colorClass: 'bg-[#6bff00]', label: 'First time heard' };
  }
  return { colorClass: 'bg-[#2b4257]', label: 'Session' };
}

function formatSnr(decode: Ft8Decode): string {
  if (decode.flags & FT8_DECODE_FLAGS.snr_unavailable) return '--';
  return decode.snr_db >= 0 ? `+${decode.snr_db}` : String(decode.snr_db);
}

function formatDtMs(dtMs: number): string {
  const sec = dtMs / 1000;
  return `${sec >= 0 ? '+' : ''}${sec.toFixed(1)}`;
}

export const Ft8DashboardPage: React.FC<Ft8DashboardPageProps> = ({
  status,
  preview,
  connectionMode,
  onFirmwareAction,
  onPreviewFt8Action,
  onNavigate,
}) => {
  const [tab, setTab] = useState<Ft8TabId>('live');
  const [decodesPage, setDecodesPage] = useState(0);
  const [nowMs, setNowMs] = useState<number>(() => Date.now());
  const [waterfall, setWaterfall] = useState<Ft8WaterfallPayload | null>(null);
  const [worldData, setWorldData] = useState<Ft8WorldDataPayload | null>(null);
  const [highlightedCall, setHighlightedCall] = useState<string | null>(null);

  // Overlays matching ft8_dashboard.hpp Overlay enum + Clock modal
  const [infoOpen, setInfoOpen] = useState(false);
  const [modeOpen, setModeOpen] = useState(false);
  const [gainOpen, setGainOpen] = useState(false);
  const [tuneOpen, setTuneOpen] = useState(false);
  const [clockOpen, setClockOpen] = useState(false);
  const [stationCall, setStationCall] = useState<string | null>(null);

  const isPreview = connectionMode === 'simulated' && Boolean(preview?.ft8);
  const ft8: Ft8PreviewState = useMemo(
    () => preview?.ft8 ?? createFallbackFt8State(status),
    [preview?.ft8, status],
  );
  const hunterRunning = isHunterActivePhase(ft8.hunter.phase);

  // 1 Hz UTC clock tick for header
  useEffect(() => {
    const timer = window.setInterval(() => setNowMs(Date.now()), 1000);
    return () => window.clearInterval(timer);
  }, []);

  // Load real Natural Earth coastlines from /api/preview/ft8/world once
  useEffect(() => {
    let active = true;
    if (!isPreview) return;
    void fetchPreviewFt8World().then((data) => {
      if (active && data) setWorldData(data);
    });
    return () => {
      active = false;
    };
  }, [isPreview]);

  // Poll 200-3000 Hz audio waterfall at 500ms while on LIVE tab
  useEffect(() => {
    if (!isPreview || tab !== 'live') return;
    let active = true;
    const load = async () => {
      const wf = await fetchPreviewFt8Waterfall();
      if (active && wf) setWaterfall(wf);
    };
    void load();
    const timer = window.setInterval(() => void load(), 500);
    return () => {
      active = false;
      window.clearInterval(timer);
    };
  }, [isPreview, tab]);

  // Close overlays on Escape key
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.key !== 'Escape') return;
      setInfoOpen(false);
      setModeOpen(false);
      setGainOpen(false);
      setTuneOpen(false);
      setClockOpen(false);
      setStationCall(null);
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, []);

  // Newest-first decodes (ft8.decodes arrives chronological; reverse for UI)
  const newestDecodes = useMemo(
    () => [...ft8.decodes].reverse(),
    [ft8.decodes],
  );

  const totalDecodePages = Math.max(1, Math.ceil(newestDecodes.length / ROWS_PER_PAGE));
  const clampedPage = Math.min(decodesPage, totalDecodePages - 1);
  const pageDecodes = useMemo(
    () =>
      newestDecodes.slice(
        clampedPage * ROWS_PER_PAGE,
        clampedPage * ROWS_PER_PAGE + ROWS_PER_PAGE,
      ),
    [newestDecodes, clampedPage],
  );

  // Derived session stats matching draw_decodes() & draw_heard()
  const sessionStats = useMemo(() => {
    const calls = new Set<string>();
    let cqCount = 0;
    let farthestKm: number | null = null;
    for (const d of ft8.decodes) {
      if (d.callsign) calls.add(d.callsign);
      if (d.kind === 'cq') cqCount += 1;
      if (ft8.station_known && maidenheadValid(d.grid)) {
        const center = maidenheadCenter(d.grid);
        if (center) {
          const geom = distanceBearing(
            { latitude: ft8.station_latitude, longitude: ft8.station_longitude },
            center,
          );
          if (geom && (farthestKm === null || geom.distanceKm > farthestKm)) {
            farthestKm = geom.distanceKm;
          }
        }
      }
    }
    return {
      total: ft8.decodes.length,
      uniqueCalls: calls.size,
      cqCount,
      farthestKm,
    };
  }, [ft8.decodes, ft8.station_known, ft8.station_latitude, ft8.station_longitude]);

  // Unique stations heard newest-first matching draw_heard()
  const uniqueHeard = useMemo(() => {
    const seen = new Set<string>();
    const list: Ft8Decode[] = [];
    for (const d of newestDecodes) {
      if (!d.callsign || seen.has(d.callsign)) continue;
      seen.add(d.callsign);
      list.push(d);
    }
    return list;
  }, [newestDecodes]);

  // Recent grids (up to 7 newest decodes with valid Maidenhead grid matching draw_map() kMaxRecent = 7)
  const recentGrids = useMemo(() => {
    const seen = new Set<string>();
    const list: Array<{
      decode: Ft8Decode;
      distanceKm: number | null;
      bearingDeg: number | null;
    }> = [];
    for (const d of newestDecodes) {
      if (!d.callsign || !maidenheadValid(d.grid) || seen.has(d.callsign)) continue;
      seen.add(d.callsign);
      const center = maidenheadCenter(d.grid);
      const geom =
        ft8.station_known && center
          ? distanceBearing(
              { latitude: ft8.station_latitude, longitude: ft8.station_longitude },
              center,
            )
          : null;
      list.push({
        decode: d,
        distanceKm: geom ? geom.distanceKm : null,
        bearingDeg: geom ? geom.bearingDeg : null,
      });
      if (list.length >= 7) break;
    }
    return list;
  }, [newestDecodes, ft8.station_known, ft8.station_latitude, ft8.station_longitude]);

  // Propagation conditions matching ft8_conditions.cpp
  const conditions = useMemo(() => {
    if (!ft8.station_known) return null;
    return computeConditions(ft8.decodes, {
      latitude: ft8.station_latitude,
      longitude: ft8.station_longitude,
    });
  }, [ft8.decodes, ft8.station_known, ft8.station_latitude, ft8.station_longitude]);

  // Build Station History record when user taps a callsign
  const selectedStation: Ft8HeardInfo | null = useMemo(() => {
    if (!stationCall) return null;
    const fromDb = ft8.heard_db[stationCall];
    if (fromDb) return fromDb;
    const matching = ft8.decodes.filter((d) => d.callsign === stationCall);
    if (matching.length === 0) return null;
    const first = matching[0];
    const last = matching[matching.length - 1];
    let bestSnr = -99;
    let snrKnown = false;
    for (const m of matching) {
      if (!(m.flags & FT8_DECODE_FLAGS.snr_unavailable)) {
        snrKnown = true;
        if (m.snr_db > bestSnr) bestSnr = m.snr_db;
      }
    }
    return {
      callsign: stationCall,
      grid: last.grid || first.grid,
      first_utc: first.utc_epoch,
      last_utc: last.utc_epoch,
      count: matching.length,
      band_mask: 1 << ft8.selected_band,
      mode_mask: 1 << (ft8.mode === 'ft8' ? 0 : ft8.mode === 'ft4' ? 1 : 2),
      best_snr: snrKnown ? bestSnr : 0,
      last_snr: last.snr_db,
      snr_known: snrKnown,
      worked: Boolean(last.flags & FT8_DECODE_FLAGS.worked),
    };
  }, [stationCall, ft8.heard_db, ft8.decodes, ft8.selected_band, ft8.mode]);

  // Actions: in Preview mode, update simulated FT8 DSP state (and preview server VFO).
  // On real Tab5 hardware, open=ft8 is absent from web_command.hpp and POST /api/action tune=<hz>
  // routes through home_tune_to(hz, true) -> RtlBand::shortwave (NOT open_ft8_dashboard / ft8_runtime),
  // so FT8 band/dial mutations stay disabled on hardware until a dedicated firmware FT8 API exists.
  const handleTuneBand = useCallback(
    async (bandIndex: number) => {
      if (!isPreview) return;
      const hz = modeDialHz(bandIndex, ft8.mode);
      if (hz > 0) {
        await onFirmwareAction(`tune=${hz}`);
      }
      await onPreviewFt8Action('tune_band', bandIndex);
    },
    [ft8.mode, isPreview, onFirmwareAction, onPreviewFt8Action],
  );

  const handleTuneDial = useCallback(
    async (hz: number) => {
      if (!isPreview) return;
      await onFirmwareAction(`tune=${hz}`);
      await onPreviewFt8Action('tune_dial', hz);
    },
    [isPreview, onFirmwareAction, onPreviewFt8Action],
  );

  const handleTuneAuto = useCallback(async () => {
    if (!isPreview) return;
    const hz = modeDialHz(ft8.selected_band, ft8.mode);
    if (hz > 0) {
      await onFirmwareAction(`tune=${hz}`);
    }
    await onPreviewFt8Action('tune_auto');
  }, [ft8.selected_band, ft8.mode, isPreview, onFirmwareAction, onPreviewFt8Action]);

  const handleSelectMode = useCallback(
    async (mode: Ft8DigitalMode) => {
      if (!isPreview) return;
      const hz = modeDialHz(ft8.selected_band, mode);
      if (hz > 0 && !ft8.dial_custom) {
        await onFirmwareAction(`tune=${hz}`);
      }
      await onPreviewFt8Action('select_mode', mode);
    },
    [ft8.selected_band, ft8.dial_custom, isPreview, onFirmwareAction, onPreviewFt8Action],
  );

  const handleLockHunterBest = useCallback(async () => {
    if (!isPreview) return;
    const best = ft8.hunter.best_band;
    if (best === null || best < 0) return;
    const hz = modeDialHz(best, ft8.mode);
    if (hz > 0) {
      await onFirmwareAction(`tune=${hz}`);
    }
    await onPreviewFt8Action('lock_hunter_best');
  }, [ft8.hunter.best_band, ft8.mode, isPreview, onFirmwareAction, onPreviewFt8Action]);

  const activeBand = FT8_BANDS[ft8.selected_band] ?? FT8_BANDS[5];
  const clockChip = clockChipText(ft8.clock_sync_level, ft8.clock_sync_age_s);
  const utcStr = ft8.clock_valid ? formatUtcTime(Math.floor(nowMs / 1000)) : '--:--:--';
  const gainChipValue = !ft8.gain_available
    ? 'N/A'
    : ft8.gain_auto
      ? 'AUTO'
      : `${(ft8.gain_tenth_db / 10).toFixed(1)} dB`;
  const gainChipTone: 'green' | 'amber' | 'red' | 'white' = !ft8.gain_available
    ? 'white'
    : ft8.iq_clip_pct >= 1.0
      ? 'red'
      : ft8.iq_clip_pct >= 0.1
        ? 'amber'
        : ft8.gain_auto
          ? 'green'
          : 'amber';

  const facts = standardFacts(ft8.mode);
  const maxSectorCount = conditions
    ? Math.max(1, ...conditions.sectorCounts)
    : 1;

  return (
    <div className="flex flex-col gap-4 pb-20 sm:pb-4">
      {/* Persistent FT8 Dashboard Header matching draw_header() in ft8_dashboard.cpp:365-391 */}
      <header className="flex flex-col gap-3 pb-3 border-b border-[#00bcff]/20">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="min-w-0">
            <div className="flex items-baseline flex-wrap gap-x-2.5 gap-y-1">
              <h1 className="orc-display text-xl sm:text-2xl font-bold tracking-wide text-white">
                {familyTitle(ft8.mode)}
              </h1>
              <span className="text-xs font-semibold orc-display tracking-wider text-[#6bff00]">
                RECEIVE ONLY
              </span>
              <span className="text-[#4a6578]" aria-hidden="true">·</span>
              <span
                className={`text-sm sm:text-base font-bold orc-tabular ${
                  ft8.dial_custom ? 'text-[#ff9a2e]' : 'text-[#29c7ff]'
                }`}
              >
                {ft8.dial_custom ? 'CUSTOM' : activeBand.label} {formatDialMhz(ft8.dial_hz)}
              </span>
            </div>
            <p className="text-xs text-[#8fa6b8] mt-0.5">
              {isPreview ? (
                <>
                  <span className="text-[#ff9a2e] font-medium">Simulated Preview FT8 DSP</span>
                  {' · '}
                  <code className="text-[#d4e1ec]">open=ft8</code> is not in firmware{' '}
                  <code className="text-[#d4e1ec]">web_command.hpp</code>; decodes, waterfall, Hunter, gain &amp; HeardDb are preview-simulated
                </>
              ) : (
                <>
                  <span className="text-[#ff9a2e] font-medium">Hardware Mode — Firmware FT8 LAN API Not Exposed</span>
                  {' · '}
                  <code className="text-[#d4e1ec]">open=ft8</code> is absent from{' '}
                  <code className="text-[#d4e1ec]">web_command.hpp</code> and{' '}
                  <code className="text-[#d4e1ec]">tune=</code> routes to{' '}
                  <code className="text-[#d4e1ec]">RtlBand::shortwave</code> instead of{' '}
                  <code className="text-[#d4e1ec]">ft8_runtime</code>; controls disabled until firmware FT8 HTTP/WS endpoints exist
                </>
              )}
            </p>
          </div>

          <div className="flex items-center gap-2 shrink-0">
            <button
              type="button"
              onClick={() => setClockOpen(true)}
              className="min-h-[40px] px-3 inline-flex items-center gap-1.5 rounded border border-[#00bcff]/35 bg-[#071320] text-xs sm:text-sm font-semibold orc-tabular text-white hover:border-[#00bcff] whitespace-nowrap"
              title="UTC slot clock & sync"
            >
              <Clock className={`w-4 h-4 ${chipToneClass(clockChip.tone)}`} />
              <span>UTC {utcStr}</span>
            </button>
            <button
              type="button"
              onClick={() => setInfoOpen(true)}
              className="min-h-[40px] min-w-[40px] px-2.5 inline-flex items-center justify-center gap-1.5 rounded border border-[#00bcff]/45 bg-[#0a1826] text-xs font-semibold text-[#29c7ff] hover:border-[#6bff00] hover:text-[#6bff00] whitespace-nowrap"
              aria-label="About this FT8 page"
              title="About this page (verbatim Tab5 guide)"
            >
              <Info className="w-4 h-4" />
              <span className="hidden md:inline">INFO</span>
            </button>
          </div>
        </div>

        {/* Desktop & Tablet 6-Tab Bar matching enum class Tab in ft8_dashboard.hpp:11 */}
        <nav
          aria-label="FT8 dashboard screens"
          className="hidden sm:flex items-center gap-1.5 bg-[#060f1a] p-1 rounded-md border border-[#00bcff]/20 overflow-x-auto"
        >
          {FT8_TABS.map((item) => {
            const Icon = item.icon;
            const active = tab === item.id;
            return (
              <button
                key={item.id}
                type="button"
                onClick={() => setTab(item.id)}
                className={`flex-1 min-h-[40px] px-3 inline-flex items-center justify-center gap-1.5 rounded text-xs font-semibold orc-display tracking-wider whitespace-nowrap transition-colors ${
                  active
                    ? 'bg-[#0d2236] text-[#6bff00] border border-[#6bff00]/55'
                    : 'text-[#9bb2c4] hover:text-white border border-transparent hover:bg-[#0a1724]'
                }`}
              >
                <Icon className="w-3.5 h-3.5 shrink-0" />
                <span>{item.label}</span>
              </button>
            );
          })}
        </nav>
      </header>

      {/* ================================================================= */}
      {/* SCREEN 1: LIVE (apps/orcsdr-tab5/ui/ft8_dashboard.cpp:498-634)    */}
      {/* ================================================================= */}
      {tab === 'live' && (
        <div className="flex flex-col gap-4">
          {/* 6 Top Chips matching draw_live() lines 513-570 */}
          <div className="grid grid-cols-2 sm:grid-cols-3 lg:grid-cols-6 gap-2.5">
            {/* Chip 1: DIAL / TAP TO TUNE */}
            <button
              type="button"
              disabled={!ft8.expert_tuning}
              onClick={() => ft8.expert_tuning && setTuneOpen(true)}
              className={`orc-panel rounded-lg p-3 text-left transition-colors ${
                ft8.expert_tuning
                  ? 'border-[#29c7ff]/65 hover:border-[#6bff00] cursor-pointer'
                  : 'cursor-default'
              }`}
            >
              <div
                className={`text-[10px] orc-display tracking-wider ${
                  ft8.expert_tuning ? 'text-[#29c7ff]' : 'text-[#7c96aa]'
                }`}
              >
                {ft8.expert_tuning ? 'TAP TO TUNE' : 'DIAL'}
              </div>
              <div
                className={`mt-1 text-sm sm:text-base font-bold orc-tabular truncate ${
                  ft8.dial_custom ? 'text-[#ff9a2e]' : 'text-white'
                }`}
              >
                {formatDialMhz(ft8.dial_hz)}
              </div>
            </button>

            {/* Chip 2: MODE - TAP */}
            <button
              type="button"
              onClick={() => setModeOpen(true)}
              className="orc-panel rounded-lg p-3 text-left border-[#00bcff]/40 hover:border-[#6bff00] transition-colors cursor-pointer"
            >
              <div className="text-[10px] orc-display tracking-wider text-[#29c7ff]">
                MODE - TAP
              </div>
              <div className="mt-1 text-sm sm:text-base font-bold orc-display text-[#6bff00] truncate">
                {modeName(ft8.mode)}
              </div>
            </button>

            {/* Chip 3: AUDIO PASS */}
            <div className="orc-panel rounded-lg p-3 text-left">
              <div className="text-[10px] orc-display tracking-wider text-[#7c96aa]">
                AUDIO PASS
              </div>
              <div className="mt-1 text-sm sm:text-base font-bold orc-tabular text-[#d4e1ec]">
                200-3000 Hz
              </div>
            </div>

            {/* Chip 4: CLOCK - TAP */}
            <button
              type="button"
              onClick={() => setClockOpen(true)}
              className="orc-panel rounded-lg p-3 text-left border-[#00bcff]/40 hover:border-[#6bff00] transition-colors cursor-pointer"
            >
              <div className="text-[10px] orc-display tracking-wider text-[#29c7ff]">
                {clockChip.title}
              </div>
              <div
                className={`mt-1 text-sm sm:text-base font-bold orc-tabular truncate ${chipToneClass(
                  clockChip.tone,
                )}`}
              >
                {clockChip.value}
              </div>
            </button>

            {/* Chip 5: DECODER */}
            <div className="orc-panel rounded-lg p-3 text-left">
              <div className="text-[10px] orc-display tracking-wider text-[#7c96aa]">
                DECODER
              </div>
              <div
                className={`mt-1 text-sm sm:text-base font-bold orc-display truncate ${decoderTone(
                  ft8.decoder_state,
                )}`}
              >
                {decoderStateName(ft8.decoder_state)}
              </div>
            </div>

            {/* Chip 6: GAIN - TAP */}
            <button
              type="button"
              onClick={() => setGainOpen(true)}
              className="orc-panel rounded-lg p-3 text-left border-[#00bcff]/40 hover:border-[#6bff00] transition-colors cursor-pointer"
            >
              <div className="text-[10px] orc-display tracking-wider text-[#29c7ff]">
                GAIN - TAP
              </div>
              <div
                className={`mt-1 text-sm sm:text-base font-bold orc-tabular truncate ${chipToneClass(
                  gainChipTone,
                )}`}
              >
                {gainChipValue}
              </div>
            </button>
          </div>

          {/* Waterfall (8 cols) + Slot Dial (4 cols) */}
          <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-stretch">
            <div className="lg:col-span-8">
              <Ft8WaterfallCanvas
                waterfall={waterfall}
                mode={ft8.mode}
                decoderState={ft8.decoder_state}
                clockValid={ft8.clock_valid}
                memFree={ft8.mem_free}
                memLargest={ft8.mem_largest}
                memNeeded={ft8.mem_needed}
                memHolders={ft8.mem_holders}
                isPreview={isPreview}
                onFreeMemory={() => void onPreviewFt8Action('free_memory')}
              />
            </div>
            <div className="lg:col-span-4">
              <Ft8SlotDial
                mode={ft8.mode}
                clockValid={ft8.clock_valid}
                decoderState={ft8.decoder_state}
                candidateCount={ft8.candidate_count}
                lastSlotDecodes={ft8.last_slot_decodes}
              />
            </div>
          </div>

          {/* LATEST DECODES (newest 3 rows matching ft8_dashboard.cpp:620-634) */}
          <section className="orc-panel rounded-lg p-4 space-y-2.5">
            <div className="flex items-center justify-between gap-2 flex-wrap">
              <h2 className="orc-display text-xs sm:text-sm font-semibold tracking-wider text-[#29c7ff]">
                LATEST DECODES
              </h2>
              <div className="flex items-center gap-3 text-xs">
                <span className="orc-tabular text-[#8fa6b8]">
                  {sessionStats.total} this session
                </span>
                <button
                  type="button"
                  onClick={() => setTab('decodes')}
                  className="text-[#6bff00] hover:underline font-medium"
                >
                  Open DECODES →
                </button>
              </div>
            </div>

            {newestDecodes.length === 0 ? (
              <p className="text-sm text-[#8fa6b8] py-3">
                No decodes yet — waiting for the next UTC slot boundary.
              </p>
            ) : (
              <div className="divide-y divide-[#00bcff]/15">
                {newestDecodes.slice(0, 3).map((d) => {
                  const marker = rowFlagMarker(d.flags);
                  const isNew = Boolean(d.flags & FT8_DECODE_FLAGS.new_station);
                  return (
                    <button
                      key={d.id}
                      type="button"
                      disabled={!d.callsign}
                      onClick={() => d.callsign && setStationCall(d.callsign)}
                      className="w-full py-2 px-2 -mx-2 rounded hover:bg-[#0c1d2e] transition-colors flex flex-wrap items-center gap-x-4 gap-y-1 text-left orc-tabular text-xs sm:text-sm disabled:cursor-default"
                    >
                      <span
                        className={`w-1.5 h-5 rounded-xs shrink-0 ${marker.colorClass}`}
                        title={marker.label}
                      />
                      <span className="text-[#8fa6b8] w-[68px] shrink-0">
                        {formatUtcTime(d.utc_epoch)}
                      </span>
                      <span className="text-white font-semibold w-[52px] shrink-0">
                        {formatSnr(d)} dB
                      </span>
                      <span className="text-[#8fa6b8] w-[46px] shrink-0">
                        {formatDtMs(d.dt_ms)}s
                      </span>
                      <span className="text-[#29c7ff] w-[64px] shrink-0">
                        {d.audio_hz} Hz
                      </span>
                      <span className="flex-1 min-w-[160px] text-[#e8eef4] font-medium">
                        {d.message}
                      </span>
                      {isNew && (
                        <span className="text-[11px] font-bold orc-display text-[#6bff00]">
                          NEW
                        </span>
                      )}
                    </button>
                  );
                })}
              </div>
            )}
          </section>
        </div>
      )}

      {/* ================================================================= */}
      {/* SCREEN 2: DECODES (apps/orcsdr-tab5/ui/ft8_dashboard.cpp:636-740) */}
      {/* ================================================================= */}
      {tab === 'decodes' && (
        <div className="flex flex-col gap-4">
          {/* 6 Top Summary Chips matching draw_decodes() lines 641-653 */}
          <div className="grid grid-cols-2 sm:grid-cols-3 lg:grid-cols-6 gap-2.5">
            <div className="orc-panel rounded-lg p-3">
              <div className="text-[10px] orc-display tracking-wider text-[#7c96aa]">
                SESSION
              </div>
              <div className="mt-1 text-sm sm:text-base font-bold orc-tabular text-white">
                {sessionStats.total} decodes
              </div>
            </div>
            <div className="orc-panel rounded-lg p-3">
              <div className="text-[10px] orc-display tracking-wider text-[#7c96aa]">
                UNIQUE CALLS
              </div>
              <div className="mt-1 text-sm sm:text-base font-bold orc-tabular text-[#6bff00]">
                {sessionStats.uniqueCalls}
              </div>
            </div>
            <div className="orc-panel rounded-lg p-3">
              <div className="text-[10px] orc-display tracking-wider text-[#7c96aa]">
                CQ CALLS
              </div>
              <div className="mt-1 text-sm sm:text-base font-bold orc-tabular text-[#29c7ff]">
                {sessionStats.cqCount}
              </div>
            </div>
            <div className="orc-panel rounded-lg p-3">
              <div className="text-[10px] orc-display tracking-wider text-[#7c96aa]">
                FARTHEST
              </div>
              <div className="mt-1 text-sm sm:text-base font-bold orc-tabular text-white">
                {sessionStats.farthestKm !== null
                  ? `${Math.round(sessionStats.farthestKm)} km`
                  : '--'}
              </div>
            </div>
            <button
              type="button"
              onClick={() => setClockOpen(true)}
              className="orc-panel rounded-lg p-3 text-left border-[#00bcff]/40 hover:border-[#6bff00] cursor-pointer"
            >
              <div className="text-[10px] orc-display tracking-wider text-[#29c7ff]">
                {clockChip.title}
              </div>
              <div
                className={`mt-1 text-sm sm:text-base font-bold orc-tabular truncate ${chipToneClass(
                  clockChip.tone,
                )}`}
              >
                {clockChip.value}
              </div>
            </button>
            <div className="orc-panel rounded-lg p-3">
              <div className="text-[10px] orc-display tracking-wider text-[#7c96aa]">
                DECODER
              </div>
              <div
                className={`mt-1 text-sm sm:text-base font-bold orc-display ${decoderTone(
                  ft8.decoder_state,
                )}`}
              >
                {decoderStateName(ft8.decoder_state)}
              </div>
            </div>
          </div>

          <section className="orc-panel rounded-lg p-4 space-y-3">
            {/* Explicit text + swatch legend for row status marker */}
            <div className="flex flex-wrap items-center justify-between gap-2 text-xs text-[#8fa6b8]">
              <div className="flex flex-wrap items-center gap-x-4 gap-y-1">
                <span className="inline-flex items-center gap-1.5">
                  <span className="w-2 h-3 rounded-xs bg-[#6bff00]" />
                  First time heard
                </span>
                <span className="inline-flex items-center gap-1.5">
                  <span className="w-2 h-3 rounded-xs bg-[#29c7ff]" />
                  Heard before
                </span>
                <span className="inline-flex items-center gap-1.5">
                  <span className="w-2 h-3 rounded-xs bg-[#ff9a2e]" />
                  Worked
                </span>
              </div>
              <span>Tap any row for Station History</span>
            </div>

            {pageDecodes.length === 0 ? (
              <div className="py-10 text-center text-sm text-[#8fa6b8]">
                No decodes in this session yet.
              </div>
            ) : (
              <>
                {/* Desktop & Tablet 9-Column Table matching ft8_dashboard.cpp:668-716 */}
                <div className="hidden md:block overflow-x-auto">
                  <table className="w-full text-left border-collapse orc-tabular text-sm">
                    <thead>
                      <tr className="border-b border-[#00bcff]/25 text-[11px] orc-display tracking-wider text-[#29c7ff]">
                        <th className="py-2 pr-2 w-3" aria-label="History marker" />
                        <th className="py-2 px-2">UTC</th>
                        <th className="py-2 px-2">SNR</th>
                        <th className="py-2 px-2">DT</th>
                        <th className="py-2 px-2">DF</th>
                        <th className="py-2 px-2">TYPE</th>
                        <th className="py-2 px-2">MESSAGE</th>
                        <th className="py-2 px-2">GRID</th>
                        <th className="py-2 px-2">DIST</th>
                        <th className="py-2 pl-2">BRG</th>
                      </tr>
                    </thead>
                    <tbody className="divide-y divide-[#00bcff]/12">
                      {pageDecodes.map((d) => {
                        const marker = rowFlagMarker(d.flags);
                        const isNew = Boolean(d.flags & FT8_DECODE_FLAGS.new_station);
                        const center = maidenheadValid(d.grid) ? maidenheadCenter(d.grid) : null;
                        const geom =
                          ft8.station_known && center
                            ? distanceBearing(
                                {
                                  latitude: ft8.station_latitude,
                                  longitude: ft8.station_longitude,
                                },
                                center,
                              )
                            : null;
                        return (
                          <tr
                            key={d.id}
                            onClick={() => d.callsign && setStationCall(d.callsign)}
                            className={`hover:bg-[#0c1e30] transition-colors ${
                              d.callsign ? 'cursor-pointer' : ''
                            }`}
                          >
                            <td className="py-2.5 pr-2">
                              <span
                                className={`block w-1.5 h-5 rounded-xs ${marker.colorClass}`}
                                title={marker.label}
                              />
                            </td>
                            <td className="py-2.5 px-2 text-[#a6bccd]">
                              {formatUtcTime(d.utc_epoch)}
                            </td>
                            <td className="py-2.5 px-2 font-semibold text-white">
                              {formatSnr(d)}
                            </td>
                            <td className="py-2.5 px-2 text-[#a6bccd]">
                              {formatDtMs(d.dt_ms)}
                            </td>
                            <td className="py-2.5 px-2 text-[#29c7ff]">
                              {d.audio_hz}
                            </td>
                            <td className="py-2.5 px-2">
                              <span
                                className={
                                  d.kind === 'cq'
                                    ? 'text-[#6bff00] font-semibold'
                                    : d.kind === 'qso'
                                      ? 'text-[#ffe633]'
                                      : 'text-[#8fa6b8]'
                                }
                              >
                                {kindName(d.kind)}
                              </span>
                            </td>
                            <td className="py-2.5 px-2 text-[#e8eef4] font-medium">
                              <span>{d.message}</span>
                              {isNew && (
                                <span className="ml-2 text-[11px] font-bold orc-display text-[#6bff00]">
                                  NEW
                                </span>
                              )}
                            </td>
                            <td className="py-2.5 px-2 text-[#6bff00]">
                              {d.grid || '--'}
                            </td>
                            <td className="py-2.5 px-2 text-[#d4e1ec]">
                              {geom ? `${Math.round(geom.distanceKm)} km` : '--'}
                            </td>
                            <td className="py-2.5 pl-2 text-[#a6bccd]">
                              {geom ? `${Math.round(geom.bearingDeg)}°` : '--'}
                            </td>
                          </tr>
                        );
                      })}
                    </tbody>
                  </table>
                </div>

                {/* Mobile Dense Row Cards (zero horizontal scrolling) */}
                <div className="md:hidden divide-y divide-[#00bcff]/15">
                  {pageDecodes.map((d) => {
                    const marker = rowFlagMarker(d.flags);
                    const isNew = Boolean(d.flags & FT8_DECODE_FLAGS.new_station);
                    const center = maidenheadValid(d.grid) ? maidenheadCenter(d.grid) : null;
                    const geom =
                      ft8.station_known && center
                        ? distanceBearing(
                            {
                              latitude: ft8.station_latitude,
                              longitude: ft8.station_longitude,
                            },
                            center,
                          )
                        : null;
                    return (
                      <button
                        key={d.id}
                        type="button"
                        onClick={() => d.callsign && setStationCall(d.callsign)}
                        className="w-full py-2.5 text-left flex gap-2.5 items-start"
                      >
                        <span
                          className={`w-1.5 self-stretch rounded-xs shrink-0 mt-0.5 ${marker.colorClass}`}
                          title={marker.label}
                        />
                        <div className="flex-1 min-w-0 space-y-1 orc-tabular">
                          <div className="flex items-center justify-between gap-2 text-xs">
                            <span className="text-[#8fa6b8]">
                              {formatUtcTime(d.utc_epoch)} ·{' '}
                              <span
                                className={
                                  d.kind === 'cq' ? 'text-[#6bff00] font-semibold' : 'text-[#ffe633]'
                                }
                              >
                                {kindName(d.kind)}
                              </span>
                            </span>
                            <span className="text-white font-semibold">
                              {formatSnr(d)} dB · {formatDtMs(d.dt_ms)}s ·{' '}
                              <span className="text-[#29c7ff]">{d.audio_hz} Hz</span>
                            </span>
                          </div>
                          <div className="text-sm font-medium text-[#e8eef4] flex items-center gap-2">
                            <span className="truncate">{d.message}</span>
                            {isNew && (
                              <span className="text-[10px] font-bold orc-display text-[#6bff00] shrink-0">
                                NEW
                              </span>
                            )}
                          </div>
                          <div className="text-xs text-[#8fa6b8]">
                            Grid <span className="text-[#6bff00]">{d.grid || '--'}</span>
                            {' · '}
                            {geom
                              ? `${Math.round(geom.distanceKm)} km · ${Math.round(geom.bearingDeg)}°`
                              : 'Distance/bearing unavailable'}
                          </div>
                        </div>
                      </button>
                    );
                  })}
                </div>
              </>
            )}

            {/* Pagination & CLEAR Footer matching ft8_dashboard.cpp:718-738 */}
            <div className="pt-3 border-t border-[#00bcff]/20 flex flex-wrap items-center justify-between gap-3">
              <div className="flex items-center gap-2">
                <button
                  type="button"
                  disabled={clampedPage <= 0}
                  onClick={() => setDecodesPage((p) => Math.max(0, p - 1))}
                  className="min-h-[40px] px-3.5 inline-flex items-center gap-1 rounded border border-[#00bcff]/40 bg-[#0a1826] text-xs font-semibold text-white hover:border-[#00bcff] disabled:opacity-35"
                >
                  <ChevronLeft className="w-4 h-4" />
                  NEWER
                </button>
                <button
                  type="button"
                  disabled={clampedPage + 1 >= totalDecodePages}
                  onClick={() => setDecodesPage((p) => Math.min(totalDecodePages - 1, p + 1))}
                  className="min-h-[40px] px-3.5 inline-flex items-center gap-1 rounded border border-[#00bcff]/40 bg-[#0a1826] text-xs font-semibold text-white hover:border-[#00bcff] disabled:opacity-35"
                >
                  OLDER
                  <ChevronRight className="w-4 h-4" />
                </button>
                <span className="text-xs orc-tabular text-[#8fa6b8] ml-1">
                  PAGE {clampedPage + 1}/{totalDecodePages}
                </span>
              </div>

              <div className="flex items-center gap-3">
                <span className="text-[11px] text-[#7c96aa] hidden sm:inline">
                  Clears on-screen list only (SD logs untouched)
                </span>
                <button
                  type="button"
                  disabled={!isPreview || ft8.decodes.length === 0}
                  onClick={() => {
                    setDecodesPage(0);
                    void onPreviewFt8Action('clear_decodes');
                  }}
                  className="min-h-[40px] px-4 inline-flex items-center gap-1.5 rounded border border-[#ff3b3b]/55 bg-[#240b0e] text-xs font-semibold text-[#ff6b6b] hover:border-[#ff3b3b] hover:text-white disabled:opacity-35"
                >
                  <Trash2 className="w-3.5 h-3.5" />
                  CLEAR
                </button>
              </div>
            </div>
          </section>
        </div>
      )}

      {/* ================================================================= */}
      {/* SCREEN 3: MAP (apps/orcsdr-tab5/ui/ft8_dashboard.cpp:742-860)     */}
      {/* ================================================================= */}
      {tab === 'map' && (
        <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-start">
          {/* Left 8 cols: Whole-World Maidenhead Grid Map */}
          <section className="lg:col-span-8 orc-panel rounded-lg p-4 space-y-3">
            <div className="flex flex-wrap items-center justify-between gap-2">
              <div className="flex items-baseline gap-2.5 flex-wrap">
                <h2 className="orc-display text-xs sm:text-sm font-semibold tracking-wider text-[#29c7ff]">
                  MAIDENHEAD GRID
                </h2>
                <span className="text-xs text-[#8fa6b8]">WHOLE WORLD</span>
                <span className="text-[11px] orc-tabular text-[#7c96aa]">
                  {worldData
                    ? `${worldData.segments.length} Natural Earth vectors`
                    : 'Equirectangular grid'}
                </span>
              </div>
              <button
                type="button"
                disabled={!isPreview}
                onClick={() => void onPreviewFt8Action('toggle_map_labels')}
                className={`min-h-[38px] px-3.5 rounded border text-xs font-semibold orc-display tracking-wider whitespace-nowrap disabled:opacity-45 ${
                  ft8.map_labels
                    ? 'border-[#6bff00]/65 bg-[#0c2415] text-[#6bff00]'
                    : 'border-[#00bcff]/40 bg-[#0a1826] text-[#a6bccd]'
                }`}
              >
                {ft8.map_labels ? 'LABELS ON' : 'LABELS OFF'}
              </button>
            </div>

            <Ft8WorldMapCanvas
              world={worldData}
              decodes={ft8.decodes}
              stationKnown={ft8.station_known}
              stationLatitude={ft8.station_latitude}
              stationLongitude={ft8.station_longitude}
              stationGrid={ft8.station_grid}
              labelsOn={ft8.map_labels}
              highlightedCall={highlightedCall}
              onSelectCall={(call) => setStationCall(call)}
            />

            <div className="flex flex-wrap items-center justify-between gap-2 text-[11px] text-[#8fa6b8]">
              <div className="flex flex-wrap items-center gap-x-3 gap-y-1">
                <span className="inline-flex items-center gap-1.5">
                  <span className="w-2.5 h-2.5 rounded-full bg-[#6bff00]" />
                  CQ station
                </span>
                <span className="inline-flex items-center gap-1.5">
                  <span className="w-2.5 h-2.5 rounded-full bg-[#ffe633]" />
                  QSO station
                </span>
                <span className="inline-flex items-center gap-1.5">
                  <Crosshair className="w-3 h-3 text-white" />
                  {ft8.station_known ? `YOU (${ft8.station_grid || 'SET'})` : 'YOU (location unset)'}
                </span>
              </div>
              <span className="orc-tabular text-[#7c96aa]">
                {worldData?.credit || 'Made with Natural Earth'} · Polar caps: grid only
              </span>
            </div>
          </section>

          {/* Right 4 cols: RECENT GRIDS (up to 7 newest valid-grid decodes matching kMaxRecent = 7) */}
          <section className="lg:col-span-4 orc-panel rounded-lg p-4 space-y-3">
            <div className="flex items-center justify-between gap-2">
              <h2 className="orc-display text-xs sm:text-sm font-semibold tracking-wider text-[#29c7ff]">
                RECENT GRIDS
              </h2>
              <span className="text-xs orc-tabular text-[#8fa6b8]">
                {recentGrids.length} plotted
              </span>
            </div>

            {recentGrids.length === 0 ? (
              <div className="py-6 text-sm text-[#8fa6b8] space-y-2">
                <p>No decoded stations with a Maidenhead grid locator yet.</p>
                {modeIsJs8(ft8.mode) && (
                  <p className="text-xs text-[#ff9a2e]">
                    JS8 heartbeat replies do not carry a grid, so a JS8 map stays empty until frames that include a grid are decoded.
                  </p>
                )}
              </div>
            ) : (
              <div className="divide-y divide-[#00bcff]/15">
                {recentGrids.map(({ decode, distanceKm, bearingDeg }) => {
                  const isHl = highlightedCall === decode.callsign;
                  return (
                    <button
                      key={decode.callsign}
                      type="button"
                      onMouseEnter={() => setHighlightedCall(decode.callsign)}
                      onMouseLeave={() => setHighlightedCall(null)}
                      onClick={() => setStationCall(decode.callsign)}
                      className={`w-full py-2.5 px-2 -mx-2 rounded text-left transition-colors orc-tabular flex items-center justify-between gap-2 ${
                        isHl ? 'bg-[#0e2438]' : 'hover:bg-[#0b1b2b]'
                      }`}
                    >
                      <div className="min-w-0">
                        <div className="flex items-center gap-2">
                          <span
                            className={`w-2 h-2 rounded-full shrink-0 ${
                              decode.kind === 'cq' ? 'bg-[#6bff00]' : 'bg-[#ffe633]'
                            }`}
                          />
                          <span className="font-bold text-white truncate">
                            {decode.callsign}
                          </span>
                          <span className="text-xs font-semibold text-[#6bff00]">
                            {decode.grid}
                          </span>
                        </div>
                        <div className="text-xs text-[#8fa6b8] pl-4">
                          {distanceKm !== null && bearingDeg !== null
                            ? `${Math.round(distanceKm)} km · ${Math.round(bearingDeg)}° (${SECTOR_NAMES[bearingSector(bearingDeg)]})`
                            : 'Set location for distance/bearing'}
                        </div>
                      </div>
                      <span className="text-xs font-semibold text-[#29c7ff] shrink-0">
                        {formatSnr(decode)} dB
                      </span>
                    </button>
                  );
                })}
              </div>
            )}
          </section>
        </div>
      )}

      {/* ================================================================= */}
      {/* SCREEN 4: HUNTER (apps/orcsdr-tab5/ui/ft8_dashboard.cpp:862-1010) */}
      {/* ================================================================= */}
      {tab === 'hunter' && (
        <div className="flex flex-col gap-4">
          {/* Hunter Control Strip */}
          <section className="orc-panel rounded-lg p-4 space-y-3">
            <div className="flex flex-wrap items-baseline justify-between gap-2">
              <div>
                <h2 className="orc-display text-sm sm:text-base font-bold tracking-wider text-[#29c7ff]">
                  FT8 HUNTER
                </h2>
                <p className="text-xs orc-tabular text-[#8fa6b8] mt-0.5">
                  QUIET → ENERGY → FT8 SIGNATURE → VALID DECODE
                </p>
              </div>
              <div className="flex items-center gap-3 text-xs orc-tabular">
                <span className="text-[#8fa6b8]">
                  STATUS:{' '}
                  <strong
                    className={
                      hunterRunning
                        ? 'text-[#ffe633]'
                        : ft8.hunter.phase === 'complete'
                          ? 'text-[#6bff00]'
                          : 'text-white'
                    }
                  >
                    {hunterPhaseName(ft8.hunter.phase)}
                  </strong>
                </span>
                {hunterRunning && ft8.hunter.current_band !== null && (
                  <span className="text-[#29c7ff]">
                    {hunterModeName(ft8.hunter.mode)} ·{' '}
                    {FT8_BANDS[ft8.hunter.current_band]?.label ?? '--'}
                  </span>
                )}
                {ft8.hunter.best_band !== null && (
                  <span className="text-[#6bff00] font-semibold">
                    BEST: {FT8_BANDS[ft8.hunter.best_band]?.label}
                  </span>
                )}
              </div>
            </div>

            <div className="flex flex-wrap items-center gap-2">
              <button
                type="button"
                disabled={!isPreview || ft8.mode !== 'ft8' || hunterRunning}
                onClick={() => void onPreviewFt8Action('start_hunt_fast')}
                className="min-h-[42px] px-4 inline-flex items-center gap-1.5 rounded border border-[#6bff00]/65 bg-[#0c2415] text-xs font-bold orc-display tracking-wider text-[#6bff00] hover:bg-[#12361f] disabled:opacity-35 disabled:cursor-not-allowed whitespace-nowrap"
              >
                <Play className="w-3.5 h-3.5" />
                FAST HUNT
              </button>
              <button
                type="button"
                disabled={!isPreview || ft8.mode !== 'ft8' || hunterRunning}
                onClick={() => void onPreviewFt8Action('start_hunt_decode')}
                className="min-h-[42px] px-4 inline-flex items-center gap-1.5 rounded border border-[#00bcff]/60 bg-[#0a2135] text-xs font-bold orc-display tracking-wider text-[#29c7ff] hover:border-[#29c7ff] disabled:opacity-35 disabled:cursor-not-allowed whitespace-nowrap"
              >
                <Radar className="w-3.5 h-3.5" />
                DECODE HUNT
              </button>
              <button
                type="button"
                disabled={!isPreview || !hunterRunning}
                onClick={() => void onPreviewFt8Action('stop_hunt')}
                className="min-h-[42px] px-4 inline-flex items-center gap-1.5 rounded border border-[#ff3b3b]/60 bg-[#240b0e] text-xs font-bold orc-display tracking-wider text-[#ff6b6b] hover:text-white disabled:opacity-35 disabled:cursor-not-allowed whitespace-nowrap"
              >
                <Square className="w-3.5 h-3.5" />
                STOP
              </button>
              <button
                type="button"
                disabled={!isPreview || ft8.hunter.best_band === null || hunterRunning}
                onClick={() => void handleLockHunterBest()}
                className="min-h-[42px] px-4 inline-flex items-center gap-1.5 rounded border border-[#ffe633]/65 bg-[#241f09] text-xs font-bold orc-display tracking-wider text-[#ffe633] hover:bg-[#332c0d] disabled:opacity-35 disabled:cursor-not-allowed whitespace-nowrap"
              >
                LISTEN BEST
                {ft8.hunter.best_band !== null && ` (${FT8_BANDS[ft8.hunter.best_band]?.label})`}
              </button>
            </div>

            {ft8.mode !== 'ft8' && (
              <p className="text-xs text-[#ff9a2e]">
                The Hunter uses FT8 today. FT4 and JS8 hunts are not available yet. Tap any band card below to tune its {modeName(ft8.mode)} dial frequency directly.
              </p>
            )}
          </section>

          {/* 12-Band Grid (160m..2m) matching draw_hunter_band() lines 928-1006 */}
          <div className="grid grid-cols-2 sm:grid-cols-3 xl:grid-cols-4 gap-3">
            {FT8_BANDS.map((band) => {
              const info = ft8.hunter.results[band.index];
              const isSelected = ft8.selected_band === band.index && !ft8.dial_custom;
              const isScanning =
                hunterRunning && ft8.hunter.current_band === band.index;
              const isBest = ft8.hunter.best_band === band.index;
              const dialHz = modeDialHz(band.index, ft8.mode);

              let evidenceLabel = band.common ? 'NOT CHECKED' : 'OPTIONAL';
              let evidenceColor = 'text-[#7c96aa]';
              if (isScanning) {
                evidenceLabel = hunterPhaseName(ft8.hunter.phase);
                evidenceColor = 'text-[#ffe633]';
              } else if (info?.visited) {
                evidenceLabel = hunterEvidenceName(info.evidence);
                evidenceColor =
                  info.evidence === 'decoded'
                    ? 'text-[#6bff00]'
                    : info.evidence === 'signature'
                      ? 'text-[#29c7ff]'
                      : info.evidence === 'energy'
                        ? 'text-[#ffe633]'
                        : 'text-[#8fa6b8]';
              }

              return (
                <button
                  key={band.label}
                  type="button"
                  disabled={!isPreview}
                  title={isPreview ? `Tune simulated ${band.label} dial` : 'Requires firmware FT8 HTTP API (open=ft8 not in web_command.hpp)'}
                  onClick={() => void handleTuneBand(band.index)}
                  className={`orc-panel rounded-lg p-3.5 text-left transition-colors flex flex-col justify-between gap-2 min-h-[112px] cursor-pointer disabled:opacity-50 disabled:cursor-not-allowed ${
                    isScanning
                      ? 'border-[#ffe633] bg-[#1b1a0a]'
                      : isSelected
                        ? 'border-[#6bff00]/80 bg-[#0b2114]'
                        : isBest
                          ? 'border-[#29c7ff]/75 bg-[#0a1d2d]'
                          : 'hover:border-[#00bcff]/60'
                  }`}
                >
                  <div className="flex items-center justify-between gap-2">
                    <span className="orc-display text-lg font-bold text-white">
                      {band.label}
                    </span>
                    <div className="flex items-center gap-1.5 text-[10px] orc-display font-bold tracking-wider">
                      {isBest && <span className="text-[#ffe633]">BEST</span>}
                      {isSelected && <span className="text-[#6bff00]">ACTIVE</span>}
                    </div>
                  </div>

                  <div className="text-xs orc-tabular text-[#a6bccd]">
                    {formatDialMhz(dialHz)}
                  </div>

                  <div className="pt-1.5 border-t border-[#00bcff]/15 flex items-center justify-between gap-2 text-xs orc-tabular">
                    <span className={`font-bold orc-display tracking-wider ${evidenceColor}`}>
                      {evidenceLabel}
                    </span>
                    {info?.visited ? (
                      <span className="text-[11px] text-[#8fa6b8]">
                        {info.valid_decodes > 0
                          ? `${info.valid_decodes} dec`
                          : info.sync_candidates > 0
                            ? `${info.sync_candidates} sync`
                            : `${info.peak_dbfs.toFixed(0)} dBFS`}
                      </span>
                    ) : (
                      <span className="text-[11px] text-[#607b90]">Tap to tune</span>
                    )}
                  </div>
                </button>
              );
            })}
          </div>
        </div>
      )}

      {/* ================================================================= */}
      {/* SCREEN 5: HEARD (apps/orcsdr-tab5/ui/ft8_dashboard.cpp:1012-1145) */}
      {/* ================================================================= */}
      {tab === 'heard' && (
        <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-start">
          {/* Left 7 cols: UNIQUE STATIONS HEARD */}
          <section className="lg:col-span-7 orc-panel rounded-lg p-4 space-y-3">
            <div>
              <div className="flex items-center justify-between gap-2">
                <h2 className="orc-display text-xs sm:text-sm font-semibold tracking-wider text-[#29c7ff]">
                  UNIQUE STATIONS HEARD
                </h2>
                <span className="text-xs orc-tabular text-[#6bff00] font-semibold">
                  {uniqueHeard.length} callsigns
                </span>
              </div>
              <p className="text-xs text-[#8fa6b8] mt-0.5">
                Derived only from decoded callsigns; no Internet lookup. Tap a station to see its device history.
              </p>
            </div>

            {uniqueHeard.length === 0 ? (
              <p className="py-8 text-center text-sm text-[#8fa6b8]">
                No unique stations heard in this session yet.
              </p>
            ) : (
              <div className="divide-y divide-[#00bcff]/15">
                {uniqueHeard.map((d) => {
                  const marker = rowFlagMarker(d.flags);
                  const hist = ft8.heard_db[d.callsign];
                  return (
                    <button
                      key={d.callsign}
                      type="button"
                      onClick={() => setStationCall(d.callsign)}
                      className="w-full py-2.5 px-2 -mx-2 rounded hover:bg-[#0c1d2e] transition-colors text-left flex flex-wrap items-center justify-between gap-x-4 gap-y-1 orc-tabular"
                    >
                      <div className="flex items-center gap-2.5 min-w-[140px]">
                        <span
                          className={`w-1.5 h-5 rounded-xs shrink-0 ${marker.colorClass}`}
                          title={marker.label}
                        />
                        <span className="font-bold text-white text-sm">
                          {d.callsign}
                        </span>
                        <span className="text-xs font-semibold text-[#6bff00]">
                          {d.grid || '--'}
                        </span>
                      </div>
                      <div className="flex items-center gap-3 text-xs text-[#a6bccd]">
                        <span>
                          last <strong className="text-white">{formatSnr(d)} dB</strong>
                        </span>
                        <span className="text-[#29c7ff]">{d.audio_hz} Hz</span>
                        <span className={d.kind === 'cq' ? 'text-[#6bff00]' : 'text-[#ffe633]'}>
                          {kindName(d.kind)}
                        </span>
                        {hist && (
                          <span className="text-[#7c96aa]">{hist.count}×</span>
                        )}
                      </div>
                    </button>
                  );
                })}
              </div>
            )}
          </section>

          {/* Right 5 cols: CONDITIONS (ft8_conditions.cpp & draw_conditions_panel()) */}
          <section className="lg:col-span-5 orc-panel rounded-lg p-4 space-y-4">
            <div className="flex items-center justify-between gap-2">
              <h2 className="orc-display text-xs sm:text-sm font-semibold tracking-wider text-[#29c7ff]">
                CONDITIONS
              </h2>
              {conditions && (
                <span className="text-xs orc-tabular text-[#8fa6b8]">
                  {conditions.stations} stations with a grid
                </span>
              )}
            </div>

            {!ft8.station_known || !conditions ? (
              <div className="py-6 text-sm text-[#ff9a2e] space-y-2">
                <p>Set your location to see distance and direction.</p>
                <p className="text-xs text-[#8fa6b8]">
                  On Tab5, receiver coordinates come from Settings. In this preview you can toggle the simulated CN84 receiver location on the Setup tab.
                </p>
              </div>
            ) : conditions.stations === 0 ? (
              <div className="py-6 text-sm text-[#8fa6b8]">
                Waiting for decoded stations that include a Maidenhead grid locator.
              </div>
            ) : (
              <>
                <div className="grid grid-cols-2 gap-3 orc-tabular">
                  <div className="rounded border border-[#00bcff]/20 bg-[#06101b] p-3">
                    <div className="text-[10px] orc-display tracking-wider text-[#7c96aa]">
                      FARTHEST
                    </div>
                    <div className="mt-1 text-lg font-bold text-[#6bff00]">
                      {Math.round(conditions.farthestKm)} km
                    </div>
                    <div className="text-xs text-white font-semibold mt-0.5">
                      {conditions.farthestCall}
                    </div>
                    <div className="text-[11px] text-[#8fa6b8]">
                      {Math.round(conditions.farthestBearingDeg)}° (
                      {SECTOR_NAMES[bearingSector(conditions.farthestBearingDeg)]})
                    </div>
                  </div>
                  <div className="rounded border border-[#00bcff]/20 bg-[#06101b] p-3">
                    <div className="text-[10px] orc-display tracking-wider text-[#7c96aa]">
                      MEDIAN
                    </div>
                    <div className="mt-1 text-lg font-bold text-[#29c7ff]">
                      {Math.round(conditions.medianKm)} km
                    </div>
                    <div className="text-xs text-[#8fa6b8] mt-1">
                      From {ft8.station_grid || 'receiver'}
                    </div>
                  </div>
                </div>

                {/* 8-Sector Direction of Signals Bar Chart matching draw_conditions_panel() */}
                <div className="space-y-2">
                  <div className="text-xs orc-display tracking-wider text-[#29c7ff]">
                    DIRECTION OF SIGNALS
                  </div>
                  <div className="space-y-1.5 orc-tabular">
                    {SECTOR_NAMES.map((name, idx) => {
                      const count = conditions.sectorCounts[idx];
                      const pct = Math.round((count / maxSectorCount) * 100);
                      return (
                        <div key={name} className="flex items-center gap-2.5 text-xs">
                          <span className="w-7 font-semibold text-[#a6bccd]">{name}</span>
                          <div className="flex-1 h-4 rounded-xs bg-[#050c14] border border-[#00bcff]/15 overflow-hidden">
                            <div
                              className="h-full bg-[#29c7ff] transition-all duration-200"
                              style={{ width: count > 0 ? `${Math.max(6, pct)}%` : '0%' }}
                            />
                          </div>
                          <span className="w-6 text-right text-white font-semibold">
                            {count}
                          </span>
                        </div>
                      );
                    })}
                  </div>
                </div>
              </>
            )}
          </section>
        </div>
      )}

      {/* ================================================================= */}
      {/* SCREEN 6: SETUP (apps/orcsdr-tab5/ui/ft8_dashboard.cpp:1147-1260) */}
      {/* ================================================================= */}
      {tab === 'setup' && (
        <div className="flex flex-col gap-4">
          <section className="orc-panel rounded-lg p-4 space-y-4">
            <div>
              <h2 className="orc-display text-sm sm:text-base font-bold tracking-wider text-[#29c7ff]">
                RX SETUP · DECODE MODE
              </h2>
              <p className="text-xs text-[#8fa6b8] mt-0.5">
                Choose the digital standard to receive. OrcSDR is receive-only and never transmits.
              </p>
            </div>

            {/* 3 Family Buttons: FT8 / FT4 / JS8CALL */}
            <div className="grid grid-cols-3 gap-2.5">
              {(
                [
                  { family: 0 as const, target: 'ft8' as Ft8DigitalMode },
                  { family: 1 as const, target: 'ft4' as Ft8DigitalMode },
                  { family: 2 as const, target: 'js8_normal' as Ft8DigitalMode },
                ] as const
              ).map(({ family, target }) => {
                const avail = isPreview && familyAvailable(ft8.decoder_capabilities, family);
                const selected = modeFamilyIndex(ft8.mode) === family;
                return (
                  <button
                    key={family}
                    type="button"
                    disabled={!avail}
                    onClick={() => void handleSelectMode(target)}
                    className={`min-h-[54px] rounded border text-sm font-bold orc-display tracking-wider transition-colors disabled:opacity-35 ${
                      selected
                        ? 'border-[#6bff00]/80 bg-[#0c2415] text-[#6bff00]'
                        : 'border-[#00bcff]/45 bg-[#0a1826] text-white hover:border-[#00bcff]'
                    }`}
                  >
                    {modeFamilyName(family)}
                  </button>
                );
              })}
            </div>

            {/* Conditional 5-Button JS8 Submode Row matching ft8_dashboard.cpp:1182-1200 */}
            {modeIsJs8(ft8.mode) && (
              <div className="space-y-1.5">
                <div className="text-[11px] orc-display tracking-wider text-[#8fa6b8]">
                  JS8CALL SPEED SUBMODE (ONLY NORMAL 15s VERIFIED TODAY)
                </div>
                <div className="grid grid-cols-2 sm:grid-cols-5 gap-2">
                  {JS8_SUBMODES.map((sub) => {
                    const avail = isPreview && modeSupported(ft8.decoder_capabilities, sub.mode);
                    const selected = ft8.mode === sub.mode;
                    return (
                      <button
                        key={sub.mode}
                        type="button"
                        disabled={!avail}
                        onClick={() => void handleSelectMode(sub.mode)}
                        className={`min-h-[42px] px-2 rounded border text-xs font-bold orc-tabular whitespace-nowrap disabled:opacity-35 disabled:cursor-not-allowed ${
                          selected
                            ? 'border-[#6bff00]/80 bg-[#0c2415] text-[#6bff00]'
                            : 'border-[#00bcff]/30 bg-[#08131f] text-[#8fa6b8]'
                        }`}
                      >
                        {sub.label}
                      </button>
                    );
                  })}
                </div>
              </div>
            )}

            {/* Full-Width EXPERT TUNING Checkbox Bar matching ft8_dashboard.cpp:1202-1220 */}
            <button
              type="button"
              disabled={!isPreview}
              onClick={() =>
                void onPreviewFt8Action('set_expert', !ft8.expert_tuning)
              }
              className={`w-full min-h-[54px] px-4 py-3 rounded border text-left flex items-center justify-between gap-3 transition-colors disabled:opacity-45 ${
                ft8.expert_tuning
                  ? 'border-[#6bff00]/75 bg-[#0b2114]'
                  : 'border-[#00bcff]/35 bg-[#071320] hover:border-[#00bcff]'
              }`}
            >
              <div className="flex items-center gap-3 min-w-0">
                <span
                  className={`w-6 h-6 rounded border flex items-center justify-center shrink-0 ${
                    ft8.expert_tuning
                      ? 'border-[#6bff00] bg-[#6bff00]/20 text-[#6bff00]'
                      : 'border-[#5a7589] bg-[#040a11]'
                  }`}
                >
                  {ft8.expert_tuning && <Check className="w-4 h-4" />}
                </span>
                <div className="min-w-0">
                  <div className="orc-display text-xs sm:text-sm font-bold tracking-wider text-white">
                    EXPERT TUNING
                  </div>
                  <div className="text-xs text-[#8fa6b8]">
                    Allow typing a custom MHz dial or stepping 10 Hz–100 kHz from TAP TO TUNE on LIVE
                  </div>
                </div>
              </div>
              <span
                className={`text-xs font-bold orc-display tracking-wider shrink-0 ${
                  ft8.expert_tuning ? 'text-[#6bff00]' : 'text-[#7c96aa]'
                }`}
              >
                {ft8.expert_tuning ? 'ON' : 'OFF'}
              </span>
            </button>

            {/* 6 StandardFacts & Runtime Status Rows matching ft8_dashboard.cpp:1224-1258 */}
            <dl className="divide-y divide-[#00bcff]/15 text-xs sm:text-sm orc-tabular">
              <div className="py-2.5 flex flex-col sm:flex-row sm:items-center sm:justify-between gap-1">
                <dt className="orc-display text-xs tracking-wider text-[#8fa6b8]">SIGNAL</dt>
                <dd className="text-white">{facts.signal}</dd>
              </div>
              <div className="py-2.5 flex flex-col sm:flex-row sm:items-center sm:justify-between gap-1">
                <dt className="orc-display text-xs tracking-wider text-[#8fa6b8]">
                  ERROR CORRECTION
                </dt>
                <dd className="text-[#29c7ff]">{facts.code}</dd>
              </div>
              <div className="py-2.5 flex flex-col sm:flex-row sm:items-center sm:justify-between gap-1">
                <dt className="orc-display text-xs tracking-wider text-[#8fa6b8]">
                  DECODED MESSAGES
                </dt>
                <dd className="text-white">{facts.messages}</dd>
              </div>
              <div className="py-2.5 flex flex-col sm:flex-row sm:items-center sm:justify-between gap-1">
                <dt className="orc-display text-xs tracking-wider text-[#8fa6b8]">SNR</dt>
                <dd className={facts.snrTone === 'green' ? 'text-[#6bff00]' : 'text-[#ff9a2e]'}>
                  {facts.snr}
                </dd>
              </div>
              <div className="py-2.5 flex flex-col sm:flex-row sm:items-center sm:justify-between gap-1">
                <dt className="orc-display text-xs tracking-wider text-[#8fa6b8]">
                  DECODER BINDING
                </dt>
                <dd className={decoderTone(ft8.decoder_state)}>
                  {ft8.decoder_state === 'unbound'
                    ? 'UNBOUND (UI/MODEL SANDBOX ONLY)'
                    : ft8.decoder_state === 'no_memory'
                      ? 'NO MEMORY (ALLOCATION FAILED)'
                      : isPreview
                        ? 'PREVIEW SIMULATED BACKEND — FT8 / FT4 / JS8 NORMAL'
                        : 'FIRMWARE API NOT EXPOSED'}
                </dd>
              </div>
              <div className="py-2.5 flex flex-col sm:flex-row sm:items-center sm:justify-between gap-1">
                <dt className="orc-display text-xs tracking-wider text-[#8fa6b8]">
                  UTC SLOT CLOCK
                </dt>
                <dd>
                  <button
                    type="button"
                    onClick={() => setClockOpen(true)}
                    className={`underline-offset-4 hover:underline font-semibold ${chipToneClass(
                      clockChip.tone,
                    )}`}
                  >
                    {clockLongText(ft8.clock_sync_level, ft8.clock_sync_age_s)}
                  </button>
                </dd>
              </div>
            </dl>
          </section>

          {/* Clearly isolated Preview Simulation Controls (not part of Tab5 UI) */}
          {isPreview && (
            <section className="rounded-lg border border-[#ff9a2e]/40 bg-[#171108]/75 p-4 space-y-3">
              <div className="flex flex-wrap items-center justify-between gap-2">
                <div className="flex items-center gap-2">
                  <Sparkles className="w-4 h-4 text-[#ff9a2e]" />
                  <h3 className="orc-display text-xs sm:text-sm font-bold tracking-wider text-[#ff9a2e]">
                    PREVIEW SIMULATION CONTROLS (NOT PART OF TAB5 UI)
                  </h3>
                </div>
                <span className="text-[11px] text-[#d4b087]">
                  For testing authentic Tab5 FT8 states in this preview
                </span>
              </div>

              <div className="flex flex-wrap items-center gap-2">
                <button
                  type="button"
                  onClick={() => void onPreviewFt8Action('trigger_slot')}
                  className="min-h-[38px] px-3.5 rounded border border-[#6bff00]/55 bg-[#0c2415] text-xs font-semibold text-[#6bff00] hover:bg-[#13351f]"
                >
                  Trigger Simulated Slot Decode
                </button>
                <button
                  type="button"
                  onClick={() => void onPreviewFt8Action('toggle_station_location')}
                  className="min-h-[38px] px-3.5 inline-flex items-center gap-1.5 rounded border border-[#00bcff]/45 bg-[#0a1826] text-xs font-semibold text-white hover:border-[#00bcff]"
                >
                  <MapPin className="w-3.5 h-3.5 text-[#29c7ff]" />
                  Receiver Location: {ft8.station_known ? `${ft8.station_grid} (Set)` : 'Unknown'}
                </button>
              </div>

              <div className="flex flex-wrap items-center gap-2 text-xs">
                <span className="text-[#d4b087]">Simulate Decoder Overlay on LIVE:</span>
                {(
                  [
                    { id: 'normal', label: 'Normal (Listening)' },
                    { id: 'no_memory', label: 'Not Enough Memory' },
                    { id: 'unbound', label: 'Decoder Not Bound' },
                  ] as const
                ).map((item) => {
                  const active =
                    (item.id === 'normal' &&
                      ft8.decoder_state !== 'no_memory' &&
                      ft8.decoder_state !== 'unbound') ||
                    ft8.decoder_state === item.id;
                  return (
                    <button
                      key={item.id}
                      type="button"
                      onClick={() =>
                        void onPreviewFt8Action('set_decoder_sim_state', item.id)
                      }
                      className={`min-h-[34px] px-3 rounded border text-xs font-semibold ${
                        active
                          ? 'border-[#ff9a2e] bg-[#2a1c0a] text-[#ff9a2e]'
                          : 'border-[#ff9a2e]/25 bg-[#120d07] text-[#c2ab90] hover:text-white'
                      }`}
                    >
                      {item.label}
                    </button>
                  );
                })}
              </div>
            </section>
          )}
        </div>
      )}

      {/* Mobile Fixed 6-Tab Bottom Bar matching FM dashboard mobile pattern */}
      <nav
        aria-label="FT8 dashboard screens mobile"
        className="sm:hidden fixed bottom-0 left-0 right-0 z-30 bg-[#050d17]/95 backdrop-blur border-t border-[#00bcff]/25 grid grid-cols-6"
      >
        {FT8_TABS.map((item) => {
          const Icon = item.icon;
          const active = tab === item.id;
          return (
            <button
              key={item.id}
              type="button"
              onClick={() => setTab(item.id)}
              className={`min-h-[56px] flex flex-col items-center justify-center gap-0.5 text-[10px] font-semibold orc-display tracking-wide ${
                active ? 'text-[#6bff00] bg-[#0b2114]/60' : 'text-[#8fa6b8]'
              }`}
            >
              <Icon className="w-4 h-4" />
              <span>{item.label}</span>
            </button>
          );
        })}
      </nav>

      {/* ================================================================= */}
      {/* ALL 6 REAL FT8 OVERLAYS / POPUPS                                  */}
      {/* ================================================================= */}
      {infoOpen && (
        <Ft8InfoModal tab={tab} mode={ft8.mode} onClose={() => setInfoOpen(false)} />
      )}

      {modeOpen && (
        <Ft8ModeQuickModal
          mode={ft8.mode}
          capabilities={ft8.decoder_capabilities}
          isPreview={isPreview}
          onSelectMode={(m) => void handleSelectMode(m)}
          onClose={() => setModeOpen(false)}
        />
      )}

      {gainOpen && (
        <Ft8GainModal
          ft8={ft8}
          isPreview={isPreview}
          onGainAuto={() => void onPreviewFt8Action('gain_auto')}
          onGainManual={(tenthDb) =>
            void onPreviewFt8Action('gain_manual', tenthDb)
          }
          onToggleRtlAgc={(enabled) =>
            void onPreviewFt8Action('rtl_agc', enabled)
          }
          onClose={() => setGainOpen(false)}
        />
      )}

      {tuneOpen && (
        <Ft8ExpertTuneModal
          dialHz={ft8.dial_hz}
          dialCustom={ft8.dial_custom}
          onTuneDial={(hz) => void handleTuneDial(hz)}
          onTuneAuto={() => void handleTuneAuto()}
          onClose={() => setTuneOpen(false)}
        />
      )}

      {selectedStation && (
        <Ft8StationModal
          station={selectedStation}
          isPreview={isPreview}
          onClose={() => setStationCall(null)}
        />
      )}

      {clockOpen && (
        <Ft8ClockModal
          utcMs={nowMs}
          clockValid={ft8.clock_valid}
          level={ft8.clock_sync_level}
          ageSeconds={ft8.clock_sync_age_s}
          isPreview={isPreview}
          onSyncNow={() => void onPreviewFt8Action('sync_clock')}
          onSetClockSim={(state) =>
            void onPreviewFt8Action('set_clock_sim', state)
          }
          onOpenSettings={() => onNavigate('settings')}
          onClose={() => setClockOpen(false)}
        />
      )}
    </div>
  );
};
