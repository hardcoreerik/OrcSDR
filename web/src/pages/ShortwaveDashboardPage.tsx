import React, { useEffect, useMemo, useState } from 'react';
import {
  Radio,
  Clock,
  Radar,
  Bookmark,
  BookOpen,
  SlidersHorizontal,
  Star,
  Pencil,
  Trash2,
  Download,
  ChevronLeft,
  ChevronRight,
  ZoomIn,
  ZoomOut,
  X,
  AlertTriangle,
  ShieldAlert,
  Sparkles,
  Volume2,
  AudioWaveform,
  Plus,
  Minus,
} from 'lucide-react';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';
import {
  ShortwaveDirectTuneModal,
  SW_HW_SAFE_MAX_HZ,
  SW_MIN_HZ,
  SW_MAX_HZ,
  formatShortwaveFreqMhz,
} from '../components/shortwave/ShortwaveDirectTuneModal';
import {
  ShortwaveTextEditorModal,
  type ShortwaveEditorKind,
} from '../components/shortwave/ShortwaveTextEditorModal';
import type { ShortwaveCommandPayload } from '../services/api';
import type {
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  PreviewState,
  ShortwaveStationCard,
} from '../types/orcsdr';

// Exact pagination constant from apps/orcsdr-tab5/ui/shortwave_dashboard.cpp:32
const SW_LIST_PAGE_SIZE = 7;

type ShortwaveTab = 'live' | 'on_air' | 'hunt' | 'memory' | 'logbook';

const SW_TABS: Array<{ id: ShortwaveTab; label: string; icon: React.ComponentType<{ className?: string }> }> = [
  { id: 'live', label: 'LIVE', icon: Radio },
  { id: 'on_air', label: 'ON AIR', icon: Clock },
  { id: 'hunt', label: 'HUNT', icon: Radar },
  { id: 'memory', label: 'MEMORY', icon: Bookmark },
  { id: 'logbook', label: 'LOGBOOK', icon: BookOpen },
];

// Exact 4 built-in stations from apps/orcsdr-tab5/ui/shortwave_model.cpp:28-41 (used as hardware fallback)
const FALLBACK_BUILTIN_STATIONS: ShortwaveStationCard[] = [
  {
    station: 'WWV',
    program: 'US standard time and frequency',
    callsign: 'WWV',
    country: 'United States',
    language: 'English',
    transmitter: 'Fort Collins, Colorado',
    target: 'Worldwide',
    source: 'OrcSDR built-in',
    frequency_hz: 5_000_000,
    tolerance_hz: 2_500,
    start_utc_minute: 0,
    end_utc_minute: 1440,
    days_mask: 0x7f,
    power_w: 10_000,
  },
  {
    station: 'CHU',
    program: 'Canada time signal',
    callsign: 'CHU',
    country: 'Canada',
    language: 'English/French',
    transmitter: 'Ottawa, Ontario',
    target: 'Worldwide',
    source: 'OrcSDR built-in',
    frequency_hz: 7_850_000,
    tolerance_hz: 2_500,
    start_utc_minute: 0,
    end_utc_minute: 1440,
    days_mask: 0x7f,
    power_w: 3_000,
  },
  {
    station: 'WWV',
    program: 'US standard time and frequency',
    callsign: 'WWV',
    country: 'United States',
    language: 'English',
    transmitter: 'Fort Collins, Colorado',
    target: 'Worldwide',
    source: 'OrcSDR built-in',
    frequency_hz: 10_000_000,
    tolerance_hz: 2_500,
    start_utc_minute: 0,
    end_utc_minute: 1440,
    days_mask: 0x7f,
    power_w: 10_000,
  },
  {
    station: 'WWV',
    program: 'US standard time and frequency',
    callsign: 'WWV',
    country: 'United States',
    language: 'English',
    transmitter: 'Fort Collins, Colorado',
    target: 'Worldwide',
    source: 'OrcSDR built-in',
    frequency_hz: 15_000_000,
    tolerance_hz: 2_500,
    start_utc_minute: 0,
    end_utc_minute: 1440,
    days_mask: 0x7f,
    power_w: 10_000,
  },
];

// Mirrors shortwave_model.cpp:schedule_matches()
function scheduleMatches(
  card: ShortwaveStationCard,
  freqHz: number,
  utcMinute: number,
  utcWeekday: number,
): boolean {
  if (Math.abs(card.frequency_hz - freqHz) > (card.tolerance_hz || 2_500)) {
    return false;
  }
  const dayBit = 1 << ((utcWeekday % 7 + 7) % 7);
  if ((card.days_mask & dayBit) === 0) return false;
  if (card.start_utc_minute <= card.end_utc_minute) {
    return utcMinute >= card.start_utc_minute && utcMinute < card.end_utc_minute;
  }
  return utcMinute >= card.start_utc_minute || utcMinute < card.end_utc_minute;
}

function formatShortMhz(hz: number): string {
  return (hz / 1_000_000).toFixed(3);
}

function formatUtcMinute(min: number): string {
  const safe = ((min % 1440) + 1440) % 1440;
  const h = Math.floor(safe / 60);
  const m = safe % 60;
  return `${String(h).padStart(2, '0')}:${String(m).padStart(2, '0')} UTC`;
}

function formatUtcTimestamp(epochSec: number): string {
  if (!epochSec) return 'UTC not recorded';
  const d = new Date(epochSec * 1000);
  const pad = (n: number) => String(n).padStart(2, '0');
  return `${d.getUTCFullYear()}-${pad(d.getUTCMonth() + 1)}-${pad(d.getUTCDate())} ${pad(
    d.getUTCHours(),
  )}:${pad(d.getUTCMinutes())}Z`;
}

function routeDisplayName(route: string): string {
  switch (route) {
    case 'hf_upconverter':
      return 'HF UPCONVERTER';
    case 'direct_q':
      return 'DIRECT Q SAMPLING';
    case 'tuner':
      return 'NORMAL TUNER';
    default:
      return 'ROUTE UNKNOWN';
  }
}

