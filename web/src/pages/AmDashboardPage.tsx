import React, { useRef, useState } from 'react';
import {
  Radio,
  Search,
  Activity,
  Sliders,
  ChevronLeft,
  ChevronRight,
  Hash,
  BookmarkPlus,
  Pencil,
  Trash2,
  Check,
  Volume2,
  VolumeX,
  Circle,
  Home,
  Settings,
  AlertTriangle,
} from 'lucide-react';
import type {
  AmHardwareProfile,
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  PreviewState,
} from '../types/orcsdr';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';
import { AmDirectTuneModal } from '../components/am/AmDirectTuneModal';
import { volumeToPercent } from '../utils/firmwareContract';

// Mirrors apps/orcsdr-tab5/ui/am_dashboard.hpp & am_dashboard.cpp (4 tabs + 3 popups).
type AmTab = 'listen' | 'finder' | 'spectrum' | 'settings';

interface AmDashboardPageProps {
  status: FirmwareStatus | null;
  preview: PreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewAmAction: (action: string, value?: number | string | boolean) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

const AM_TABS: Array<{
  id: AmTab;
  label: string;
  icon: React.ComponentType<{ className?: string }>;
}> = [
  { id: 'listen', label: 'LISTEN', icon: Radio },
  { id: 'finder', label: 'FINDER', icon: Search },
  { id: 'spectrum', label: 'SPECTRUM', icon: Activity },
  { id: 'settings', label: 'SETTINGS', icon: Sliders },
];

const AM_MIN_HZ = 520_000;
const AM_MAX_HZ = 1_710_000;
const AM_MIN_FILTER_HZ = 3_000;
const AM_MAX_FILTER_HZ = 30_000;
const LONG_PRESS_MS = 700; // am_dashboard.cpp:945 kPresetHoldMs

// Mirrors am_dashboard.cpp:146-164 format_khz() / format_step_khz()
function formatAmKhzNumber(hz: number): string {
  if (!Number.isFinite(hz) || hz <= 0) return '—';
  if (hz % 1_000 === 0) return String(Math.round(hz / 1_000));
  return (hz / 1_000).toFixed(1);
}

function formatAmStepLabel(stepHz: number): string {
  if (!Number.isFinite(stepHz) || stepHz <= 0) return '1 kHz';
  if (stepHz % 1_000 === 0) return `${Math.round(stepHz / 1_000)} kHz`;
  return `${(stepHz / 1_000).toFixed(1)} kHz`;
}

// Mirrors am_dashboard.cpp:355-363 (18 segments across -90..-20 dBFS; 0..13 green, 14..17 yellow)
function signalLitSegments(dbfs: number): number {
  const norm = Math.max(0, Math.min(1, (dbfs + 90) / 70));
  return Math.round(norm * 18);
}

export const AmDashboardPage: React.FC<AmDashboardPageProps> = ({
  status,
  preview,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onPreviewAmAction,
  onNavigate,
}) => {
  const [tab, setTab] = useState<AmTab>('listen');
  const [directTuneOpen, setDirectTuneOpen] = useState(false);
  const [editPresetIndex, setEditPresetIndex] = useState<number | null>(null);

  // Track 700ms long-press on preset buttons (mirrors am_dashboard.cpp:940-954)
  const holdTimerRef = useRef<number | null>(null);
  const holdFiredRef = useRef(false);

  const isPreview = connectionMode === 'simulated' && preview !== null;
  const isDisconnected = connectionMode === 'disconnected';
  const am = preview?.am ?? null;

  // Authoritative frequency/signal/audio state:
  // In preview mode, amSim stays synced with /api/status when mode=am; on hardware, /api/status is live.
  const freqHz = isPreview ? (am?.frequency_hz ?? 1_000_000) : (status?.frequency_hz ?? 1_000_000);
  const stepHz = isPreview ? (am?.step_hz ?? 1_000) : (status?.step_hz ?? 1_000);
  const bwHz = isPreview
    ? (am?.filter_bandwidth_hz ?? 10_000)
    : (status?.filter_bandwidth_hz ?? 10_000);
  const spanHz = status?.span_hz ?? am?.span_hz ?? 480_000;
  const sigDbfs = status?.signal_dbfs ?? -90;
  const litSegs = signalLitSegments(sigDbfs);
  const running = Boolean(status?.receiving && status?.rtl_ready);
  const soundEnabled = status?.sound_enabled ?? true;
  const recording = status?.recording ?? false;
  const volPct = volumeToPercent(status?.volume ?? 128);

  const scanSpacingHz = am?.scan_spacing_hz ?? 10_000;
  const graphicsEnabled = am ? am.graphics_enabled : true;
  const presetsHz = am?.presets_hz ?? [];
  const presetPage = am?.preset_page ?? 0;
  const presetPages = am?.preset_pages ?? 1;
  const presetsPerPage = am?.presets_per_page ?? 6;
  const pageStart = presetPage * presetsPerPage;

  const gainAvailable = am ? am.gain_available : false;
  const gainAuto = am ? am.gain_auto : true;
  const gainAutoSelecting = am ? am.gain_auto_selecting : false;
  const gainTenthDb = am ? am.gain_tenth_db : 254;
  const rtlAgcAvailable = am ? am.rtl_agc_available : true;
  const rtlAgc = am ? am.rtl_agc : true;
  const clippingPct = am ? am.clipping_percent : 0;
  const clipping = clippingPct > 0.1;

  const scanActive = am?.scan_active ?? false;
  const scanStep = am?.scan_step ?? 0;
  const scanTotal = am?.scan_total ?? 0;
  const scanFreqHz = am?.scan_frequency_hz ?? 530_000;
  const scanPct = scanTotal > 0 ? Math.min(100, Math.round((scanStep / scanTotal) * 100)) : 0;
  const scanResults = am?.scan_results ?? [];
  const scanPromptActive = Boolean(isPreview && am?.scan_prompt_active);
  const selectedScanCount = scanResults.filter((r) => r.selected).length;

  const matchedStation = isPreview ? (am?.matched_station ?? null) : null;
  const hardwareProfile: AmHardwareProfile = am?.hardware_profile ?? 'hf_tuner_v4';

  const clearHoldTimer = () => {
    if (holdTimerRef.current !== null) {
      window.clearTimeout(holdTimerRef.current);
      holdTimerRef.current = null;
    }
  };

  const handlePresetPointerDown = (slotIndex: number) => {
    if (!isPreview) return;
    holdFiredRef.current = false;
    clearHoldTimer();
    holdTimerRef.current = window.setTimeout(() => {
      holdFiredRef.current = true;
      setEditPresetIndex(slotIndex);
    }, LONG_PRESS_MS);
  };

  const handlePresetPointerUpOrLeave = () => {
    clearHoldTimer();
  };

  const handlePresetClick = (hz: number) => {
    if (holdFiredRef.current) {
      holdFiredRef.current = false;
      return;
    }
    if (!isPreview) return;
    void onPreviewAmAction('tune_hz', hz);
  };

  const handleGainModeToggle = () => {
    if (!isPreview) return;
    if (gainAvailable) {
      if (gainAuto) {
        void onPreviewAmAction('gain_tenth_db', gainTenthDb);
      } else {
        void onPreviewAmAction('gain_auto');
      }
    } else if (rtlAgcAvailable) {
      void onPreviewAmAction('rtl_agc_toggle');
    }
  };

  // Mirrors am_dashboard.cpp:266-310 draw_gain_control() (SMART/MANUAL + DIRECT Q RTL AGC)
  const renderGainControl = (compact = false) => (
    <div className="space-y-2">
      <div className="flex items-center justify-between gap-2 text-xs">
        <span className="orc-display tracking-wider text-[#29cfff]">
          {compact ? 'GAIN' : 'RF GAIN'}
        </span>
        <span className="orc-tabular text-[11px] text-[#8fa6b8]">
          {!isPreview
            ? 'Firmware API gap'
            : gainAvailable
              ? 'Preview Sim · HF Tuner'
              : 'Preview Sim · Direct Q'}
        </span>
      </div>
      <div className="flex items-center gap-2.5">
        <button
          type="button"
          disabled={!isPreview || (!gainAvailable && !rtlAgcAvailable)}
          onClick={handleGainModeToggle}
          className={`min-h-[40px] px-3 rounded border text-xs font-bold orc-tabular whitespace-nowrap transition-colors disabled:opacity-45 disabled:cursor-not-allowed ${
            gainAvailable
              ? gainAuto
                ? 'border-[#6bff42]/75 bg-[#0a2611] text-[#6bff42]'
                : 'border-[#ff9a2e]/80 bg-[#261608] text-[#ff9a2e]'
              : rtlAgc
                ? 'border-[#6bff42]/75 bg-[#0a2611] text-[#6bff42]'
                : 'border-[#8c8e8c]/60 bg-[#101418] text-[#8c8e8c]'
          }`}
        >
          {gainAvailable ? (gainAuto ? 'SMART' : 'MANUAL') : 'RTL AGC'}
        </button>

        <div className="flex-1 min-w-0">
          <div className="flex items-center justify-between text-[11px] orc-tabular mb-1">
            <span className="text-[#8c8e8c]">0.0</span>
            <span
              className={
                !gainAvailable
                  ? rtlAgc
                    ? 'text-[#6bff42] font-semibold'
                    : 'text-[#8c8e8c]'
                  : clipping
                    ? 'text-[#ff3b3b] font-semibold'
                    : gainAuto
                      ? 'text-[#6bff42] font-semibold'
                      : 'text-white font-semibold'
              }
            >
              {!gainAvailable
                ? rtlAgc
                  ? 'DIRECT Q / ON'
                  : 'DIRECT Q / OFF'
                : clipping
                  ? `CLIP ${clippingPct.toFixed(2)}%`
                  : gainAuto
                    ? gainAutoSelecting
                      ? 'SMART…'
                      : `SMART ${(gainTenthDb / 10).toFixed(1)} dB`
                    : `${(gainTenthDb / 10).toFixed(1)} dB`}
            </span>
            <span className="text-[#8c8e8c]">49.6</span>
          </div>
          <input
            type="range"
            min={0}
            max={496}
            step={1}
            value={gainAvailable ? gainTenthDb : 0}
            disabled={!isPreview || !gainAvailable}
            onChange={(e) => void onPreviewAmAction('gain_tenth_db', Number(e.target.value))}
            aria-label={gainAvailable ? 'AM RF gain in tenths of dB' : 'Direct Q mode gain disabled'}
            className="w-full accent-[#6bff42] disabled:opacity-35 cursor-pointer disabled:cursor-not-allowed"
          />
        </div>
      </div>
    </div>
  );

  const editPresetHz =
    editPresetIndex !== null && editPresetIndex < presetsHz.length
      ? presetsHz[editPresetIndex]
      : null;

  return (
    <div className="flex flex-col gap-4 pb-16 sm:pb-4">
      {/* Header matching am_dashboard.cpp:223-236 (AM BROADCAST / AM RADIO) + 4-tab bar */}
      <div className="flex flex-col sm:flex-row sm:items-center sm:justify-between gap-3 pb-3 border-b border-[#29cfff]/25">
        <div>
          <div className="text-[11px] font-semibold tracking-[0.18em] text-[#29cfff] orc-display">
            AM BROADCAST
          </div>
          <h1 className="orc-display text-xl sm:text-2xl font-bold tracking-wide text-white leading-tight">
            AM RADIO
          </h1>
          <p className="text-xs sm:text-sm text-[#8fa6b8] orc-tabular">
            520 – 1710 kHz · Step {formatAmStepLabel(stepHz)} · BW {Math.round(bwHz / 1_000)} kHz ·
            Plan {Math.round(scanSpacingHz / 1_000)} kHz ·{' '}
            <span className={isPreview ? 'text-[#ff9a2e]' : 'text-[#6bff42]'}>
              {isPreview ? 'Simulated Preview' : 'Tab5 / ESP32-P4 LAN'}
            </span>
          </p>
        </div>

        {/* Desktop & Tablet 4-tab segmented bar matching am_dashboard.cpp:238-247 */}
        <div
          className="hidden sm:flex items-center gap-1 bg-[#070d14] p-1 rounded-md border border-[#29cfff]/25 overflow-x-auto"
          role="tablist"
          aria-label="AM Radio views"
        >
          {AM_TABS.map(({ id, label, icon: Icon }) => {
            const selected = tab === id;
            return (
              <button
                key={id}
                type="button"
                role="tab"
                aria-selected={selected}
                onClick={() => setTab(id)}
                className={`min-h-[38px] px-3.5 inline-flex items-center gap-1.5 rounded text-xs font-bold tracking-wider whitespace-nowrap transition-colors ${
                  selected
                    ? 'bg-[#0a2a12] text-[#6bff42] border border-[#6bff42]/75'
                    : 'text-[#8fa6b8] hover:text-white border border-transparent'
                }`}
              >
                <Icon className="w-3.5 h-3.5" />
                <span>{label}</span>
              </button>
            );
          })}
        </div>
      </div>

      {/* Hardware-mode safety notice explaining verified home_tune_to() -> RtlBand::shortwave gap */}
      {!isPreview && (
        <div className="flex items-start gap-2.5 rounded border border-[#ff9a2e]/45 bg-[#1b1206] px-3.5 py-2.5 text-xs text-[#ffd29d]">
          <AlertTriangle className="w-4 h-4 text-[#ff9a2e] shrink-0 mt-0.5" />
          <div>
            <span className="font-semibold text-white">Real Hardware Contract Guard:</span>{' '}
            Live <code className="orc-tabular">/api/status</code>,{' '}
            <code className="orc-tabular">/api/spectrum</code>,{' '}
            <code className="orc-tabular">WS /api/audio/stream</code>,{' '}
            <code className="orc-tabular">open=am</code>, volume, mute, and span are active.
            AM frequency tuning, step, filter, finder, presets, and gain are disabled on hardware
            because firmware <code className="orc-tabular">tune=</code> /{' '}
            <code className="orc-tabular">step_*</code> call{' '}
            <code className="orc-tabular">home_tune_to()</code> (<code className="orc-tabular">main.cpp:3269</code>),
            which leaves <code className="orc-tabular">RtlBand::am</code> for{' '}
            <code className="orc-tabular">RtlBand::shortwave</code>.
          </div>
        </div>
      )}

      {/* ================= TAB 1: LISTEN (am_dashboard.cpp:312-402) ================= */}
      {tab === 'listen' && (
        <div className="space-y-4">
          {/* Top 2-column hero: Frequency Card (left) + Relative Signal & Gain Card (right) */}
          <div className="grid grid-cols-1 lg:grid-cols-12 gap-4">
            {/* Frequency Hero Panel */}
            <section className="lg:col-span-7 rounded-md border border-[#29cfff]/45 bg-[#070c12] p-5 flex flex-col justify-between gap-4">
              <div className="flex items-center justify-between gap-2">
                <span className="orc-display text-xs tracking-widest text-[#29cfff]">
                  TUNED CARRIER
                </span>
                <span className="orc-tabular text-xs text-[#8fa6b8]">
                  MODE AM · SPAN {Math.round(spanHz / 1_000)} kHz
                </span>
              </div>

              <div className="flex items-baseline gap-2.5 flex-wrap">
                <span className="orc-tabular text-5xl sm:text-6xl lg:text-7xl font-bold tracking-tight text-white leading-none">
                  {formatAmKhzNumber(freqHz)}
                </span>
                <span className="orc-display text-xl sm:text-2xl font-bold text-[#29cfff]">
                  kHz
                </span>
              </div>

              <div className="flex flex-wrap items-center justify-between gap-2 pt-2 border-t border-[#29cfff]/15 text-xs orc-tabular">
                <span className="text-[#8fa6b8]">
                  STEP <strong className="text-white">{formatAmStepLabel(stepHz)}</strong> · BW{' '}
                  <strong className="text-white">{Math.round(bwHz / 1_000)} kHz</strong>
                </span>
                {isPreview ? (
                  matchedStation ? (
                    <span className="text-[#6bff42]">
                      SIM CARRIER: {matchedStation.label} ({matchedStation.format})
                    </span>
                  ) : (
                    <span className="text-[#8c8e8c]">SIM CARRIER: Noise floor (no station)</span>
                  )
                ) : (
                  <span className="text-[#8fa6b8]">Broadcast AM (no RDS metadata)</span>
                )}
              </div>
            </section>

            {/* Relative Signal 18-Segment Meter + Compact RF Gain Panel */}
            <section className="lg:col-span-5 rounded-md border border-[#29cfff]/45 bg-[#070c12] p-4 sm:p-5 flex flex-col justify-between gap-4">
              <div className="space-y-2.5">
                <div className="flex items-center justify-between gap-2">
                  <span className="orc-display text-xs tracking-widest text-[#29cfff]">
                    RELATIVE SIGNAL
                  </span>
                  <span
                    className={`orc-tabular text-xs font-semibold ${
                      running ? 'text-[#6bff42]' : 'text-[#8c8e8c]'
                    }`}
                  >
                    {running ? 'RECEIVING' : 'STOPPED'}
                  </span>
                </div>

                {/* Exact 18-segment LED bar (0..13 green #6bff42, 14..17 yellow #ffe421) */}
                <div
                  className="grid grid-cols-18 gap-1 p-2 rounded bg-[#03060a] border border-[#292829]"
                  role="meter"
                  aria-label="AM relative signal strength"
                  aria-valuemin={-90}
                  aria-valuemax={-20}
                  aria-valuenow={Math.round(sigDbfs)}
                >
                  {Array.from({ length: 18 }, (_, i) => {
                    const active = i < litSegs;
                    const colorClass = active
                      ? i >= 14
                        ? 'bg-[#ffe421] shadow-[0_0_6px_rgba(255,228,33,0.45)]'
                        : 'bg-[#6bff42] shadow-[0_0_6px_rgba(107,255,66,0.35)]'
                      : 'bg-[#1a1f26]';
                    return <div key={i} className={`h-6 rounded-[2px] ${colorClass}`} />;
                  })}
                </div>

                <div className="flex items-center justify-between text-xs orc-tabular">
                  <span className="text-white font-semibold">{sigDbfs.toFixed(1)} dBFS</span>
                  <span className="text-[#8c8e8c]">-90 .. -20 dBFS</span>
                </div>
              </div>

              <div className="pt-3 border-t border-[#29cfff]/15">{renderGainControl(true)}</div>
            </section>
          </div>

          {/* 4-button Tuning Row matching am_dashboard.cpp:365-370 */}
          <section className="grid grid-cols-2 md:grid-cols-4 gap-2.5">
            <button
              type="button"
              disabled={!isPreview}
              onClick={() => void onPreviewAmAction('step_down')}
              className="min-h-[50px] px-4 rounded-md border border-[#29cfff]/45 bg-[#0b131d] text-sm font-bold tracking-wide text-white hover:border-[#29cfff] hover:bg-[#112030] disabled:opacity-40 disabled:cursor-not-allowed transition"
            >
              TUNE -
            </button>
            <button
              type="button"
              disabled={!isPreview}
              onClick={() => void onPreviewAmAction('step_up')}
              className="min-h-[50px] px-4 rounded-md border border-[#29cfff]/45 bg-[#0b131d] text-sm font-bold tracking-wide text-white hover:border-[#29cfff] hover:bg-[#112030] disabled:opacity-40 disabled:cursor-not-allowed transition"
            >
              TUNE +
            </button>
            <button
              type="button"
              disabled={!isPreview}
              onClick={() => void onPreviewAmAction('step_cycle')}
              className="min-h-[50px] px-4 rounded-md border border-[#29cfff]/65 bg-[#0c1c28] text-sm font-bold tracking-wide text-[#29cfff] orc-tabular hover:bg-[#132a3c] disabled:opacity-40 disabled:cursor-not-allowed transition"
            >
              STEP {formatAmStepLabel(stepHz)}
            </button>
            <button
              type="button"
              disabled={!isPreview}
              onClick={() => setDirectTuneOpen(true)}
              className="min-h-[50px] px-4 inline-flex items-center justify-center gap-2 rounded-md border border-[#6bff42]/75 bg-[#0a2611] text-sm font-bold tracking-wide text-[#6bff42] hover:bg-[#10381a] disabled:opacity-40 disabled:cursor-not-allowed transition"
            >
              <Hash className="w-4 h-4" />
              <span>DIRECT TUNE</span>
            </button>
          </section>

          {/* Presets Panel matching am_dashboard.cpp:372-401 (6/page + pagination + SAVE CURRENT + long-press/edit) */}
          <section className="rounded-md border border-[#29cfff]/35 bg-[#070c12] p-4 space-y-3">
            <div className="flex flex-wrap items-center justify-between gap-2">
              <div className="flex items-center gap-3">
                <h2 className="orc-display text-xs font-bold tracking-widest text-[#29cfff]">
                  PRESETS
                </h2>
                <span className="orc-tabular text-xs text-[#8fa6b8]">
                  {presetPage + 1}/{presetPages} · {presetsHz.length} SAVED
                </span>
              </div>

              <div className="flex items-center gap-2">
                <button
                  type="button"
                  disabled={!isPreview || presetPage <= 0}
                  onClick={() => void onPreviewAmAction('preset_page_prev')}
                  aria-label="Previous preset page"
                  className="min-h-[40px] min-w-[40px] inline-flex items-center justify-center rounded border border-[#29cfff]/35 bg-[#0b131d] text-[#29cfff] hover:border-[#29cfff] disabled:opacity-35 disabled:cursor-not-allowed"
                >
                  <ChevronLeft className="w-4 h-4" />
                </button>
                <button
                  type="button"
                  disabled={!isPreview || presetPage + 1 >= presetPages}
                  onClick={() => void onPreviewAmAction('preset_page_next')}
                  aria-label="Next preset page"
                  className="min-h-[40px] min-w-[40px] inline-flex items-center justify-center rounded border border-[#29cfff]/35 bg-[#0b131d] text-[#29cfff] hover:border-[#29cfff] disabled:opacity-35 disabled:cursor-not-allowed"
                >
                  <ChevronRight className="w-4 h-4" />
                </button>
                <button
                  type="button"
                  disabled={!isPreview}
                  onClick={() => void onPreviewAmAction('save_preset')}
                  className="min-h-[40px] px-3.5 inline-flex items-center gap-1.5 rounded border border-[#6bff42]/75 bg-[#0a2611] text-xs font-bold tracking-wider text-[#6bff42] hover:bg-[#10381a] disabled:opacity-40 disabled:cursor-not-allowed transition"
                >
                  <BookmarkPlus className="w-3.5 h-3.5" />
                  <span>SAVE CURRENT</span>
                </button>
              </div>
            </div>

            <div className="grid grid-cols-2 sm:grid-cols-3 lg:grid-cols-6 gap-2.5">
              {Array.from({ length: presetsPerPage }, (_, slot) => {
                const idx = pageStart + slot;
                const presetHz = idx < presetsHz.length ? presetsHz[idx] : null;
                const isActive = presetHz !== null && Math.abs(presetHz - freqHz) < 500;

                if (presetHz === null) {
                  return (
                    <div
                      key={slot}
                      className="min-h-[54px] flex items-center justify-center rounded border border-[#292829] bg-[#04070b] text-xs orc-tabular text-[#8c8e8c]"
                    >
                      EMPTY
                    </div>
                  );
                }

                return (
                  <div
                    key={slot}
                    className={`min-h-[54px] flex items-stretch rounded border transition ${
                      isActive
                        ? 'border-[#6bff42] bg-[#0a2a12]'
                        : 'border-[#29cfff]/35 bg-[#0b131d] hover:border-[#29cfff]'
                    }`}
                  >
                    <button
                      type="button"
                      disabled={!isPreview}
                      onPointerDown={() => handlePresetPointerDown(idx)}
                      onPointerUp={handlePresetPointerUpOrLeave}
                      onPointerLeave={handlePresetPointerUpOrLeave}
                      onPointerCancel={handlePresetPointerUpOrLeave}
                      onClick={() => handlePresetClick(presetHz)}
                      className="flex-1 px-2.5 py-2 text-left flex flex-col justify-center min-w-0 disabled:cursor-not-allowed"
                    >
                      <span
                        className={`orc-tabular text-sm font-bold truncate ${
                          isActive ? 'text-[#6bff42]' : 'text-white'
                        }`}
                      >
                        {formatAmKhzNumber(presetHz)} kHz
                      </span>
                      <span className="text-[10px] orc-tabular text-[#8fa6b8]">
                        Slot {idx + 1}
                      </span>
                    </button>
                    <button
                      type="button"
                      disabled={!isPreview}
                      onClick={() => setEditPresetIndex(idx)}
                      aria-label={`Edit preset ${formatAmKhzNumber(presetHz)} kHz`}
                      title="Edit or delete preset (or hold 0.7s)"
                      className="px-2.5 border-l border-[#29cfff]/15 text-[#8fa6b8] hover:text-[#ffe421] disabled:opacity-35"
                    >
                      <Pencil className="w-3.5 h-3.5" />
                    </button>
                  </div>
                );
              })}
            </div>

            <p className="text-[11px] text-[#8c8e8c]">
              Tap preset to tune · Hold 0.7s or click the edit icon to replace or delete (mirrors
              Tab5 long-press EDIT PRESET modal).
            </p>
          </section>
        </div>
      )}

      {/* ================= TAB 2: FINDER (am_dashboard.cpp:404-441) ================= */}
      {tab === 'finder' && (
        <section className="rounded-md border border-[#29cfff]/45 bg-[#070c12] p-4 sm:p-5 space-y-4">
          <div className="flex flex-col md:flex-row md:items-center md:justify-between gap-3 pb-3 border-b border-[#29cfff]/20">
            <div>
              <h2 className="orc-display text-sm font-bold tracking-widest text-[#29cfff]">
                AM STATION FINDER
              </h2>
              <p className="text-xs text-[#8fa6b8] mt-0.5">
                Scans the full band, ranks signals, then lets you review before saving.
              </p>
            </div>

            <div className="flex flex-wrap items-center gap-2.5">
              <button
                type="button"
                disabled={!isPreview}
                onClick={() => void onPreviewAmAction('scan_toggle')}
                className={`min-h-[44px] px-4 rounded border text-xs font-bold tracking-wider orc-tabular transition disabled:opacity-40 disabled:cursor-not-allowed ${
                  scanActive
                    ? 'border-[#ff3b3b] bg-[#2a0c0c] text-[#ff5a5a] hover:bg-[#3a1212]'
                    : 'border-[#6bff42]/80 bg-[#0a2611] text-[#6bff42] hover:bg-[#11391b]'
                }`}
              >
                {scanActive
                  ? `STOP  ${formatAmKhzNumber(scanFreqHz)} kHz  ${scanPct}%`
                  : 'SCAN BAND'}
              </button>

              <button
                type="button"
                disabled={!isPreview}
                onClick={() => void onPreviewAmAction('scan_spacing_toggle')}
                className="min-h-[44px] px-4 rounded border border-[#29cfff]/65 bg-[#0c1c28] text-xs font-bold tracking-wider orc-tabular text-[#29cfff] hover:bg-[#132a3c] disabled:opacity-40 disabled:cursor-not-allowed transition"
              >
                PLAN {Math.round(scanSpacingHz / 1_000)} kHz
              </button>
            </div>
          </div>

          {/* Live Scan Progress Bar */}
          {scanActive && (
            <div className="space-y-1.5">
              <div className="flex items-center justify-between text-xs orc-tabular">
                <span className="text-[#6bff42]">
                  Sweeping 530 – 1710 kHz ({Math.round(scanSpacingHz / 1_000)} kHz grid)…
                </span>
                <span className="text-white">
                  {formatAmKhzNumber(scanFreqHz)} kHz ({scanStep}/{scanTotal})
                </span>
              </div>
              <div className="h-2 w-full rounded bg-[#03060a] border border-[#29cfff]/30 overflow-hidden">
                <div
                  className="h-full bg-[#6bff42] transition-all duration-100"
                  style={{ width: `${scanPct}%` }}
                />
              </div>
            </div>
          )}

          {/* 2x3 Candidate Grid matching am_dashboard.cpp:414-436 */}
          <div className="grid grid-cols-1 sm:grid-cols-2 lg:grid-cols-3 gap-3">
            {Array.from({ length: 6 }, (_, i) => {
              const cand = scanResults[i];
              if (!cand) {
                return (
                  <div
                    key={i}
                    className="min-h-[64px] flex items-center justify-center rounded border border-[#292829] bg-[#04070b] text-sm orc-tabular text-[#8c8e8c]"
                  >
                    --
                  </div>
                );
              }

              const isTuned = Math.abs(cand.frequency_hz - freqHz) < 500;
              return (
                <div
                  key={cand.frequency_hz}
                  className={`min-h-[64px] flex items-stretch rounded border transition ${
                    isTuned
                      ? 'border-[#6bff42] bg-[#0a2a12]'
                      : cand.selected
                        ? 'border-[#29cfff]/65 bg-[#0b1824]'
                        : 'border-[#292829] bg-[#080d14]'
                  }`}
                >
                  {/* Checkbox toggle zone */}
                  <button
                    type="button"
                    disabled={!isPreview}
                    onClick={() => void onPreviewAmAction('scan_toggle_candidate', i)}
                    aria-label={`${cand.selected ? 'Deselect' : 'Select'} ${formatAmKhzNumber(cand.frequency_hz)} kHz`}
                    className="min-w-[52px] flex items-center justify-center border-r border-[#29cfff]/20 hover:bg-[#122436] transition"
                  >
                    <span
                      className={`w-6 h-6 rounded border flex items-center justify-center ${
                        cand.selected
                          ? 'border-[#6bff42] bg-[#0a2a12] text-[#6bff42]'
                          : 'border-[#8c8e8c] text-transparent'
                      }`}
                    >
                      <Check className="w-4 h-4" />
                    </span>
                  </button>

                  {/* Body click tunes directly to candidate (am_dashboard.cpp:745) */}
                  <button
                    type="button"
                    disabled={!isPreview}
                    onClick={() => void onPreviewAmAction('tune_hz', cand.frequency_hz)}
                    className="flex-1 px-3.5 py-2.5 text-left flex items-center justify-between gap-2 hover:bg-[#102030]/60 transition"
                  >
                    <div>
                      <div className="orc-tabular text-base font-bold text-white">
                        {formatAmKhzNumber(cand.frequency_hz)} kHz
                      </div>
                      <div className="text-[11px] text-[#8fa6b8]">
                        {isTuned ? 'Tuned now' : 'Click to tune'}
                      </div>
                    </div>
                    <span className="orc-tabular text-sm font-semibold text-[#29cfff]">
                      {cand.level_dbfs.toFixed(1)} dBFS
                    </span>
                  </button>
                </div>
              );
            })}
          </div>

          {/* Bottom DISCARD (red) + SAVE SELECTED (green) matching am_dashboard.cpp:438-441 */}
          <div className="flex flex-wrap items-center justify-between gap-3 pt-2 border-t border-[#29cfff]/15">
            <span className="text-xs orc-tabular text-[#8fa6b8]">
              {scanResults.length > 0
                ? `${selectedScanCount} of ${scanResults.length} ranked peak(s) selected · Tap station body to audition`
                : 'Press SCAN BAND to find the top 6 local-prominence stations'}
            </span>
            <div className="flex items-center gap-2.5">
              <button
                type="button"
                disabled={!isPreview || (!scanActive && scanResults.length === 0)}
                onClick={() => void onPreviewAmAction('scan_discard')}
                className="min-h-[44px] px-4 rounded border border-[#ff3b3b]/80 bg-[#230b0b] text-xs font-bold tracking-wider text-[#ff5a5a] hover:bg-[#341111] disabled:opacity-35 disabled:cursor-not-allowed transition"
              >
                DISCARD
              </button>
              <button
                type="button"
                disabled={!isPreview || selectedScanCount === 0}
                onClick={() => void onPreviewAmAction('scan_save_selected')}
                className="min-h-[44px] px-4 rounded border border-[#6bff42]/80 bg-[#0a2611] text-xs font-bold tracking-wider text-[#6bff42] hover:bg-[#11391b] disabled:opacity-35 disabled:cursor-not-allowed transition"
              >
                SAVE SELECTED
              </button>
            </div>
          </div>
        </section>
      )}

      {/* ================= TAB 3: SPECTRUM (am_dashboard.cpp:458-490, 604-641) ================= */}
      {tab === 'spectrum' && (
        <section className="rounded-md border border-[#29cfff]/45 bg-[#070c12] p-4 sm:p-5 space-y-4">
          {/* Telemetry strip matching am_dashboard.cpp:462-467 */}
          <div className="flex flex-wrap items-baseline justify-between gap-2">
            <div className="flex items-baseline gap-2">
              <span className="orc-tabular text-2xl font-bold text-white">
                {formatAmKhzNumber(freqHz)} kHz
              </span>
              <span className="text-xs orc-tabular text-[#8fa6b8]">
                {sigDbfs.toFixed(1)} dBFS
              </span>
            </div>
            <div className="orc-tabular text-xs sm:text-sm font-semibold text-[#6bff42]">
              STEP {formatAmStepLabel(stepHz)} · BW {Math.round(bwHz / 1_000)} kHz · SPAN{' '}
              {Math.round(spanHz / 1_000)} kHz
            </div>
          </div>

          {/* Spectrum + Scrolling Waterfall (CLASSIC default per waterfall_style.cpp:35, yellow ±BW lines) */}
          <SpectrumWaterfall
            binsRef={binsRef}
            frequencyHz={freqHz}
            spanHz={spanHz}
            filterBandwidthHz={bwHz}
            minTuneHz={AM_MIN_HZ}
            maxTuneHz={AM_MAX_HZ}
            defaultPalette="CLASSIC"
            accentScheme="am"
            title="AM CHANNEL SPECTRUM"
            graphicsEnabled={graphicsEnabled}
            onTuneHz={isPreview ? (hz) => void onPreviewAmAction('tune_hz', hz) : undefined}
          />

          {/* FILTER bandwidth slider (3..30 kHz, 1 kHz step — am_dashboard.cpp:469-473) */}
          <div className="rounded border border-[#29cfff]/25 bg-[#04080d] p-3.5 space-y-2">
            <div className="flex items-center justify-between gap-2 text-xs">
              <span className="orc-display tracking-widest text-[#29cfff]">FILTER BANDWIDTH</span>
              <span className="orc-tabular font-bold text-[#6bff42]">
                {Math.round(bwHz / 1_000)} kHz
                {!isPreview && <span className="text-[#8c8e8c] font-normal"> · API gap</span>}
              </span>
            </div>
            <div className="flex items-center gap-3">
              <span className="text-xs orc-tabular text-[#8c8e8c]">3 kHz</span>
              <input
                type="range"
                min={AM_MIN_FILTER_HZ}
                max={AM_MAX_FILTER_HZ}
                step={1_000}
                value={Math.max(AM_MIN_FILTER_HZ, Math.min(AM_MAX_FILTER_HZ, bwHz))}
                disabled={!isPreview}
                onChange={(e) =>
                  void onPreviewAmAction('filter_bandwidth_hz', Number(e.target.value))
                }
                aria-label="AM filter bandwidth from 3 to 30 kHz"
                className="flex-1 accent-[#6bff42] disabled:opacity-40 cursor-pointer disabled:cursor-not-allowed"
              />
              <span className="text-xs orc-tabular text-[#8c8e8c]">30 kHz</span>
            </div>
          </div>

          {/* Bottom row: SPAN -/+ (verified real firmware!) + TAP TO TUNE hint + Compact Gain */}
          <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-center pt-1">
            <div className="lg:col-span-6 flex flex-wrap items-center gap-2.5">
              <span className="orc-display text-xs font-bold tracking-widest text-[#29cfff]">
                SPAN
              </span>
              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('span_down')}
                className="min-h-[44px] min-w-[48px] px-3 rounded border border-[#29cfff]/55 bg-[#0b1622] text-base font-bold text-white hover:border-[#29cfff] hover:bg-[#112334] disabled:opacity-40 transition"
                aria-label="Decrease spectrum span"
              >
                -
              </button>
              <span className="orc-tabular text-sm font-semibold text-white min-w-[72px] text-center">
                {Math.round(spanHz / 1_000)} kHz
              </span>
              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('span_up')}
                className="min-h-[44px] min-w-[48px] px-3 rounded border border-[#29cfff]/55 bg-[#0b1622] text-base font-bold text-white hover:border-[#29cfff] hover:bg-[#112334] disabled:opacity-40 transition"
                aria-label="Increase spectrum span"
              >
                +
              </button>
              <span className="text-xs orc-tabular text-[#8fa6b8] ml-1">
                {isPreview ? 'TAP TO TUNE' : 'Live span · Tap-tune requires AM API'}
              </span>
            </div>

            <div className="lg:col-span-6">{renderGainControl(true)}</div>
          </div>
        </section>
      )}