interface ShortwaveDashboardPageProps {
  status: FirmwareStatus | null;
  preview: PreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.MutableRefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewShortwaveAction: (action: string, payload?: ShortwaveCommandPayload) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

export const ShortwaveDashboardPage: React.FC<ShortwaveDashboardPageProps> = ({
  status,
  preview,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onPreviewShortwaveAction,
}) => {
  const [activeTab, setActiveTab] = useState<ShortwaveTab>('live');
  const [tunerDrawerOpen, setTunerDrawerOpen] = useState(false);
  const [keypadOpen, setKeypadOpen] = useState(false);
  const [hwNotice, setHwNotice] = useState<string | null>(null);
  const [exportNotice, setExportNotice] = useState<string | null>(null);

  // Pagination & 2-tap delete confirmation state (matching shortwave_dashboard_state.hpp)
  const [memoryPage, setMemoryPage] = useState(0);
  const [logPage, setLogPage] = useState(0);
  const [confirmDeleteMemIdx, setConfirmDeleteMemIdx] = useState<number | null>(null);
  const [confirmDeleteLogIdx, setConfirmDeleteLogIdx] = useState<number | null>(null);
  const [showAllHuntCandidates, setShowAllHuntCandidates] = useState(false);

  // 2-step editor modal state (MEMORY LABEL/NOTES & ANTENNA USED/RECEPTION NOTES)
  const [editorState, setEditorState] = useState<{
    open: boolean;
    kind: ShortwaveEditorKind;
    editIndex: number | null;
    subtitle: string;
    initialPrimary: string;
    initialNotes: string;
  }>({
    open: false,
    kind: 'memory_save',
    editIndex: null,
    subtitle: '',
    initialPrimary: '',
    initialNotes: '',
  });

  const isSim = connectionMode === 'simulated' && Boolean(preview?.shortwave);
  const isHardware = connectionMode === 'hardware';
  const sw = isSim ? preview!.shortwave : null;

  const currentHz = sw?.frequency_hz ?? status?.frequency_hz ?? 7_100_000;
  const stepHz = sw?.step_hz ?? status?.step_hz ?? 1_000;
  const spanHz = sw?.span_hz ?? status?.span_hz ?? 480_000;
  const filterBwHz = sw?.filter_bandwidth_hz ?? status?.filter_bandwidth_hz ?? 6_000;
  const signalDbfs = status?.signal_dbfs ?? -68.0;
  const receiving = status?.receiving ?? true;

  const effectiveMode: 'AM' | 'USB' | 'LSB' =
    sw?.mode ??
    (status?.mode === 'USB' || status?.mode === 'LSB' || status?.mode === 'AM'
      ? status.mode
      : 'AM');
  const isSsb = effectiveMode === 'USB' || effectiveMode === 'LSB';
  const modeAuto = sw?.mode_auto ?? true;
  const clarifierHz = sw?.clarifier_hz ?? 0;

  // Auto-cancel active hunt when leaving HUNT tab (shortwave_dashboard_state.hpp:23)
  const handleSwitchTab = (nextTab: ShortwaveTab) => {
    if (activeTab === 'hunt' && nextTab !== 'hunt' && sw?.hunt_active && isSim) {
      void onPreviewShortwaveAction('hunt_cancel');
    }
    setConfirmDeleteMemIdx(null);
    setConfirmDeleteLogIdx(null);
    setActiveTab(nextTab);
  };

  // Keep page indices in bounds when memories/logs shrink
  const memories = sw?.memories ?? [];
  const logs = sw?.logs ?? [];
  const memoryPageCount = Math.max(1, Math.ceil(memories.length / SW_LIST_PAGE_SIZE));
  const logPageCount = Math.max(1, Math.ceil(logs.length / SW_LIST_PAGE_SIZE));

  useEffect(() => {
    if (memoryPage >= memoryPageCount) {
      setMemoryPage(Math.max(0, memoryPageCount - 1));
    }
  }, [memoryPage, memoryPageCount]);

  useEffect(() => {
    if (logPage >= logPageCount) {
      setLogPage(Math.max(0, logPageCount - 1));
    }
  }, [logPage, logPageCount]);

  // Mode-safe Shortwave tuning handler:
  // - Simulated preview: routes to /api/preview/shortwave (0.024 - 30.000 MHz).
  // - Real hardware: dispatches verified POST /api/action tune=<hz> ONLY for 24,000 <= hz <= 23,999,999 Hz
  //   so Tab5 home_tune_to() (main.cpp:3269) never evicts RtlBand::shortwave into RtlBand::browse.
  const handleTuneHz = (targetHz: number, jumpToLive = false) => {
    const clamped = Math.max(SW_MIN_HZ, Math.min(SW_MAX_HZ, Math.round(targetHz)));
    if (isSim) {
      setHwNotice(null);
      void onPreviewShortwaveAction('tune_hz', { value: clamped });
      if (jumpToLive) handleSwitchTab('live');
      return;
    }
    if (isHardware) {
      if (clamped > SW_HW_SAFE_MAX_HZ) {
        setHwNotice(
          `Blocked ${formatShortMhz(clamped)} MHz on live hardware: POST /api/action tune>=24.000 MHz evicts RtlBand::shortwave into Browse (main.cpp:3269).`,
        );
        return;
      }
      setHwNotice(
        'Tuned via verified POST /api/action tune=<hz>. Note: firmware home_tune_to() resets demod selection to AUTO.',
      );
      void onFirmwareAction(`tune=${clamped}`);
      if (jumpToLive) handleSwitchTab('live');
    }
  };

  const handleStep = (direction: -1 | 1) => {
    if (isSim) {
      setHwNotice(null);
      void onPreviewShortwaveAction(direction < 0 ? 'step_down' : 'step_up');
      return;
    }
    if (isHardware) {
      const nextHz = currentHz + direction * stepHz;
      handleTuneHz(nextHz, false);
    }
  };

  const handleSpectrumTap = (hz: number) => {
    const snapped = Math.round(hz / stepHz) * stepHz;
    handleTuneHz(snapped, false);
  };

  // UTC clock & ON AIR matching
  const nowUtc = new Date();
  const utcMinute = sw?.utc_minute ?? nowUtc.getUTCHours() * 60 + nowUtc.getUTCMinutes();
  const utcWeekday = sw?.utc_weekday ?? nowUtc.getUTCDay();
  const utcValid = sw?.utc_valid ?? true;
  const builtinStations = sw?.builtin_stations ?? FALLBACK_BUILTIN_STATIONS;

  const onAirMatches = useMemo(() => {
    if (!utcValid) return [];
    return builtinStations.filter((card) =>
      scheduleMatches(card, currentHz, utcMinute, utcWeekday),
    );
  }, [builtinStations, currentHz, utcMinute, utcWeekday, utcValid]);

  // Storage status label matching shortwave_dashboard.cpp
  const storageReady = (sw?.storage_status ?? 'unavailable') === 'ready';
  const storageLabel = !isSim
    ? 'SD LIBRARY API NOT EXPOSED'
    : storageReady
      ? 'SD LIBRARY READY'
      : 'SD LIBRARY UNAVAILABLE';

  const openMemorySaveModal = () => {
    setEditorState({
      open: true,
      kind: 'memory_save',
      editIndex: null,
      subtitle: `${formatShortwaveFreqMhz(currentHz)} MHz · ${effectiveMode} · ${(filterBwHz / 1000).toFixed(1)} kHz`,
      initialPrimary: sw?.matched_signal?.label.replace(/\s*\(Sim.*?\)\s*$/i, '') ?? '',
      initialNotes: '',
    });
  };

  const openMemoryEditModal = (idx: number) => {
    const rec = memories[idx];
    if (!rec) return;
    setEditorState({
      open: true,
      kind: 'memory_edit',
      editIndex: idx,
      subtitle: `${formatShortwaveFreqMhz(rec.frequency_hz)} MHz · ${rec.mode}`,
      initialPrimary: rec.station,
      initialNotes: rec.notes,
    });
  };

  const openLogSaveModal = () => {
    setEditorState({
      open: true,
      kind: 'log_save',
      editIndex: null,
      subtitle: `${formatShortwaveFreqMhz(currentHz)} MHz · ${effectiveMode} · ${signalDbfs.toFixed(1)} dBFS`,
      initialPrimary: 'MLA-30+ Active Loop',
      initialNotes: '',
    });
  };

  const openLogEditModal = (idx: number) => {
    const rec = logs[idx];
    if (!rec) return;
    setEditorState({
      open: true,
      kind: 'log_edit',
      editIndex: idx,
      subtitle: `${formatShortwaveFreqMhz(rec.frequency_hz)} MHz · ${rec.mode} · ${rec.signal_dbfs.toFixed(1)} dBFS`,
      initialPrimary: rec.antenna,
      initialNotes: rec.notes,
    });
  };

  const handleEditorConfirm = (primary: string, notes: string) => {
    if (!isSim) return;
    if (editorState.kind === 'memory_save') {
      void onPreviewShortwaveAction('save_memory', { label: primary, notes });
    } else if (editorState.kind === 'memory_edit' && editorState.editIndex !== null) {
      void onPreviewShortwaveAction('update_memory', {
        value: editorState.editIndex,
        label: primary,
        notes,
      });
    } else if (editorState.kind === 'log_save') {
      void onPreviewShortwaveAction('save_log', { antenna: primary, notes });
    } else if (editorState.kind === 'log_edit' && editorState.editIndex !== null) {
      void onPreviewShortwaveAction('update_log', {
        value: editorState.editIndex,
        antenna: primary,
        notes,
      });
    }
  };

  const triggerDownload = (url: string, filename: string) => {
    const a = document.createElement('a');
    a.href = url;
    a.download = filename;
    document.body.appendChild(a);
    a.click();
    document.body.removeChild(a);
  };

  const handleExportBoth = () => {
    if (!isSim) return;
    triggerDownload('/api/preview/shortwave/export.csv', 'orcsdr_shortwave_logbook.csv');
    window.setTimeout(() => {
      triggerDownload('/api/preview/shortwave/export.adif', 'orcsdr_shortwave_logbook.adi');
    }, 250);
    setExportNotice(
      'Downloaded simulated firmware-format CSV (15 columns) + ADIF (<SWL:1>Y) exports.',
    );
    window.setTimeout(() => setExportNotice(null), 5000);
  };

  // Gain slider index helper for Tuner Drawer
  const gainSteps = sw?.controls.gain_steps_tenth_db ?? [0, 9, 14, 27, 37, 77, 125, 197, 254, 328, 402, 496];
  const currentGainIdx = useMemo(() => {
    const cur = sw?.controls.gain_tenth_db ?? 254;
    let bestIdx = 0;
    let bestDiff = Infinity;
    gainSteps.forEach((v, idx) => {
      const d = Math.abs(v - cur);
      if (d < bestDiff) {
        bestDiff = d;
        bestIdx = idx;
      }
    });
    return bestIdx;
  }, [gainSteps, sw?.controls.gain_tenth_db]);

  // Reusable Tuner Drawer Body (used both as side-by-side xl panel and slide-over mobile/tablet drawer)
  const renderTunerDrawerContent = () => {
    const ctrl = sw?.controls;
    const route = ctrl?.route ?? 'unknown';
    const rfGainAvail = ctrl?.rf_gain_available ?? false;
    const tunerAgcAvail = ctrl?.tuner_agc_available ?? false;
    const rtlAgcAvail = ctrl?.rtl_agc_available ?? false;
    const deviceStr = ctrl?.device ?? (status?.rtl_ready ? 'RTL-SDR Attached (Hardware)' : 'NO RTL-SDR');

    return (
      <div className="flex flex-col h-full bg-[#070c12] border border-[#29cfff]/60 rounded-lg p-4 shadow-2xl">
        <div className="flex items-start justify-between gap-2 pb-3 border-b border-[#292829]">
          <div>
            <div className="text-[11px] font-bold tracking-widest text-[#29cfff] uppercase">
              TUNER CONTROLS
            </div>
            <div className="mt-0.5 text-sm font-bold tracking-wide text-[#6bff42]">
              {isSim ? routeDisplayName(route) : 'HARDWARE ROUTE (UNEXPOSED)'}
            </div>
            <div
              className={`mt-0.5 text-xs orc-tabular ${
                route === 'unknown' && isSim ? 'text-[#ff9a2e]' : 'text-[#8c8e8c]'
              }`}
            >
              {deviceStr}
            </div>
          </div>
          <button
            type="button"
            onClick={() => setTunerDrawerOpen(false)}
            className="min-h-[36px] px-2.5 rounded border border-[#29cfff]/40 text-xs font-bold text-[#cde7f5] hover:border-[#29cfff] hover:text-white inline-flex items-center gap-1"
            aria-label="Close tuner drawer"
          >
            <X className="w-3.5 h-3.5" />
            <span>CLOSE</span>
          </button>
        </div>

        {!isSim && (
          <div className="mt-3 rounded border border-[#ff9a2e]/40 bg-[#ff9a2e]/10 p-2.5 text-xs text-[#ffd09b]">
            Tuner AGC, RTL AGC, and RF gain controls are not yet exposed over HTTP in Tab5
            <code className="mx-1 text-white">web_console.cpp</code>. Controls below are disabled
            on real hardware.
          </div>
        )}

        {/* TUNER AGC & RTL AGC buttons matching shortwave_dashboard.cpp:645-665 */}
        <div className="mt-4 grid grid-cols-2 gap-2.5">
          <button
            type="button"
            disabled={!isSim || !tunerAgcAvail}
            onClick={() => void onPreviewShortwaveAction('gain_auto')}
            className={`min-h-[46px] rounded border text-xs font-bold tracking-wide transition ${
              !isSim || !tunerAgcAvail
                ? 'border-[#292829] bg-[#0a0f15] text-[#555c63] cursor-not-allowed'
                : ctrl?.tuner_agc
                  ? 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                  : 'border-[#29cfff]/45 bg-[#0c1622] text-[#cde7f5] hover:border-[#29cfff]'
            }`}
          >
            TUNER AGC
            <span className="block text-[10px] font-normal opacity-80">
              {!tunerAgcAvail ? 'N/A' : ctrl?.tuner_agc ? 'AUTO ON' : 'MANUAL'}
            </span>
          </button>

          <button
            type="button"
            disabled={!isSim || !rtlAgcAvail}
            onClick={() => void onPreviewShortwaveAction('rtl_agc')}
            className={`min-h-[46px] rounded border text-xs font-bold tracking-wide transition ${
              !isSim || !rtlAgcAvail
                ? 'border-[#292829] bg-[#0a0f15] text-[#555c63] cursor-not-allowed'
                : ctrl?.rtl_agc
                  ? 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                  : 'border-[#29cfff]/45 bg-[#0c1622] text-[#cde7f5] hover:border-[#29cfff]'
            }`}
          >
            RTL AGC
            <span className="block text-[10px] font-normal opacity-80">
              {!rtlAgcAvail ? 'N/A' : ctrl?.rtl_agc ? 'ENABLED' : 'OFF'}
            </span>
          </button>
        </div>

        {/* RF GAIN slider / Direct-Q explanation matching shortwave_dashboard.cpp:667-690 */}
        <div className="mt-4 rounded border border-[#292829] bg-[#04080d] p-3">
          <div className="flex items-center justify-between text-xs font-bold tracking-wide">
            <span className="text-[#29cfff]">RF GAIN</span>
            {isSim && rfGainAvail && ctrl ? (
              <span
                className={`orc-tabular ${
                  ctrl.tuner_agc ? 'text-[#6bff42]' : 'text-[#ffe421]'
                }`}
              >
                {ctrl.tuner_agc ? 'AUTO' : 'MANUAL'} {(ctrl.gain_tenth_db / 10).toFixed(1)} dB
              </span>
            ) : (
              <span className="text-[#8c8e8c]">UNAVAILABLE</span>
            )}
          </div>

          {isSim && rfGainAvail && ctrl ? (
            <div className="mt-3">
              <input
                type="range"
                min={0}
                max={gainSteps.length - 1}
                step={1}
                value={currentGainIdx}
                aria-label="Shortwave RF Gain"
                onChange={(e) => {
                  const idx = Number(e.target.value);
                  const tenthDb = gainSteps[idx] ?? 254;
                  void onPreviewShortwaveAction('gain_tenth_db', { value: tenthDb });
                }}
                className="w-full accent-[#29cfff] cursor-pointer"
              />
              <div className="mt-1 flex justify-between text-[10px] text-[#8c8e8c] orc-tabular">
                <span>0.0 dB</span>
                <span>25.4 dB</span>
                <span>49.6 dB</span>
              </div>
              <p className="mt-2 text-[11px] text-[#8c8e8c]">
                Tap TUNER AGC for auto; drag for manual
              </p>
              {ctrl.clipping_percent > 0.1 && (
                <div className="mt-2 rounded border border-[#ff3b3b]/60 bg-[#ff3b3b]/15 px-2.5 py-1.5 text-[11px] font-bold text-[#ff7373] orc-tabular">
                  ADC CLIPPING {ctrl.clipping_percent.toFixed(1)}% — lower manual gain or enable
                  TUNER AGC
                </div>
              )}
            </div>
          ) : (
            <div className="mt-2 space-y-1 text-xs">
              <p className="text-[#ffe421] font-medium">
                This receiver route has no tuner gain stage
              </p>
              <p className="text-[#8c8e8c]">RTL AGC remains available when supported</p>
              {sw?.spectrum_inverted && (
                <p className="mt-1.5 text-[11px] text-[#ff9a2e]">
                  Direct-Q Nyquist fold active (14.4 – 24.0 MHz): sidebands are inverted in HF
                  direct sampling.
                </p>
              )}
            </div>
          )}
        </div>

        {/* Preview-only Receiver Route Selector */}
        {isSim && (
          <div className="mt-4 rounded border border-[#292829] bg-[#0a111a] p-3">
            <div className="flex items-center justify-between">
              <span className="text-[11px] font-bold tracking-wider text-[#ffe421] uppercase">
                SIMULATED RECEIVER ROUTE
              </span>
              <span className="text-[10px] text-[#8c8e8c]">Preview Sim Only</span>
            </div>
            <div className="mt-2 grid grid-cols-2 gap-1.5">
              {(
                [
                  { id: 'hf_upconverter', label: 'HF Upconverter' },
                  { id: 'direct_q', label: 'Direct Q (V3)' },
                  { id: 'tuner', label: 'Normal Tuner' },
                  { id: 'unknown', label: 'No RTL-SDR' },
                ] as const
              ).map((opt) => (
                <button
                  key={opt.id}
                  type="button"
                  onClick={() =>
                    void onPreviewShortwaveAction('route_profile', { value: opt.id })
                  }
                  className={`min-h-[34px] px-2 rounded border text-[11px] font-semibold transition ${
                    sw?.controls.route === opt.id
                      ? 'border-[#29cfff] bg-[#0e2436] text-[#29cfff]'
                      : 'border-[#292829] bg-[#060b11] text-[#8c8e8c] hover:text-white'
                  }`}
                >
                  {opt.label}
                </button>
              ))}
            </div>
          </div>
        )}
      </div>
    );
  };

  // Current band for HUNT tab
  const bands = sw?.bands ?? [];
  const activeHuntBand = bands[sw?.hunt_band_index ?? 0];
  const huntCandidates = sw?.hunt_candidates ?? [];
  const visibleHuntCandidates = showAllHuntCandidates
    ? huntCandidates
    : huntCandidates.slice(0, 6);

  // Paginated slices for MEMORY and LOGBOOK
  const memoryStart = memoryPage * SW_LIST_PAGE_SIZE;
  const pageMemories = memories.slice(memoryStart, memoryStart + SW_LIST_PAGE_SIZE);
  const logStart = logPage * SW_LIST_PAGE_SIZE;
  const pageLogs = logs.slice(logStart, logStart + SW_LIST_PAGE_SIZE);

  return (
    <div className="pb-20 md:pb-6 space-y-4">
      {/* Header matching shortwave_dashboard.cpp:178-200 */}
      <div className="rounded-lg border border-[#292829] bg-[#070c12] px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div>
            <div className="text-[11px] font-bold tracking-[0.18em] text-[#29cfff] uppercase">
              SHORTWAVE EXPLORER
            </div>
            <div className="flex items-center gap-3">
              <h1 className="orc-display text-xl sm:text-2xl font-bold tracking-wider text-white">
                SHORTWAVE
              </h1>
              <span
                className={`px-2 py-0.5 rounded border text-[11px] font-bold tracking-wide ${
                  isSim
                    ? 'border-[#ffe421]/60 bg-[#ffe421]/10 text-[#ffe421]'
                    : isHardware
                      ? 'border-[#6bff42]/60 bg-[#6bff42]/10 text-[#6bff42]'
                      : 'border-[#ff9a2e]/60 bg-[#ff9a2e]/10 text-[#ff9a2e]'
                }`}
              >
                {isSim
                  ? 'SIMULATED PREVIEW'
                  : isHardware
                    ? 'LIVE HARDWARE (TAB5/P4)'
                    : 'DISCONNECTED'}
              </span>
            </div>
          </div>

          {/* Desktop / Tablet 5-Tab Bar */}
          <nav
            aria-label="Shortwave sections"
            className="hidden md:flex items-center gap-1.5"
          >
            {SW_TABS.map((tab) => {
              const Icon = tab.icon;
              const active = activeTab === tab.id;
              return (
                <button
                  key={tab.id}
                  type="button"
                  onClick={() => handleSwitchTab(tab.id)}
                  className={`min-h-[40px] px-3.5 rounded border text-xs font-bold tracking-wider inline-flex items-center gap-1.5 transition ${
                    active
                      ? 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                      : 'border-[#292829] bg-[#0c131d] text-[#a2b6c7] hover:border-[#29cfff]/60 hover:text-white'
                  }`}
                >
                  <Icon className="w-3.5 h-3.5" />
                  <span>{tab.label}</span>
                  {tab.id === 'hunt' && sw?.hunt_active && (
                    <span className="w-2 h-2 rounded-full bg-[#ffe421] animate-pulse" />
                  )}
                </button>
              );
            })}
          </nav>
        </div>
        {/* Signature green rule from shortwave_dashboard.cpp:192 */}
        <div className="mt-2.5 h-[2px] w-full bg-gradient-to-r from-[#6bff42] via-[#29cfff]/70 to-transparent" />
      </div>

      {/* Hardware notice banner (e.g. >= 24 MHz mode-safe block or AUTO reset note) */}
      {hwNotice && (
        <div
          role="status"
          className="flex items-start justify-between gap-3 rounded-lg border border-[#ff9a2e]/60 bg-[#ff9a2e]/10 px-4 py-2.5 text-xs text-[#ffd09b]"
        >
          <div className="flex items-start gap-2">
            <ShieldAlert className="w-4 h-4 shrink-0 text-[#ff9a2e] mt-0.5" />
            <span>{hwNotice}</span>
          </div>
          <button
            type="button"
            onClick={() => setHwNotice(null)}
            className="text-[#ffd09b] hover:text-white font-bold"
            aria-label="Dismiss hardware notice"
          >
            <X className="w-4 h-4" />
          </button>
        </div>
      )}

      {/* ==================== TAB 1: LIVE ==================== */}
      {activeTab === 'live' && (
        <div
          className={`grid gap-4 ${
            tunerDrawerOpen ? 'xl:grid-cols-[minmax(0,1fr)_320px]' : 'grid-cols-1'
          }`}
        >
          <div className="space-y-4 min-w-0">
            {/* Frequency Card matching shortwave_dashboard.cpp:258-315 */}
            <div className="rounded-lg border border-[#292829] bg-[#070c12] p-4">
              <div className="grid grid-cols-[52px_minmax(0,1fr)_52px] sm:grid-cols-[68px_minmax(0,1fr)_68px] items-center gap-3">
                <button
                  type="button"
                  onClick={() => handleStep(-1)}
                  disabled={connectionMode === 'disconnected'}
                  aria-label="Step frequency down"
                  className="min-h-[56px] sm:min-h-[64px] rounded border border-[#29cfff]/50 bg-[#0b1522] text-[#29cfff] hover:border-[#29cfff] hover:bg-[#12243a] active:scale-[0.98] disabled:opacity-40 inline-flex items-center justify-center transition"
                >
                  <Minus className="w-6 h-6" />
                </button>

                <button
                  type="button"
                  onClick={() => setKeypadOpen(true)}
                  disabled={connectionMode === 'disconnected'}
                  className="min-h-[56px] sm:min-h-[64px] rounded border border-[#292829] bg-[#03070c] hover:border-[#29cfff]/70 px-3 py-2 text-center transition group"
                >
                  <div className="text-2xl sm:text-4xl lg:text-5xl font-bold tracking-tight text-white orc-tabular group-hover:text-[#29cfff] transition">
                    {formatShortwaveFreqMhz(currentHz)}{' '}
                    <span className="text-base sm:text-xl text-[#29cfff] font-semibold">MHz</span>
                  </div>
                  <div className="mt-1 flex flex-wrap items-center justify-center gap-x-2 gap-y-0.5 text-xs orc-tabular">
                    <span className="text-[#cde7f5] font-medium">
                      {sw?.band_label
                        ? `${sw.band_label} broadcast`
                        : sw?.region_label ?? 'Shortwave HF'}
                    </span>
                    <span className="text-[#8c8e8c]">|</span>
                    <span
                      className={
                        sw?.mode_guide.supported_now !== false
                          ? 'text-[#6bff42] font-semibold'
                          : 'text-[#ffe421] font-semibold'
                      }
                    >
                      {sw
                        ? `${sw.mode_guide.likely_mode} ${
                            sw.mode_guide.supported_now ? 'READY' : 'GUIDE'
                          }`
                        : `${effectiveMode} LIVE`}
                    </span>
                    {isSim && sw?.matched_signal && (
                      <>
                        <span className="text-[#8c8e8c]">·</span>
                        <span className="text-[#ffe421]">{sw.matched_signal.label}</span>
                      </>
                    )}
                  </div>
                </button>

                <button
                  type="button"
                  onClick={() => handleStep(1)}
                  disabled={connectionMode === 'disconnected'}
                  aria-label="Step frequency up"
                  className="min-h-[56px] sm:min-h-[64px] rounded border border-[#29cfff]/50 bg-[#0b1522] text-[#29cfff] hover:border-[#29cfff] hover:bg-[#12243a] active:scale-[0.98] disabled:opacity-40 inline-flex items-center justify-center transition"
                >
                  <Plus className="w-6 h-6" />
                </button>
              </div>

              {/* SSB Clarifier Row (shown in USB/LSB, matching shortwave_dashboard.cpp:318-335) */}
              {isSsb && (
                <div className="mt-3 flex flex-wrap items-center justify-between gap-2 rounded border border-[#6bff42]/35 bg-[#0a1b10] px-3 py-2">
                  <div className="flex items-center gap-2 text-xs">
                    <span className="font-bold tracking-wider text-[#6bff42]">
                      {effectiveMode} FINE CLARIFIER
                    </span>
                    <span className="text-[#8c8e8c]">
                      Fixed 2.7 kHz passband · ±1500 Hz in 50 Hz steps
                    </span>
                  </div>
                  <div className="flex items-center gap-2">
                    <button
                      type="button"
                      disabled={!isSim}
                      onClick={() => void onPreviewShortwaveAction('clarifier_down')}
                      className="min-h-[34px] min-w-[38px] rounded border border-[#6bff42]/50 bg-[#061209] text-sm font-bold text-[#6bff42] hover:border-[#6bff42] disabled:opacity-40"
                      aria-label="Clarifier down 50 Hz"
                    >
                      −
                    </button>
                    <span className="min-w-[100px] text-center text-xs font-bold orc-tabular text-white">
                      CLAR {clarifierHz >= 0 ? `+${clarifierHz}` : clarifierHz} Hz
                    </span>
                    <button
                      type="button"
                      disabled={!isSim}
                      onClick={() => void onPreviewShortwaveAction('clarifier_up')}
                      className="min-h-[34px] min-w-[38px] rounded border border-[#6bff42]/50 bg-[#061209] text-sm font-bold text-[#6bff42] hover:border-[#6bff42] disabled:opacity-40"
                      aria-label="Clarifier up 50 Hz"
                    >
                      +
                    </button>
                  </div>
                </div>
              )}

              {/* Direct-Q Nyquist fold warning */}
              {sw?.spectrum_inverted && (
                <div className="mt-2.5 flex items-center gap-2 rounded border border-[#ffe421]/50 bg-[#ffe421]/10 px-3 py-1.5 text-xs text-[#ffe421]">
                  <AlertTriangle className="w-4 h-4 shrink-0" />
                  <span>
                    Direct-Q Nyquist fold (14.4 – 24.0 MHz): RTL-SDR Q-branch spectrum is inverted
                    above 14.4 MHz.
                  </span>
                </div>
              )}
            </div>

            {/* 11-Button Quick Control Deck matching shortwave_dashboard.cpp:337-415 */}
            <div className="rounded-lg border border-[#292829] bg-[#070c12] p-3 space-y-2.5">
              <div className="flex items-center justify-between text-[11px] text-[#8c8e8c]">
                <span className="font-bold tracking-wider text-[#29cfff] uppercase">
                  RECEIVER &amp; AUDIO DSP CONTROLS
                </span>
                {!isSim && (
                  <span className="text-[#ff9a2e]">
                    Preview-only controls disabled on live hardware
                  </span>
                )}
              </div>

              {/* Row 1: Tuning & Demod (STEP, < FILTER >, MODE, TUNER) */}
              <div className="grid grid-cols-2 sm:grid-cols-6 gap-2">
                <button
                  type="button"
                  disabled={!isSim}
                  onClick={() => void onPreviewShortwaveAction('step_cycle')}
                  className="min-h-[44px] px-2.5 rounded border border-[#29cfff]/40 bg-[#0c1622] text-xs font-bold orc-tabular text-white hover:border-[#29cfff] disabled:opacity-45 disabled:cursor-not-allowed transition"
                >
                  STEP {stepHz >= 1000 ? `${stepHz / 1000} kHz` : `${stepHz} Hz`}
                </button>

                <div className="col-span-2 sm:col-span-2 grid grid-cols-[38px_minmax(0,1fr)_38px] gap-1">
                  <button
                    type="button"
                    disabled={!isSim || isSsb}
                    onClick={() => void onPreviewShortwaveAction('filter_down')}
                    aria-label="Narrow filter bandwidth"
                    className="min-h-[44px] rounded border border-[#29cfff]/35 bg-[#0c1622] text-sm font-bold text-[#29cfff] hover:border-[#29cfff] disabled:opacity-35 disabled:cursor-not-allowed"
                  >
                    &lt;
                  </button>
                  <button
                    type="button"
                    disabled={!isSim || isSsb}
                    onClick={() => void onPreviewShortwaveAction('filter_cycle')}
                    className={`min-h-[44px] px-2 rounded border text-xs font-bold orc-tabular transition ${
                      isSsb
                        ? 'border-[#292829] bg-[#0a1018] text-[#8c8e8c] cursor-not-allowed'
                        : 'border-[#29cfff]/40 bg-[#0c1622] text-white hover:border-[#29cfff] disabled:opacity-45'
                    }`}
                  >
                    FILTER {(filterBwHz / 1000).toFixed(1)} kHz
                  </button>
                  <button
                    type="button"
                    disabled={!isSim || isSsb}
                    onClick={() => void onPreviewShortwaveAction('filter_up')}
                    aria-label="Widen filter bandwidth"
                    className="min-h-[44px] rounded border border-[#29cfff]/35 bg-[#0c1622] text-sm font-bold text-[#29cfff] hover:border-[#29cfff] disabled:opacity-35 disabled:cursor-not-allowed"
                  >
                    &gt;
                  </button>
                </div>

                <button
                  type="button"
                  disabled={!isSim}
                  onClick={() => void onPreviewShortwaveAction('mode_cycle')}
                  className={`col-span-1 sm:col-span-2 min-h-[44px] px-3 rounded border text-xs font-bold tracking-wider transition disabled:opacity-45 disabled:cursor-not-allowed ${
                    isSsb
                      ? 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                      : 'border-[#29cfff]/50 bg-[#0e2436] text-[#29cfff]'
                  }`}
                >
                  {modeAuto ? `AUTO ${effectiveMode}` : effectiveMode}
                </button>

                <button
                  type="button"
                  onClick={() => setTunerDrawerOpen((v) => !v)}
                  className={`min-h-[44px] px-3 rounded border text-xs font-bold tracking-wider inline-flex items-center justify-center gap-1.5 transition ${
                    tunerDrawerOpen
                      ? 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                      : 'border-[#29cfff]/50 bg-[#0c1622] text-[#29cfff] hover:border-[#29cfff]'
                  }`}
                >
                  <SlidersHorizontal className="w-3.5 h-3.5" />
                  <span>TUNER</span>
                </button>
              </div>

              {/* Row 2: Audio DSP (CLEAN, BOOST, NR, NOTCH, SQL + manual -5/+5 dB) */}
              <div className="grid grid-cols-2 sm:grid-cols-5 gap-2">
                <button
                  type="button"
                  disabled={!isSim}
                  onClick={() => void onPreviewShortwaveAction('clean_audio')}
                  className={`min-h-[42px] px-2.5 rounded border text-xs font-bold tracking-wide inline-flex items-center justify-center gap-1.5 transition disabled:opacity-40 disabled:cursor-not-allowed ${
                    sw?.dsp.clean_active
                      ? 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                      : 'border-[#292829] bg-[#0c141e] text-[#cde7f5] hover:border-[#29cfff]/60'
                  }`}
                >
                  <Sparkles className="w-3.5 h-3.5" />
                  <span>CLEAN</span>
                </button>

                <button
                  type="button"
                  disabled={!isSim}
                  onClick={() => void onPreviewShortwaveAction('audio_boost')}
                  className={`min-h-[42px] px-2.5 rounded border text-xs font-bold tracking-wide inline-flex items-center justify-center gap-1.5 transition disabled:opacity-40 disabled:cursor-not-allowed ${
                    sw?.dsp.audio_boost
                      ? 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                      : 'border-[#292829] bg-[#0c141e] text-[#cde7f5] hover:border-[#29cfff]/60'
                  }`}
                >
                  <Volume2 className="w-3.5 h-3.5" />
                  <span>BOOST {sw?.dsp.audio_boost ? '+12dB' : ''}</span>
                </button>

                <button
                  type="button"
                  disabled={!isSim}
                  onClick={() => void onPreviewShortwaveAction('noise_reduction_cycle')}
                  className={`min-h-[42px] px-2.5 rounded border text-xs font-bold tracking-wide transition disabled:opacity-40 disabled:cursor-not-allowed ${
                    sw && sw.dsp.noise_reduction !== 'off'
                      ? 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                      : 'border-[#292829] bg-[#0c141e] text-[#cde7f5] hover:border-[#29cfff]/60'
                  }`}
                >
                  NR {(sw?.dsp.noise_reduction ?? 'off').toUpperCase()}
                </button>

                <button
                  type="button"
                  disabled={!isSim}
                  onClick={() => void onPreviewShortwaveAction('auto_notch_toggle')}
                  className={`min-h-[42px] px-2.5 rounded border text-xs font-bold tracking-wide inline-flex items-center justify-center gap-1 transition disabled:opacity-40 disabled:cursor-not-allowed ${
                    sw?.dsp.auto_notch
                      ? sw.dsp_metrics.notch_active
                        ? 'border-[#ffe421] bg-[#2a2308] text-[#ffe421]'
                        : 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                      : 'border-[#292829] bg-[#0c141e] text-[#cde7f5] hover:border-[#29cfff]/60'
                  }`}
                >
                  <AudioWaveform className="w-3.5 h-3.5" />
                  <span>
                    {sw?.dsp.auto_notch && sw.dsp_metrics.notch_active
                      ? `NOTCH ${sw.dsp_metrics.notch_hz}Hz`
                      : 'NOTCH'}
                  </span>
                </button>

                <div className="col-span-2 sm:col-span-1 flex items-center gap-1">
                  {sw?.dsp.squelch === 'manual' && (
                    <button
                      type="button"
                      disabled={!isSim}
                      onClick={() => void onPreviewShortwaveAction('squelch_down')}
                      className="min-h-[42px] px-2 rounded border border-[#29cfff]/40 bg-[#0c1622] text-xs font-bold text-[#29cfff]"
                      aria-label="Lower manual squelch by 5 dB"
                    >
                      -5
                    </button>
                  )}
                  <button
                    type="button"
                    disabled={!isSim}
                    onClick={() => void onPreviewShortwaveAction('squelch_cycle')}
                    className={`flex-1 min-h-[42px] px-2 rounded border text-xs font-bold orc-tabular transition disabled:opacity-40 disabled:cursor-not-allowed ${
                      sw && sw.dsp.squelch !== 'off'
                        ? sw.dsp_metrics.squelch_open
                          ? 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                          : 'border-[#ff9a2e] bg-[#261607] text-[#ff9a2e]'
                        : 'border-[#292829] bg-[#0c141e] text-[#cde7f5] hover:border-[#29cfff]/60'
                    }`}
                  >
                    {sw?.dsp.squelch === 'auto'
                      ? 'SQL AUTO'
                      : sw?.dsp.squelch === 'manual'
                        ? `SQL ${sw.dsp.squelch_dbfs}dB`
                        : 'SQL OFF'}
                  </button>
                  {sw?.dsp.squelch === 'manual' && (
                    <button
                      type="button"
                      disabled={!isSim}
                      onClick={() => void onPreviewShortwaveAction('squelch_up')}
                      className="min-h-[42px] px-2 rounded border border-[#29cfff]/40 bg-[#0c1622] text-xs font-bold text-[#29cfff]"
                      aria-label="Raise manual squelch by 5 dB"
                    >
                      +5
                    </button>
                  )}
                </div>
              </div>
            </div>

            {/* Status Line + Spectrum & Waterfall + Verified Span Zoom Bar */}
            <div className="rounded-lg border border-[#292829] bg-[#070c12] p-3 space-y-2.5">
              {/* Status line matching shortwave_dashboard.cpp:416-420 */}
              <div className="flex flex-wrap items-center justify-between gap-2 text-xs orc-tabular">
                <div className="flex flex-wrap items-center gap-2">
                  <span
                    className={`font-bold ${
                      receiving ? 'text-[#6bff42]' : 'text-[#ff9a2e]'
                    }`}
                  >
                    {receiving ? 'LIVE IQ' : 'WAITING'}
                  </span>
                  <span className="text-[#8c8e8c]">|</span>
                  <span className="text-white font-semibold">{signalDbfs.toFixed(1)} dBFS</span>
                  <span className="text-[#8c8e8c]">|</span>
                  <span className="text-[#29cfff]">{Math.round(spanHz / 1000)} kHz span</span>
                  {sw && sw.controls.clipping_percent > 0.1 && (
                    <>
                      <span className="text-[#8c8e8c]">|</span>
                      <span className="font-bold text-[#ff3b3b]">
                        CLIP {sw.controls.clipping_percent.toFixed(1)}%
                      </span>
                    </>
                  )}
                </div>
                <span className="text-[11px] text-[#8c8e8c]">
                  Tap spectrum to tune · CLASSIC default palette
                </span>
              </div>

              <SpectrumWaterfall
                binsRef={binsRef}
                frequencyHz={currentHz}
                spanHz={spanHz}
                filterBandwidthHz={filterBwHz}
                minTuneHz={SW_MIN_HZ}
                maxTuneHz={isHardware ? SW_HW_SAFE_MAX_HZ : SW_MAX_HZ}
                onTuneHz={handleSpectrumTap}
                defaultPalette="CLASSIC"
                accentScheme="am"
                title="SHORTWAVE SPECTRUM & WATERFALL"
              />

              {/* Bottom Zoom Controls matching shortwave_dashboard.cpp:722-735 — VERIFIED FIRMWARE ACTIONS */}
              <div className="grid grid-cols-3 gap-2 pt-1">
                <button
                  type="button"
                  disabled={connectionMode === 'disconnected'}
                  onClick={() => void onFirmwareAction('span_down')}
                  className="min-h-[42px] rounded border border-[#29cfff]/45 bg-[#0c1622] text-xs font-bold tracking-wider text-[#29cfff] hover:border-[#29cfff] disabled:opacity-40 inline-flex items-center justify-center gap-1.5"
                >
                  <ZoomIn className="w-4 h-4" />
                  <span>ZOOM IN</span>
                </button>
                <div className="min-h-[42px] rounded border border-[#292829] bg-[#04080d] text-xs font-bold orc-tabular text-white inline-flex items-center justify-center">
                  SPAN {Math.round(spanHz / 1000)} kHz
                </div>
                <button
                  type="button"
                  disabled={connectionMode === 'disconnected'}
                  onClick={() => void onFirmwareAction('span_up')}
                  className="min-h-[42px] rounded border border-[#29cfff]/45 bg-[#0c1622] text-xs font-bold tracking-wider text-[#29cfff] hover:border-[#29cfff] disabled:opacity-40 inline-flex items-center justify-center gap-1.5"
                >
                  <ZoomOut className="w-4 h-4" />
                  <span>ZOOM OUT</span>
                </button>
              </div>
            </div>
          </div>

          {/* Desktop side-by-side Tuner Drawer */}
          {tunerDrawerOpen && (
            <aside className="hidden xl:block" aria-label="Shortwave tuner controls">
              {renderTunerDrawerContent()}
            </aside>
          )}
        </div>
      )}

      {/* Mobile / Tablet Slide-Over Tuner Drawer */}
      {tunerDrawerOpen && activeTab === 'live' && (
        <div
          className="fixed inset-0 z-40 xl:hidden flex justify-end bg-black/70"
          role="dialog"
          aria-modal="true"
          aria-label="Shortwave Tuner Drawer"
        >
          <div
            className="flex-1"
            onClick={() => setTunerDrawerOpen(false)}
            aria-hidden="true"
          />
          <div className="w-full max-w-sm h-full overflow-y-auto p-3">
            {renderTunerDrawerContent()}
          </div>
        </div>
      )}

      {/* ==================== TAB 2: ON AIR ==================== */}
      {activeTab === 'on_air' && (
        <div className="space-y-4">
          <div className="rounded-lg border border-[#292829] bg-[#070c12] p-4">
            <div className="flex flex-wrap items-start justify-between gap-3">
              <div>
                <h2 className="orc-display text-lg font-bold tracking-wider text-[#29cfff]">
                  ON AIR
                </h2>
                <p className="text-xs text-[#8c8e8c] mt-0.5">
                  Local schedules are suggestions, never decoded identity
                </p>
              </div>
              <div className="flex flex-wrap items-center gap-2">
                <span className="px-2.5 py-1 rounded border border-[#292829] bg-[#04080d] text-xs orc-tabular text-[#cde7f5]">
                  {utcValid ? formatUtcMinute(utcMinute) : 'UTC INVALID'}
                </span>
                <span
                  className={`px-2.5 py-1 rounded border text-[11px] font-bold tracking-wide ${
                    storageReady && isSim
                      ? 'border-[#6bff42]/50 bg-[#0a2a12] text-[#6bff42]'
                      : 'border-[#ff9a2e]/50 bg-[#261607] text-[#ff9a2e]'
                  }`}
                >
                  {storageLabel}
                </span>
                {isSim && (
                  <button
                    type="button"
                    onClick={() => void onPreviewShortwaveAction('utc_valid_toggle')}
                    className="px-2.5 py-1 rounded border border-[#ffe421]/50 bg-[#262007] text-[11px] font-bold text-[#ffe421] hover:border-[#ffe421]"
                  >
                    Sim UTC: {utcValid ? 'VALID' : 'UNSET'}
                  </button>
                )}
              </div>
            </div>

            <div className="mt-4">
              {!utcValid ? (
                <div className="rounded-lg border border-[#ff9a2e] bg-[#261607]/60 p-4">
                  <div className="text-sm font-bold tracking-wider text-[#ff9a2e]">
                    SET UTC TO USE ON AIR
                  </div>
                  <p className="mt-1 text-xs text-[#ffd09b]">
                    Schedules stay hidden until the device clock is valid.
                  </p>
                </div>
              ) : onAirMatches.length > 0 ? (
                <div className="space-y-2.5">
                  <div className="text-xs font-bold tracking-wider text-[#6bff42] uppercase">
                    MATCHING LOCAL SCHEDULE AT {formatShortMhz(currentHz)} MHz (±2.5 kHz)
                  </div>
                  {onAirMatches.map((card) => (
                    <button
                      key={`${card.station}-${card.frequency_hz}`}
                      type="button"
                      onClick={() => handleTuneHz(card.frequency_hz, true)}
                      className="w-full text-left rounded-lg border border-[#6bff42]/60 bg-[#0a1d11] hover:border-[#6bff42] p-3.5 transition"
                    >
                      <div className="flex flex-wrap items-baseline justify-between gap-2">
                        <div className="text-sm sm:text-base font-bold text-white orc-tabular">
                          <span className="text-[#6bff42]">
                            {formatShortMhz(card.frequency_hz)} MHz
                          </span>{' '}
                          {card.station} <span className="text-[#8c8e8c]">|</span>{' '}
                          <span className="text-[#cde7f5] font-medium">{card.program}</span>
                        </div>
                        <span className="text-[11px] font-semibold text-[#29cfff]">
                          {(card.power_w / 1000).toFixed(0)} kW · {card.source}
                        </span>
                      </div>
                      <div className="mt-1.5 flex flex-wrap gap-x-4 gap-y-1 text-xs text-[#8c8e8c]">
                        <span>Callsign: {card.callsign}</span>
                        <span>Country: {card.country}</span>
                        <span>Language: {card.language}</span>
                        <span>Site: {card.transmitter}</span>
                        <span>Target: {card.target}</span>
                      </div>
                    </button>
                  ))}
                </div>
              ) : (
                <div className="rounded-lg border border-[#ff9a2e]/70 bg-[#261607]/45 p-4">
                  <div className="text-sm font-bold tracking-wider text-[#ff9a2e]">
                    NO MATCHING LOCAL SCHEDULE
                  </div>
                  <p className="mt-1 text-xs text-[#ffd09b]">
                    Tune near a listed station frequency (±2.5 kHz) or use HUNT to explore. Current
                    frequency: {formatShortMhz(currentHz)} MHz.
                  </p>
                </div>
              )}
            </div>
          </div>

          {/* Built-in Reference Schedule Cards (exact 4 kStations from shortwave_model.cpp:28-41) */}
          <div className="rounded-lg border border-[#292829] bg-[#070c12] p-4">
            <div className="flex flex-wrap items-center justify-between gap-2 mb-3">
              <div>
                <h3 className="text-xs font-bold tracking-wider text-[#29cfff] uppercase">
                  BUILT-IN TIME &amp; FREQUENCY REFERENCE STATIONS (shortwave_model.cpp)
                </h3>
                <p className="text-[11px] text-[#8c8e8c]">
                  All 4 built-in stations are below 24 MHz and can be tuned directly.
                </p>
              </div>
            </div>
            <div className="grid grid-cols-1 sm:grid-cols-2 lg:grid-cols-4 gap-2.5">
              {builtinStations.map((card) => {
                const isTuned = Math.abs(card.frequency_hz - currentHz) <= card.tolerance_hz;
                return (
                  <button
                    key={`${card.station}-${card.frequency_hz}`}
                    type="button"
                    disabled={connectionMode === 'disconnected'}
                    onClick={() => handleTuneHz(card.frequency_hz, true)}
                    className={`text-left rounded-lg border p-3 transition disabled:opacity-40 ${
                      isTuned
                        ? 'border-[#6bff42] bg-[#0a2a12]'
                        : 'border-[#292829] bg-[#0b121b] hover:border-[#29cfff]'
                    }`}
                  >
                    <div className="flex items-center justify-between gap-2">
                      <span className="text-sm font-bold orc-tabular text-[#6bff42]">
                        {formatShortMhz(card.frequency_hz)} MHz
                      </span>
                      <span className="text-[11px] font-bold text-[#29cfff]">{card.station}</span>
                    </div>
                    <div className="mt-1 text-xs text-white font-medium">{card.program}</div>
                    <div className="mt-1 text-[11px] text-[#8c8e8c]">
                      {card.transmitter} · {(card.power_w / 1000).toFixed(0)} kW
                    </div>
                  </button>
                );
              })}
            </div>
          </div>
        </div>
      )}

      {/* ==================== TAB 3: HUNT ==================== */}
      {activeTab === 'hunt' && (
        <div className="rounded-lg border border-[#292829] bg-[#070c12] p-4 space-y-4">
          <div className="flex flex-wrap items-start justify-between gap-3">
            <div>
              <h2 className="orc-display text-lg font-bold tracking-wider text-[#29cfff]">HUNT</h2>
              <p className="text-xs text-[#8c8e8c] mt-0.5">
                Scan one broadcast band and keep the strongest candidates (5 kHz steps)
              </p>
            </div>
            {sw && (
              <div className="text-xs font-bold orc-tabular text-[#6bff42]">
                {sw.hunt_active
                  ? `SCANNING ${sw.hunt_step} / ${sw.hunt_total}`
                  : sw.hunt_total > 0
                    ? `COMPLETE ${sw.hunt_step} / ${sw.hunt_total}`
                    : 'IDLE'}
              </div>
            )}
          </div>

          {!isSim && (
            <div className="rounded border border-[#ff9a2e]/45 bg-[#ff9a2e]/10 p-3 text-xs text-[#ffd09b]">
              Band Hunt sweep is currently simulated in preview mode only — Tab5{' '}
              <code className="text-white">web_console.cpp</code> does not expose Shortwave Hunt
              endpoints yet.
            </div>
          )}

          {/* Band Selector Toolbar matching shortwave_dashboard.cpp:495-520 */}
          <div className="grid grid-cols-1 lg:grid-cols-[auto_minmax(0,1fr)_auto] gap-2.5 items-center">
            <div className="flex items-center gap-1.5">
              <button
                type="button"
                disabled={!isSim || sw?.hunt_active}
                onClick={() => {
                  if (!sw || bands.length === 0) return;
                  const prev = (sw.hunt_band_index - 1 + bands.length) % bands.length;
                  void onPreviewShortwaveAction('hunt_band_select', { value: prev });
                }}
                aria-label="Previous broadcast band"
                className="min-h-[44px] min-w-[44px] rounded border border-[#29cfff]/45 bg-[#0c1622] text-[#29cfff] hover:border-[#29cfff] disabled:opacity-40 inline-flex items-center justify-center"
              >
                <ChevronLeft className="w-5 h-5" />
              </button>
              <div className="flex-1 lg:min-w-[260px] min-h-[44px] px-3 rounded border border-[#29cfff]/50 bg-[#04080d] flex items-center justify-center text-xs sm:text-sm font-bold orc-tabular text-white">
                {activeHuntBand
                  ? `BAND ${activeHuntBand.label}  ${(activeHuntBand.min_hz / 1e6).toFixed(2)} – ${(
                      activeHuntBand.max_hz / 1e6
                    ).toFixed(2)} MHz`
                  : 'BAND 31m  9.40 – 9.90 MHz'}
              </div>
              <button
                type="button"
                disabled={!isSim || sw?.hunt_active}
                onClick={() => {
                  if (!sw || bands.length === 0) return;
                  const next = (sw.hunt_band_index + 1) % bands.length;
                  void onPreviewShortwaveAction('hunt_band_select', { value: next });
                }}
                aria-label="Next broadcast band"
                className="min-h-[44px] min-w-[44px] rounded border border-[#29cfff]/45 bg-[#0c1622] text-[#29cfff] hover:border-[#29cfff] disabled:opacity-40 inline-flex items-center justify-center"
              >
                <ChevronRight className="w-5 h-5" />
              </button>
            </div>

            {/* Progress bar */}
            <div className="h-2.5 rounded-full bg-[#0d1622] border border-[#292829] overflow-hidden">
              <div
                className="h-full bg-[#6bff42] transition-all duration-150"
                style={{
                  width: `${
                    sw && sw.hunt_total > 0
                      ? Math.min(100, Math.round((sw.hunt_step / sw.hunt_total) * 100))
                      : 0
                  }%`,
                }}
              />
            </div>

            <div className="flex items-center gap-2">
              <button
                type="button"
                disabled={!isSim || sw?.hunt_active}
                onClick={() =>
                  void onPreviewShortwaveAction('hunt_start', {
                    value: sw?.hunt_band_index ?? 0,
                  })
                }
                className="flex-1 lg:flex-none min-h-[44px] px-5 rounded border border-[#6bff42] bg-[#6bff42] text-xs font-bold tracking-wider text-[#04070c] hover:bg-[#82ff60] disabled:opacity-45 disabled:cursor-not-allowed"
              >
                {sw?.hunt_active ? 'SCANNING' : 'START'}
              </button>
              <button
                type="button"
                disabled={!isSim || !sw?.hunt_active}
                onClick={() => void onPreviewShortwaveAction('hunt_cancel')}
                className="flex-1 lg:flex-none min-h-[44px] px-4 rounded border border-[#ff3b3b]/75 bg-[#230b0b] text-xs font-bold tracking-wider text-[#ff5a5a] hover:bg-[#321010] disabled:opacity-35 disabled:cursor-not-allowed"
              >
                CANCEL
              </button>
            </div>
          </div>

          {/* 14-Band Quick Selector Strip (120m..11m from shortwave_model.cpp:9-24) */}
          {bands.length > 0 && (
            <div className="flex flex-wrap gap-1.5">
              {bands.map((b, idx) => (
                <button
                  key={b.label}
                  type="button"
                  disabled={!isSim || sw?.hunt_active}
                  onClick={() => void onPreviewShortwaveAction('hunt_band_select', { value: idx })}
                  className={`px-2.5 py-1 rounded border text-[11px] font-bold orc-tabular transition disabled:opacity-45 ${
                    sw?.hunt_band_index === idx
                      ? 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                      : 'border-[#292829] bg-[#0b121b] text-[#8c8e8c] hover:border-[#29cfff]/60 hover:text-white'
                  }`}
                >
                  {b.label}
                </button>
              ))}
            </div>
          )}

          {/* Hunt Results List (top 6 matching shortwave_dashboard.cpp:526 + expand to 16) */}
          {visibleHuntCandidates.length === 0 ? (
            <div className="rounded-lg border border-[#292829] bg-[#04080d] p-6 text-center">
              <div className="text-sm font-bold tracking-wider text-[#ffe421]">
                {sw?.hunt_active ? 'LISTENING FOR PEAKS...' : 'NO HUNT RESULTS YET'}
              </div>
              <p className="mt-1 text-xs text-[#8c8e8c]">
                {sw?.hunt_active
                  ? `Sweeping ${activeHuntBand?.label ?? ''} in 5 kHz steps...`
                  : 'Select any of the 14 shortwave broadcast bands and tap START.'}
              </p>
            </div>
          ) : (
            <div className="space-y-2">
              <div className="grid grid-cols-1 md:grid-cols-2 gap-2">
                {visibleHuntCandidates.map((cand, i) => {
                  const strengthPct = Math.max(
                    8,
                    Math.min(100, Math.round(((cand.level_dbfs + 75) / 55) * 100)),
                  );
                  return (
                    <button
                      key={`${cand.frequency_hz}-${i}`}
                      type="button"
                      onClick={() => handleTuneHz(cand.frequency_hz, true)}
                      className="text-left rounded-lg border border-[#292829] bg-[#0b121b] hover:border-[#6bff42] p-3 transition"
                    >
                      <div className="flex items-center justify-between gap-2 text-sm font-bold orc-tabular">
                        <span className="text-white">
                          <span className="text-[#29cfff] mr-1.5">{i + 1}.</span>
                          {formatShortMhz(cand.frequency_hz)} MHz
                        </span>
                        <span className="text-[#6bff42]">{cand.level_dbfs.toFixed(1)} dBFS</span>
                      </div>
                      <div className="mt-2 h-1.5 rounded-full bg-[#04080d] overflow-hidden">
                        <div
                          className="h-full bg-gradient-to-r from-[#29cfff] to-[#6bff42]"
                          style={{ width: `${strengthPct}%` }}
                        />
                      </div>
                    </button>
                  );
                })}
              </div>

              {huntCandidates.length > 6 && (
                <div className="pt-1 flex justify-end">
                  <button
                    type="button"
                    onClick={() => setShowAllHuntCandidates((v) => !v)}
                    className="px-3 py-1.5 rounded border border-[#29cfff]/40 text-xs font-semibold text-[#29cfff] hover:border-[#29cfff]"
                  >
                    {showAllHuntCandidates
                      ? 'Show Top 6 (Tab5 Default)'
                      : `Show All ${huntCandidates.length} Peaks`}
                  </button>
                </div>
              )}
            </div>
          )}
        </div>
      )}

      {/* ==================== TAB 4: MEMORY ==================== */}
      {activeTab === 'memory' && (
        <div className="rounded-lg border border-[#292829] bg-[#070c12] p-4 space-y-4">
          <div className="flex flex-wrap items-start justify-between gap-3">
            <div>
              <h2 className="orc-display text-lg font-bold tracking-wider text-[#29cfff]">
                MEMORY
              </h2>
              <p className="text-xs text-[#8c8e8c] mt-0.5">
                Saved frequencies live on the SD card ({memories.length} saved · 7 per page)
              </p>
            </div>
            <div className="flex items-center gap-2">
              <span
                className={`px-2.5 py-1 rounded border text-[11px] font-bold tracking-wide ${
                  storageReady && isSim
                    ? 'border-[#6bff42]/50 bg-[#0a2a12] text-[#6bff42]'
                    : 'border-[#ff9a2e]/50 bg-[#261607] text-[#ff9a2e]'
                }`}
              >
                {storageLabel}
              </span>
              {isSim && (
                <button
                  type="button"
                  onClick={() => void onPreviewShortwaveAction('storage_status_toggle')}
                  className="px-2.5 py-1 rounded border border-[#ffe421]/50 bg-[#262007] text-[11px] font-bold text-[#ffe421]"
                >
                  Sim SD: {storageReady ? 'READY' : 'OFFLINE'}
                </button>
              )}
            </div>
          </div>

          {/* Toolbar: < PAGE X / Y > SAVE CURRENT */}
          <div className="flex flex-wrap items-center justify-between gap-2.5">
            <div className="flex items-center gap-1.5">
              <button
                type="button"
                disabled={memoryPage <= 0}
                onClick={() => {
                  setConfirmDeleteMemIdx(null);
                  setMemoryPage((p) => Math.max(0, p - 1));
                }}
                aria-label="Previous memory page"
                className="min-h-[40px] min-w-[40px] rounded border border-[#29cfff]/40 bg-[#0c1622] text-[#29cfff] disabled:opacity-35 inline-flex items-center justify-center"
              >
                <ChevronLeft className="w-4 h-4" />
              </button>
              <span className="min-w-[100px] text-center text-xs font-bold orc-tabular text-white">
                PAGE {memoryPage + 1} / {memoryPageCount}
              </span>
              <button
                type="button"
                disabled={memoryPage >= memoryPageCount - 1}
                onClick={() => {
                  setConfirmDeleteMemIdx(null);
                  setMemoryPage((p) => Math.min(memoryPageCount - 1, p + 1));
                }}
                aria-label="Next memory page"
                className="min-h-[40px] min-w-[40px] rounded border border-[#29cfff]/40 bg-[#0c1622] text-[#29cfff] disabled:opacity-35 inline-flex items-center justify-center"
              >
                <ChevronRight className="w-4 h-4" />
              </button>
            </div>

            <button
              type="button"
              disabled={!isSim || !storageReady}
              onClick={openMemorySaveModal}
              className="min-h-[40px] px-4 rounded border border-[#6bff42] bg-[#6bff42] text-xs font-bold tracking-wider text-[#04070c] hover:bg-[#82ff60] disabled:opacity-40 disabled:cursor-not-allowed"
            >
              SAVE CURRENT ({formatShortMhz(currentHz)} MHz)
            </button>
          </div>

          {!isSim ? (
            <div className="rounded border border-[#ff9a2e]/45 bg-[#ff9a2e]/10 p-4 text-xs text-[#ffd09b]">
              SD card Shortwave Memory CRUD is not yet exposed by Tab5{' '}
              <code className="text-white">web_console.cpp</code>.
            </div>
          ) : pageMemories.length === 0 ? (
            <div className="rounded-lg border border-[#292829] bg-[#04080d] p-6 text-center text-xs text-[#8c8e8c]">
              No saved shortwave memories yet. Tap SAVE CURRENT to bookmark the active frequency.
            </div>
          ) : (
            <div className="space-y-2">
              {pageMemories.map((rec, relIdx) => {
                const absIdx = memoryStart + relIdx;
                const confirming = confirmDeleteMemIdx === absIdx;
                return (
                  <div
                    key={`${rec.frequency_hz}-${rec.mode}-${absIdx}`}
                    className="rounded-lg border border-[#292829] bg-[#0b121b] p-3 flex flex-col sm:flex-row sm:items-center justify-between gap-2.5"
                  >
                    <button
                      type="button"
                      onClick={() => handleTuneHz(rec.frequency_hz, true)}
                      className="text-left flex-1 min-w-0 group"
                    >
                      <div className="flex flex-wrap items-baseline gap-x-2 gap-y-0.5 text-sm orc-tabular">
                        <span className="text-[#8c8e8c] font-bold">{absIdx + 1}.</span>
                        <span className="font-bold text-[#6bff42] group-hover:text-[#29cfff] transition">
                          {formatShortMhz(rec.frequency_hz)} MHz
                        </span>
                        <span className="px-1.5 py-0.5 rounded bg-[#0e2436] text-[10px] font-bold text-[#29cfff]">
                          {rec.mode}
                        </span>
                        <span className="font-semibold text-white truncate">
                          {rec.station || 'Unlabeled signal'}
                        </span>
                      </div>
                      {rec.notes && (
                        <p className="mt-1 text-xs text-[#8c8e8c] truncate">{rec.notes}</p>
                      )}
                    </button>

                    <div className="flex items-center gap-1.5 shrink-0">
                      <button
                        type="button"
                        disabled={!storageReady}
                        onClick={() =>
                          void onPreviewShortwaveAction('favorite_memory', { value: absIdx })
                        }
                        className={`min-h-[36px] px-2.5 rounded border text-xs font-bold inline-flex items-center gap-1 transition disabled:opacity-40 ${
                          rec.favorite
                            ? 'border-[#ffe421] bg-[#2a2308] text-[#ffe421]'
                            : 'border-[#292829] bg-[#070c12] text-[#8c8e8c] hover:text-white'
                        }`}
                      >
                        <Star className={`w-3.5 h-3.5 ${rec.favorite ? 'fill-[#ffe421]' : ''}`} />
                        <span>{rec.favorite ? 'FAV' : 'STAR'}</span>
                      </button>

                      <button
                        type="button"
                        disabled={!storageReady}
                        onClick={() => openMemoryEditModal(absIdx)}
                        className="min-h-[36px] px-2.5 rounded border border-[#29cfff]/40 bg-[#0c1622] text-xs font-bold text-[#29cfff] hover:border-[#29cfff] disabled:opacity-40 inline-flex items-center gap-1"
                      >
                        <Pencil className="w-3.5 h-3.5" />
                        <span>EDIT</span>
                      </button>

                      <button
                        type="button"
                        disabled={!storageReady}
                        onClick={() => {
                          if (!confirming) {
                            setConfirmDeleteMemIdx(absIdx);
                          } else {
                            setConfirmDeleteMemIdx(null);
                            void onPreviewShortwaveAction('delete_memory', { value: absIdx });
                          }
                        }}
                        className={`min-h-[36px] px-2.5 rounded border text-xs font-bold inline-flex items-center gap-1 transition disabled:opacity-40 ${
                          confirming
                            ? 'border-[#ff3b3b] bg-[#ff3b3b] text-[#04070c]'
                            : 'border-[#ff3b3b]/60 bg-[#230b0b] text-[#ff5a5a] hover:bg-[#321010]'
                        }`}
                      >
                        <Trash2 className="w-3.5 h-3.5" />
                        <span>{confirming ? 'CONFIRM' : 'DELETE'}</span>
                      </button>
                    </div>
                  </div>
                );
              })}
            </div>
          )}
        </div>
      )}

      {/* ==================== TAB 5: LOGBOOK ==================== */}
      {activeTab === 'logbook' && (
        <div className="rounded-lg border border-[#292829] bg-[#070c12] p-4 space-y-4">
          <div className="flex flex-wrap items-start justify-between gap-3">
            <div>
              <h2 className="orc-display text-lg font-bold tracking-wider text-[#29cfff]">
                LOGBOOK
              </h2>
              <p className="text-xs text-[#8c8e8c] mt-0.5">
                Reception history and community-friendly exports ({logs.length} entries · 7 per
                page)
              </p>
            </div>
            <span
              className={`px-2.5 py-1 rounded border text-[11px] font-bold tracking-wide ${
                storageReady && isSim
                  ? 'border-[#6bff42]/50 bg-[#0a2a12] text-[#6bff42]'
                  : 'border-[#ff9a2e]/50 bg-[#261607] text-[#ff9a2e]'
              }`}
            >
              {storageLabel}
            </span>
          </div>

          {/* Toolbar: < PAGE X / Y > LOG CURRENT + EXPORT CSV + ADIF */}
          <div className="flex flex-wrap items-center justify-between gap-2.5">
            <div className="flex items-center gap-1.5">
              <button
                type="button"
                disabled={logPage <= 0}
                onClick={() => {
                  setConfirmDeleteLogIdx(null);
                  setLogPage((p) => Math.max(0, p - 1));
                }}
                aria-label="Previous logbook page"
                className="min-h-[40px] min-w-[40px] rounded border border-[#29cfff]/40 bg-[#0c1622] text-[#29cfff] disabled:opacity-35 inline-flex items-center justify-center"
              >
                <ChevronLeft className="w-4 h-4" />
              </button>
              <span className="min-w-[100px] text-center text-xs font-bold orc-tabular text-white">
                PAGE {logPage + 1} / {logPageCount}
              </span>
              <button
                type="button"
                disabled={logPage >= logPageCount - 1}
                onClick={() => {
                  setConfirmDeleteLogIdx(null);
                  setLogPage((p) => Math.min(logPageCount - 1, p + 1));
                }}
                aria-label="Next logbook page"
                className="min-h-[40px] min-w-[40px] rounded border border-[#29cfff]/40 bg-[#0c1622] text-[#29cfff] disabled:opacity-35 inline-flex items-center justify-center"
              >
                <ChevronRight className="w-4 h-4" />
              </button>
            </div>

            <div className="flex flex-wrap items-center gap-2">
              <button
                type="button"
                disabled={!isSim || !storageReady || !utcValid}
                onClick={openLogSaveModal}
                title={
                  !utcValid
                    ? 'Valid UTC clock is required to log a reception'
                    : 'Log current frequency'
                }
                className="min-h-[40px] px-4 rounded border border-[#6bff42] bg-[#6bff42] text-xs font-bold tracking-wider text-[#04070c] hover:bg-[#82ff60] disabled:opacity-40 disabled:cursor-not-allowed"
              >
                LOG CURRENT
              </button>
              <button
                type="button"
                disabled={!isSim || !storageReady || logs.length === 0}
                onClick={handleExportBoth}
                className="min-h-[40px] px-3.5 rounded border border-[#29cfff] bg-[#0e2436] text-xs font-bold tracking-wider text-[#29cfff] hover:bg-[#14344d] disabled:opacity-40 disabled:cursor-not-allowed inline-flex items-center gap-1.5"
              >
                <Download className="w-3.5 h-3.5" />
                <span>EXPORT CSV + ADIF</span>
              </button>
            </div>
          </div>

          {exportNotice && (
            <div className="rounded border border-[#6bff42]/60 bg-[#0a2a12] px-3 py-2 text-xs text-[#6bff42]">
              {exportNotice}
            </div>
          )}

          {!isSim ? (
            <div className="rounded border border-[#ff9a2e]/45 bg-[#ff9a2e]/10 p-4 text-xs text-[#ffd09b]">
              Shortwave Logbook storage and CSV/ADIF export are not yet exposed over HTTP in Tab5{' '}
              <code className="text-white">web_console.cpp</code>.
            </div>
          ) : pageLogs.length === 0 ? (
            <div className="rounded-lg border border-[#292829] bg-[#04080d] p-6 text-center text-xs text-[#8c8e8c]">
              No reception logs recorded yet. Tap LOG CURRENT to record the active signal.
            </div>
          ) : (
            <div className="space-y-2">
              {pageLogs.map((entry, relIdx) => {
                const absIdx = logStart + relIdx;
                const confirming = confirmDeleteLogIdx === absIdx;
                return (
                  <div
                    key={`${entry.timestamp_utc}-${entry.frequency_hz}-${absIdx}`}
                    className="rounded-lg border border-[#292829] bg-[#0b121b] p-3 flex flex-col sm:flex-row sm:items-center justify-between gap-2.5"
                  >
                    <button
                      type="button"
                      onClick={() => handleTuneHz(entry.frequency_hz, true)}
                      className="text-left flex-1 min-w-0 group"
                    >
                      <div className="flex flex-wrap items-baseline gap-x-2 gap-y-0.5 text-sm orc-tabular">
                        <span className="font-bold text-[#6bff42] group-hover:text-[#29cfff] transition">
                          {formatShortMhz(entry.frequency_hz)} MHz
                        </span>
                        <span className="px-1.5 py-0.5 rounded bg-[#0e2436] text-[10px] font-bold text-[#29cfff]">
                          {entry.mode}
                        </span>
                        <span className="text-xs font-semibold text-[#ffe421]">
                          {entry.signal_dbfs.toFixed(1)} dBFS
                        </span>
                        <span className="font-semibold text-white truncate">
                          {entry.station || 'Unidentified reception'}
                        </span>
                      </div>
                      <div className="mt-1 flex flex-wrap gap-x-3 gap-y-0.5 text-[11px] text-[#8c8e8c] orc-tabular">
                        <span>{formatUtcTimestamp(entry.timestamp_utc)}</span>
                        <span>Antenna: {entry.antenna || 'Not recorded'}</span>
                        <span>BW: {(entry.bandwidth_hz / 1000).toFixed(1)} kHz</span>
                      </div>
                      {entry.notes && (
                        <p className="mt-1 text-xs text-[#b4c8d8] truncate">{entry.notes}</p>
                      )}
                    </button>

                    <div className="flex items-center gap-1.5 shrink-0">
                      <button
                        type="button"
                        disabled={!storageReady}
                        onClick={() => openLogEditModal(absIdx)}
                        className="min-h-[36px] px-2.5 rounded border border-[#29cfff]/40 bg-[#0c1622] text-xs font-bold text-[#29cfff] hover:border-[#29cfff] disabled:opacity-40 inline-flex items-center gap-1"
                      >
                        <Pencil className="w-3.5 h-3.5" />
                        <span>EDIT</span>
                      </button>

                      <button
                        type="button"
                        disabled={!storageReady}
                        onClick={() => {
                          if (!confirming) {
                            setConfirmDeleteLogIdx(absIdx);
                          } else {
                            setConfirmDeleteLogIdx(null);
                            void onPreviewShortwaveAction('delete_log', { value: absIdx });
                          }
                        }}
                        className={`min-h-[36px] px-2.5 rounded border text-xs font-bold inline-flex items-center gap-1 transition disabled:opacity-40 ${
                          confirming
                            ? 'border-[#ff3b3b] bg-[#ff3b3b] text-[#04070c]'
                            : 'border-[#ff3b3b]/60 bg-[#230b0b] text-[#ff5a5a] hover:bg-[#321010]'
                        }`}
                      >
                        <Trash2 className="w-3.5 h-3.5" />
                        <span>{confirming ? 'CONFIRM' : 'DELETE'}</span>
                      </button>
                    </div>
                  </div>
                );
              })}
            </div>
          )}
        </div>
      )}

      {/* Firmware API Contract & Preview Boundary Disclosure */}
      <div className="rounded-lg border border-[#292829] bg-[#070c12] px-4 py-3 text-xs text-[#8c8e8c] space-y-1">
        <div className="font-bold tracking-wider text-[#29cfff] uppercase">
          SHORTWAVE FIRMWARE API CONTRACT
        </div>
        <p>
          <span className="text-[#6bff42] font-semibold">Verified Tab5/P4 endpoints:</span>{' '}
          <code className="text-[#cde7f5]">POST /api/action</code> (<code className="text-white">open=shortwave</code>,{' '}
          <code className="text-white">tune=&lt;hz&gt;</code> strictly &lt; 24.000 MHz,{' '}
          <code className="text-white">span_down</code>/<code className="text-white">span_up</code>,{' '}
          <code className="text-white">volume_up</code>/<code className="text-white">volume_down</code>,{' '}
          <code className="text-white">sound_toggle</code>),{' '}
          <code className="text-[#cde7f5]">GET /api/status</code>,{' '}
          <code className="text-[#cde7f5]">GET /api/spectrum</code>,{' '}
          <code className="text-[#cde7f5]">WS /api/audio/stream</code>.
        </p>
        <p>
          <span className="text-[#ffe421] font-semibold">Preview-only (not yet in web_console.cpp):</span>{' '}
          step cycle, AM filter width, AUTO/AM/USB/LSB pinning, ±1500 Hz SSB clarifier, Audio DSP
          (CLEAN/BOOST/NR/NOTCH/SQL), Tuner/RTL AGC &amp; RF gain, 14-band HUNT, ON AIR UTC state,
          and SD Memory/Logbook CRUD + CSV/ADIF exports.
        </p>
      </div>

      {/* Mobile Bottom 5-Tab Navigation Bar */}
      <nav
        aria-label="Shortwave mobile navigation"
        className="fixed bottom-0 inset-x-0 z-30 md:hidden border-t border-[#29cfff]/35 bg-[#070c12]/95 backdrop-blur grid grid-cols-5"
      >
        {SW_TABS.map((tab) => {
          const Icon = tab.icon;
          const active = activeTab === tab.id;
          return (
            <button
              key={tab.id}
              type="button"
              onClick={() => handleSwitchTab(tab.id)}
              className={`py-2.5 flex flex-col items-center justify-center gap-0.5 text-[10px] font-bold tracking-wide transition ${
                active ? 'text-[#6bff42] bg-[#0a2a12]/70' : 'text-[#8c8e8c]'
              }`}
            >
              <Icon className="w-4 h-4" />
              <span>{tab.label}</span>
            </button>
          );
        })}
      </nav>

      {/* Direct-Tune Keypad Modal (0.024 - 30.000 MHz, hardware-guarded < 24.000 MHz) */}
      <ShortwaveDirectTuneModal
        open={keypadOpen}
        currentHz={currentHz}
        connectionMode={connectionMode}
        onClose={() => setKeypadOpen(false)}
        onSubmitHz={(hz) => handleTuneHz(hz, false)}
      />

      {/* 2-Step Memory & Logbook Editor Modals */}
      <ShortwaveTextEditorModal
        open={editorState.open}
        kind={editorState.kind}
        subtitle={editorState.subtitle}
        initialPrimary={editorState.initialPrimary}
        initialNotes={editorState.initialNotes}
        onClose={() => setEditorState((prev) => ({ ...prev, open: false }))}
        onConfirm={handleEditorConfirm}
      />
    </div>
  );
};