      {/* ================= TAB 4: SETTINGS (am_dashboard.cpp:492-516) ================= */}
      {tab === 'settings' && (
        <div className="space-y-4">
          <section className="rounded-md border border-[#29cfff]/45 bg-[#070c12] p-4 sm:p-5 space-y-4">
            <div className="flex items-center justify-between gap-2 pb-2 border-b border-[#29cfff]/20">
              <h2 className="orc-display text-sm font-bold tracking-widest text-[#29cfff]">
                AM AUDIO &amp; TUNING
              </h2>
              <span className="text-xs orc-tabular text-[#8fa6b8]">
                SOUND / VOL wired to verified /api/action
              </span>
            </div>

            {/* 8-button Settings Grid matching am_dashboard.cpp:495-505 */}
            <div className="grid grid-cols-2 md:grid-cols-4 gap-2.5">
              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('sound_toggle')}
                className={`min-h-[50px] px-3 inline-flex items-center justify-center gap-2 rounded border text-xs font-bold tracking-wider transition disabled:opacity-40 ${
                  soundEnabled
                    ? 'border-[#6bff42]/75 bg-[#0a2611] text-[#6bff42]'
                    : 'border-[#8c8e8c]/50 bg-[#101418] text-[#8c8e8c]'
                }`}
              >
                {soundEnabled ? <Volume2 className="w-4 h-4" /> : <VolumeX className="w-4 h-4" />}
                <span>SOUND {soundEnabled ? 'ON' : 'OFF'}</span>
              </button>

              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('volume_down')}
                className="min-h-[50px] px-3 rounded border border-[#29cfff]/45 bg-[#0b131d] text-xs font-bold tracking-wider text-white hover:border-[#29cfff] hover:bg-[#112030] disabled:opacity-40 transition"
              >
                VOL -
              </button>

              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('volume_up')}
                className="min-h-[50px] px-3 rounded border border-[#29cfff]/45 bg-[#0b131d] text-xs font-bold tracking-wider text-white hover:border-[#29cfff] hover:bg-[#112030] disabled:opacity-40 transition"
              >
                VOL +
              </button>

              <button
                type="button"
                disabled={!isPreview}
                onClick={() => void onPreviewAmAction('step_cycle')}
                className="min-h-[50px] px-3 rounded border border-[#29cfff]/55 bg-[#0c1c28] text-xs font-bold tracking-wider text-[#29cfff] orc-tabular hover:bg-[#132a3c] disabled:opacity-40 disabled:cursor-not-allowed transition"
              >
                TUNING STEP ({formatAmStepLabel(stepHz)})
              </button>

              <button
                type="button"
                disabled={!isPreview}
                onClick={() => void onPreviewAmAction('graphics_toggle')}
                className={`min-h-[50px] px-3 rounded border text-xs font-bold tracking-wider transition disabled:opacity-40 disabled:cursor-not-allowed ${
                  graphicsEnabled
                    ? 'border-[#29cfff]/65 bg-[#0c1c28] text-[#29cfff]'
                    : 'border-[#8c8e8c]/50 bg-[#101418] text-[#8c8e8c]'
                }`}
              >
                SPECTRUM {graphicsEnabled ? 'ON' : 'OFF'}
              </button>

              <button
                type="button"
                disabled={!isPreview}
                onClick={() => void onPreviewAmAction('recording_toggle')}
                className={`min-h-[50px] px-3 inline-flex items-center justify-center gap-2 rounded border text-xs font-bold tracking-wider transition disabled:opacity-40 disabled:cursor-not-allowed ${
                  recording
                    ? 'border-[#ff3b3b] bg-[#2a0c0c] text-[#ff5a5a]'
                    : 'border-[#ff3b3b]/45 bg-[#150a0c] text-[#e8eef4] hover:border-[#ff3b3b]'
                }`}
              >
                <Circle className={`w-3.5 h-3.5 ${recording ? 'fill-[#ff3b3b] text-[#ff3b3b]' : 'text-[#ff5a5a]'}`} />
                <span>RECORD AUDIO {recording ? 'ON' : ''}</span>
              </button>

              <button
                type="button"
                onClick={() => onNavigate('settings')}
                className="min-h-[50px] px-3 inline-flex items-center justify-center gap-2 rounded border border-[#29cfff]/45 bg-[#0b131d] text-xs font-bold tracking-wider text-white hover:border-[#29cfff] hover:bg-[#112030] transition"
              >
                <Settings className="w-4 h-4 text-[#29cfff]" />
                <span>DEVICE SETTINGS</span>
              </button>

              <button
                type="button"
                onClick={() => onNavigate('home')}
                className="min-h-[50px] px-3 inline-flex items-center justify-center gap-2 rounded border border-[#6bff42]/75 bg-[#0a2611] text-xs font-bold tracking-wider text-[#6bff42] hover:bg-[#10381a] transition"
              >
                <Home className="w-4 h-4" />
                <span>HOME</span>
              </button>
            </div>

            {/* Full-width RF Gain / Direct Q RTL AGC control */}
            <div className="rounded border border-[#29cfff]/25 bg-[#04080d] p-4">
              {renderGainControl(false)}
            </div>

            {/* Summary status strip matching am_dashboard.cpp:508-515 */}
            <div className="rounded border border-[#292829] bg-[#04070b] px-3.5 py-2.5 text-xs orc-tabular text-[#e8eef4] flex flex-wrap gap-x-5 gap-y-1">
              <span>
                VOL <strong className="text-[#29cfff]">{volPct}%</strong>
              </span>
              <span>
                TUNE STEP <strong className="text-white">{formatAmStepLabel(stepHz)}</strong>
              </span>
              <span>
                BW <strong className="text-white">{Math.round(bwHz / 1_000)} kHz</strong>
              </span>
              <span>
                GRAPHICS{' '}
                <strong className={graphicsEnabled ? 'text-[#6bff42]' : 'text-[#8c8e8c]'}>
                  {graphicsEnabled ? 'ON' : 'OFF'}
                </strong>
              </span>
              <span>
                RECORD{' '}
                <strong className={recording ? 'text-[#ff5a5a]' : 'text-[#8c8e8c]'}>
                  {recording ? 'ON' : 'OFF'}
                </strong>
              </span>
            </div>
          </section>

          {/* Preview-Only Hardware Gain Profile Selector (tests both V4 tuner gain & V3 Direct Q paths) */}
          {isPreview && (
            <section className="rounded-md border border-[#ff9a2e]/35 bg-[#120e08] p-4 flex flex-col sm:flex-row sm:items-center sm:justify-between gap-3">
              <div>
                <div className="orc-display text-xs font-bold tracking-widest text-[#ff9a2e]">
                  PREVIEW SIMULATOR · RF FRONTEND PROFILE
                </div>
                <p className="text-xs text-[#d6c2a6] mt-0.5">
                  Switch between HF Tuner gain (RTL-SDR v4 / upconverter) and Direct Sampling
                  Q-branch (RTL-SDR v3 — exposes RTL AGC toggle instead of manual gain).
                </p>
              </div>
              <div className="flex items-center gap-2 shrink-0">
                <button
                  type="button"
                  onClick={() => void onPreviewAmAction('hardware_profile', 'hf_tuner_v4')}
                  className={`min-h-[40px] px-3 rounded border text-xs font-semibold transition ${
                    hardwareProfile === 'hf_tuner_v4'
                      ? 'border-[#6bff42] bg-[#0a2611] text-[#6bff42]'
                      : 'border-[#29cfff]/30 bg-[#080d14] text-[#8fa6b8] hover:text-white'
                  }`}
                >
                  HF Tuner (V4)
                </button>
                <button
                  type="button"
                  onClick={() => void onPreviewAmAction('hardware_profile', 'direct_q_v3')}
                  className={`min-h-[40px] px-3 rounded border text-xs font-semibold transition ${
                    hardwareProfile === 'direct_q_v3'
                      ? 'border-[#6bff42] bg-[#0a2611] text-[#6bff42]'
                      : 'border-[#29cfff]/30 bg-[#080d14] text-[#8fa6b8] hover:text-white'
                  }`}
                >
                  Direct Q (V3)
                </button>
              </div>
            </section>
          )}
        </div>
      )}

      {/* ================= MOBILE FIXED BOTTOM 4-TAB BAR (mirrors Tab5 bottom tabs) ================= */}
      <nav
        aria-label="AM Radio mobile navigation"
        className="sm:hidden fixed bottom-0 left-0 right-0 z-30 grid grid-cols-4 border-t border-[#29cfff]/30 bg-[#05090f]/95 backdrop-blur-md"
      >
        {AM_TABS.map(({ id, label, icon: Icon }) => {
          const selected = tab === id;
          return (
            <button
              key={id}
              type="button"
              onClick={() => setTab(id)}
              className={`min-h-[54px] flex flex-col items-center justify-center gap-0.5 text-[10px] font-bold tracking-wider transition ${
                selected
                  ? 'text-[#6bff42] bg-[#0a2a12]/70 border-t-2 border-[#6bff42]'
                  : 'text-[#8fa6b8]'
              }`}
            >
              <Icon className="w-4 h-4" />
              <span>{label}</span>
            </button>
          );
        })}
      </nav>

      {/* ================= POPUP 1: DIRECT TUNE KEYPAD (freq_keypad.cpp) ================= */}
      <AmDirectTuneModal
        open={directTuneOpen}
        currentHz={freqHz}
        onClose={() => setDirectTuneOpen(false)}
        onSubmitHz={(hz) => {
          if (isPreview) void onPreviewAmAction('tune_hz', hz);
        }}
      />

      {/* ================= POPUP 2: EDIT PRESET MODAL (am_dashboard.cpp:327-340) ================= */}
      {editPresetIndex !== null && editPresetHz !== null && (
        <div
          className="fixed inset-0 z-50 flex items-center justify-center bg-black/80 p-4"
          role="dialog"
          aria-modal="true"
          aria-label="Edit AM Preset"
        >
          <div className="w-full max-w-sm rounded-lg border-2 border-[#ff3b3b] bg-[#080d14] p-5 shadow-2xl space-y-4">
            <div className="space-y-1">
              <h2 className="orc-display text-base font-bold tracking-wider text-white">
                EDIT PRESET
              </h2>
              <div className="orc-tabular text-2xl font-bold text-[#ffe421]">
                {formatAmKhzNumber(editPresetHz)} kHz
              </div>
              <p className="text-xs text-[#8fa6b8] orc-tabular">
                Current tuned frequency: {formatAmKhzNumber(freqHz)} kHz
              </p>
            </div>

            <div className="grid grid-cols-3 gap-2">
              <button
                type="button"
                onClick={() => setEditPresetIndex(null)}
                className="min-h-[44px] rounded border border-[#29cfff]/75 bg-[#0b1924] text-xs font-bold tracking-wider text-[#29cfff] hover:bg-[#12283a]"
              >
                CANCEL
              </button>
              <button
                type="button"
                onClick={() => {
                  void onPreviewAmAction('replace_preset', editPresetIndex);
                  setEditPresetIndex(null);
                }}
                className="min-h-[44px] rounded border border-[#6bff42]/80 bg-[#0a2611] text-xs font-bold tracking-wider text-[#6bff42] hover:bg-[#11391b]"
              >
                REPLACE
              </button>
              <button
                type="button"
                onClick={() => {
                  void onPreviewAmAction('delete_preset', editPresetIndex);
                  setEditPresetIndex(null);
                }}
                className="min-h-[44px] inline-flex items-center justify-center gap-1 rounded border border-[#ff3b3b]/85 bg-[#260b0b] text-xs font-bold tracking-wider text-[#ff5a5a] hover:bg-[#381010]"
              >
                <Trash2 className="w-3.5 h-3.5" />
                <span>DELETE</span>
              </button>
            </div>
          </div>
        </div>
      )}

      {/* ================= POPUP 3: SCAN COMPLETE PROMPT (am_dashboard.cpp:443-456) ================= */}
      {scanPromptActive && (
        <div
          className="fixed inset-0 z-50 flex items-center justify-center bg-black/80 p-4"
          role="dialog"
          aria-modal="true"
          aria-label="AM Band Scan Complete"
        >
          <div className="w-full max-w-md rounded-lg border-2 border-[#6bff42] bg-[#080d14] p-5 shadow-2xl space-y-4">
            <div className="space-y-1.5">
              <h2 className="orc-display text-lg font-bold tracking-wider text-white">
                SCAN COMPLETE
              </h2>
              <div className="orc-tabular text-base font-bold text-[#29cfff]">
                {scanResults.length} strong station{scanResults.length === 1 ? '' : 's'} found
              </div>
              <p className="text-xs text-[#8fa6b8]">
                Choose what OrcSDR should do with the results.
              </p>
            </div>

            <div className="grid grid-cols-3 gap-2">
              <button
                type="button"
                onClick={() => void onPreviewAmAction('scan_discard')}
                className="min-h-[44px] rounded border border-[#ff3b3b]/85 bg-[#260b0b] text-xs font-bold tracking-wider text-[#ff5a5a] hover:bg-[#381010]"
              >
                DISCARD
              </button>
              <button
                type="button"
                onClick={() => {
                  void onPreviewAmAction('scan_prompt_review');
                  setTab('finder');
                }}
                className="min-h-[44px] rounded border border-[#29cfff]/80 bg-[#0b1924] text-xs font-bold tracking-wider text-[#29cfff] hover:bg-[#12283a]"
              >
                REVIEW
              </button>
              <button
                type="button"
                disabled={selectedScanCount === 0}
                onClick={() => void onPreviewAmAction('scan_save_selected')}
                className="min-h-[44px] rounded border border-[#6bff42]/85 bg-[#0a2611] text-xs font-bold tracking-wider text-[#6bff42] hover:bg-[#11391b] disabled:opacity-40"
              >
                SAVE TOP
              </button>
            </div>
          </div>
        </div>
      )}
    </div>
  );
};
