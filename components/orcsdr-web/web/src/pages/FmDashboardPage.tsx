import React, { useCallback, useEffect, useMemo, useState } from 'react';
import {
  Radio,
  Activity,
  Info,
  HeartPulse,
  Sliders,
  ChevronLeft,
  ChevronRight,
  ChevronsLeft,
  ChevronsRight,
  Star,
  Trash2,
  Hash,
  RefreshCw,
} from 'lucide-react';
import type {
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  PreviewState,
} from '../types/orcsdr';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';
import { StereoVuMeter } from '../components/StereoVuMeter';
import { FrequencyKeypadModal } from '../components/FrequencyKeypadModal';
import { FmDialScale } from '../components/fm/FmDialScale';
import { FmGainRail } from '../components/fm/FmGainRail';
import { FmDigitalListenSection } from '../components/fm/FmDigitalListenSection';
import { FmSpectrumAnalyzer } from '../components/fm/FmSpectrumAnalyzer';
import { FmRdsView } from '../components/fm/FmRdsView';
import { FmHealthView } from '../components/fm/FmHealthView';
import { FmSettingsView } from '../components/fm/FmSettingsView';
import type { TelemetryPoint } from '../components/fm/FmSignalSparkline';
import { volumeToPercent } from '../utils/firmwareContract';
import {
  FM_REGIONS,
  appendRdsLogEntry,
  formatBandwidthKhz,
  formatFmMhz,
  formatSpanMhz,
  loadFmLocalPrefs,
  relativeSignalPercent,
  saveFmLocalPrefs,
  signalMeterSegments,
  type FmLocalPrefs,
  type RdsLogEntry,
} from '../utils/fmBroadcast';
import {
  formatDabMhz,
  type BroadcastStandard,
} from '../utils/fmDigitalBroadcast';
import type { SpectrumStationHint } from '../utils/fmSpectrumUtils';

type FmView = 'listen' | 'spectrum' | 'station_rds' | 'rf_health' | 'settings';

interface FmDashboardPageProps {
  status: FirmwareStatus | null;
  preview: PreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewFmAction: (action: string, value?: number | string | boolean) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

const FM_TABS: Array<{
  id: FmView;
  label: string;
  shortLabel: string;
  icon: React.ComponentType<{ className?: string }>;
}> = [
  { id: 'listen', label: 'Listen', shortLabel: 'Listen', icon: Radio },
  { id: 'spectrum', label: 'Spectrum', shortLabel: 'Spectrum', icon: Activity },
  { id: 'station_rds', label: 'Station / Digital', shortLabel: 'Digital', icon: Info },
  { id: 'rf_health', label: 'RF Health', shortLabel: 'Health', icon: HeartPulse },
  { id: 'settings', label: 'Settings', shortLabel: 'Settings', icon: Sliders },
];

const BROADCAST_STANDARDS: ReadonlyArray<{
  id: BroadcastStandard;
  label: string;
  shortLabel: string;
}> = [
  { id: 'fm', label: 'FM Analog', shortLabel: 'FM' },
  { id: 'hd', label: 'HD Radio', shortLabel: 'HD' },
  { id: 'dab', label: 'DAB / DAB+', shortLabel: 'DAB+' },
];

export const FmDashboardPage: React.FC<FmDashboardPageProps> = ({
  status,
  preview,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onPreviewFmAction,
  onNavigate,
}) => {
  const [view, setView] = useState<FmView>('listen');
  const [keypadOpen, setKeypadOpen] = useState(false);
  const [localStandard, setLocalStandard] = useState<BroadcastStandard>('fm');
  const [localPrefs, setLocalPrefs] = useState<FmLocalPrefs>(() => loadFmLocalPrefs());
  const [rdsHistory, setRdsHistory] = useState<RdsLogEntry[]>([]);
  const [telemetryHistory, setTelemetryHistory] = useState<TelemetryPoint[]>([]);

  const isPreview = connectionMode === 'simulated' && preview !== null;
  const isDisconnected = connectionMode === 'disconnected';
  const fm = preview?.fm ?? null;

  const standard: BroadcastStandard =
    isPreview && fm?.broadcast_standard ? fm.broadcast_standard : localStandard;

  const handleSwitchStandard = useCallback(
    (nextStd: BroadcastStandard) => {
      setLocalStandard(nextStd);
      if (isPreview) {
        void onPreviewFmAction('set_standard', nextStd);
      }
    },
    [isPreview, onPreviewFmAction],
  );

  const freqHz = status?.frequency_hz ?? 89_700_000;
  const sigDbfs = status?.signal_dbfs ?? -90;
  const relPct = relativeSignalPercent(sigDbfs);
  const relLit = signalMeterSegments(sigDbfs, 12, -46, -4);
  const leftDb = status?.left_dbfs ?? -90;
  const rightDb = status?.right_dbfs ?? -90;
  const spanHz = status?.span_hz ?? 960_000;
  const bwHz = status?.filter_bandwidth_hz ?? 180_000;
  const stepHz = status?.step_hz ?? 100_000;
  const running = Boolean(status?.receiving && status?.rtl_ready);
  const stereo = Boolean(status?.stereo);
  const rdsCarrier = Boolean(status?.rds_carrier);
  const rdsLocked = Boolean(status?.rds_locked);
  const ps = status?.program_service?.trim() || '';
  const rt = status?.radio_text?.trim() || '';
  const pi = status?.pi_code?.trim() || '';
  const pty = fm?.program_type?.trim() || '';
  const graphicsEnabled = fm ? fm.graphics_enabled : true;

  const gainAuto = fm ? fm.gain_auto : true;
  const gainTenthDb = fm ? fm.gain_tenth_db : 280;
  const clippingPct = fm ? fm.clipping_percent : 0;
  const clipping = clippingPct > 0.1;

  const activeRegion = FM_REGIONS[localPrefs.region] ?? FM_REGIONS.us;

  const digitalOverlay: 'none' | 'hd_iboc' | 'dab_ofdm' =
    standard === 'dab'
      ? 'dab_ofdm'
      : standard === 'hd' || (isPreview && fm?.hd_radio?.available)
        ? 'hd_iboc'
        : 'none';

  const stationHints = useMemo<SpectrumStationHint[]>(() => {
    if (!isPreview || !fm) return [];
    if (standard === 'dab') {
      return fm.dab.ensembles.map((e) => ({
        frequencyHz: e.frequency_hz,
        label: `${e.block} ${e.label}`,
        tag: 'DAB+',
      }));
    }
    return fm.simulated_stations.map((s) => ({
      frequencyHz: s.frequency_hz,
      label: s.ps,
      tag: s.has_hd ? 'HD' : undefined,
    }));
  }, [isPreview, fm, standard]);

  const updateLocalPrefs = useCallback((patch: Partial<FmLocalPrefs>) => {
    setLocalPrefs((prev) => {
      const next = { ...prev, ...patch };
      saveFmLocalPrefs(next);
      return next;
    });
  }, []);

  // Record decoded RDS snapshots into bounded session history (FM / HD modes only)
  useEffect(() => {
    if (standard === 'dab' || !status || (!ps && !rt && !pi)) return;
    setRdsHistory((prev) =>
      appendRdsLogEntry(prev, {
        timestamp: status.clock || new Date().toTimeString().slice(0, 8),
        frequencyHz: status.frequency_hz,
        ps,
        rt,
        pi,
        pty,
      }),
    );
  }, [standard, status?.frequency_hz, ps, rt, pi, pty, status?.clock]);

  // Sample RF signal & DSP load into a bounded 60-point ring buffer
  useEffect(() => {
    if (!status || isDisconnected) return;
    if (typeof document !== 'undefined' && document.hidden) return;
    const signalDbfs = status.signal_dbfs;
    if (signalDbfs === null) return;  // nothing measured yet
    setTelemetryHistory((prev) => {
      const point: TelemetryPoint = {
        timeLabel: status.clock || new Date().toTimeString().slice(0, 8),
        signalDbfs,
        dspPercent: fm ? fm.dsp_percent : null,
      };
      const last = prev[prev.length - 1];
      if (last && last.timeLabel === point.timeLabel && last.signalDbfs === point.signalDbfs) {
        return prev;
      }
      return [...prev.slice(-59), point];
    });
  }, [status?.clock, status?.signal_dbfs, fm?.dsp_percent, isDisconnected]);

  // Keyboard shortcuts for ergonomic desktop tuning
  useEffect(() => {
    const onKeyDown = (e: KeyboardEvent) => {
      if (keypadOpen) return;
      const target = e.target as HTMLElement | null;
      if (
        target &&
        (target.tagName === 'INPUT' ||
          target.tagName === 'TEXTAREA' ||
          target.tagName === 'SELECT' ||
          target.isContentEditable)
      ) {
        return;
      }
      if (e.metaKey || e.ctrlKey || e.altKey) return;

      if (e.key === 'ArrowLeft' && !isDisconnected && standard !== 'dab') {
        e.preventDefault();
        if (e.shiftKey && isPreview) {
          void onPreviewFmAction('seek_down');
        } else {
          void onFirmwareAction('step_down');
        }
      } else if (e.key === 'ArrowRight' && !isDisconnected && standard !== 'dab') {
        e.preventDefault();
        if (e.shiftKey && isPreview) {
          void onPreviewFmAction('seek_up');
        } else {
          void onFirmwareAction('step_up');
        }
      } else if ((e.key === 'f' || e.key === 'F') && !isDisconnected) {
        e.preventDefault();
        setKeypadOpen(true);
      } else if (e.key >= '1' && e.key <= '5') {
        const tab = FM_TABS[Number(e.key) - 1];
        if (tab) setView(tab.id);
      }
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [keypadOpen, isDisconnected, isPreview, standard, onFirmwareAction, onPreviewFmAction]);

  const handleGainToggle = () => {
    if (!isPreview) return;
    if (gainAuto) {
      void onPreviewFmAction('gain_tenth_db', gainTenthDb);
    } else {
      void onPreviewFmAction('gain_auto');
    }
  };

  const handleTuneHz = (hz: number) => {
    if (isDisconnected) return;
    void onFirmwareAction(`tune=${hz}`);
  };

  const presetsHz = fm?.presets_hz ?? [];
  const activePresetNumber =
    presetsHz.findIndex((pHz) => Math.abs(pHz - freqHz) < 10_000) + 1;
  const activeDabEns = fm?.dab.ensembles.find((e) => e.block === fm.dab.active_block) ?? null;

  return (
    <div className="flex flex-col gap-4 pb-16 sm:pb-4">
      {/* Top Broadcast Console Header + Broadcast Standard Switcher + 5-View Tab Bar */}
      <div className="flex flex-col gap-3 pb-3 border-b border-[#00bfff]/45">
        <div className="flex flex-col xl:flex-row xl:items-center xl:justify-between gap-3">
          <div className="min-w-0">
            <div className="flex flex-wrap items-baseline gap-x-3 gap-y-1">
              <h1 className="orc-pixel text-lg sm:text-xl font-bold tracking-wider text-white">
                FM BROADCAST
              </h1>
              <span className="text-xs orc-tabular text-[#8fa6b8]">
                {standard === 'dab'
                  ? 'VHF Band III (174.9 – 239.2 MHz · DAB+)'
                  : `${activeRegion.shortLabel} (${formatFmMhz(activeRegion.minHz)}–${formatFmMhz(activeRegion.maxHz)} MHz)`}
              </span>
            </div>
            <p className="mt-0.5 text-xs orc-tabular text-[#8fa6b8] flex flex-wrap items-center gap-x-2 gap-y-0.5">
              <span>
                {standard === 'dab'
                  ? `Block ${fm?.dab.active_block ?? '11D'} · 1.536 MHz OFDM`
                  : `Step ${(stepHz / 1000).toFixed(0)} kHz · Filter ${formatBandwidthKhz(bwHz)}`}
              </span>
              <span aria-hidden="true">·</span>
              <span>Span {formatSpanMhz(spanHz)}</span>
              <span aria-hidden="true">·</span>
              <span className={isPreview ? 'text-[#ff9a2e]' : 'text-[#6bff00]'}>
                {isPreview ? 'Simulated Preview' : 'Tab5 / ESP32-P4 LAN'}
              </span>
            </p>
          </div>

          <div className="flex flex-wrap items-center gap-2.5 shrink-0">
            {/* 3-Mode Broadcast Standard Switcher (FM Analog | HD Radio | DAB / DAB+) */}
            <div
              className="flex items-center gap-1 bg-black p-1 rounded-[8px] border border-[#00bfff]/55"
              role="radiogroup"
              aria-label="Broadcast standard"
            >
              {BROADCAST_STANDARDS.map((item) => {
                const selected = standard === item.id;
                const activeClasses =
                  item.id === 'hd'
                    ? 'bg-[#2b1a04] text-[#ffbe6b] border-[#ff9a2e]'
                    : item.id === 'dab'
                      ? 'bg-[#082c3d] text-[#00d4ff] border-[#00bfff]'
                      : 'bg-[#0b4416] text-[#6bff00] border-[#5eff1a]';
                return (
                  <button
                    key={item.id}
                    type="button"
                    role="radio"
                    aria-checked={selected}
                    onClick={() => handleSwitchStandard(item.id)}
                    className={`min-h-[36px] px-2.5 sm:px-3 rounded-[6px] border text-xs orc-display font-semibold uppercase tracking-wider whitespace-nowrap transition-colors ${
                      selected
                        ? activeClasses
                        : 'border-transparent text-[#b8cbd9] hover:text-white hover:border-[#00bfff]/40'
                    }`}
                  >
                    <span className="hidden sm:inline">{item.label}</span>
                    <span className="sm:hidden">{item.shortLabel}</span>
                  </button>
                );
              })}
            </div>

            {/* Desktop & Tablet 5-view firmware tab bar */}
            <div
              className="hidden sm:flex items-center gap-1 bg-black p-1 rounded-[8px] border border-[#00bfff]/55 overflow-x-auto"
              role="tablist"
              aria-label="FM Broadcast views"
            >
              {FM_TABS.map(({ id, label, icon: Icon }) => {
                const selected = view === id;
                return (
                  <button
                    key={id}
                    type="button"
                    role="tab"
                    aria-selected={selected}
                    onClick={() => setView(id)}
                    className={`min-h-[36px] px-3 inline-flex items-center gap-1.5 rounded-[6px] text-xs orc-display font-semibold uppercase tracking-wider whitespace-nowrap shrink-0 transition-colors ${
                      selected
                        ? 'bg-[#0b4416] text-[#00d4ff] border border-[#5eff1a]'
                        : 'text-[#d4e1ec] hover:text-white border border-transparent hover:border-[#00bfff]/40'
                    }`}
                  >
                    <Icon
                      className={`w-3.5 h-3.5 shrink-0 ${
                        selected ? 'text-[#6bff00]' : 'text-[#8fa6b8]'
                      }`}
                    />
                    <span>{label}</span>
                  </button>
                );
              })}
            </div>
          </div>
        </div>
      </div>

      {/* ================= VIEW 1: LISTEN (BROADCAST TUNER DECK) ================= */}
      {view === 'listen' && (
        <div className="space-y-4">
          {standard === 'dab' ? (
            <>
              {/* DAB / DAB+ Band III Hero Ensemble & Service Deck */}
              <FmDigitalListenSection
                standard="dab"
                status={status}
                fm={fm}
                isPreview={isPreview}
                isDisconnected={isDisconnected}
                onPreviewFmAction={onPreviewFmAction}
                onSwitchStandard={handleSwitchStandard}
              />

              {/* Compact RF Signal + Gain & Stereo VU Telemetry Strip for DAB+ */}
              <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-stretch">
                <section className="lg:col-span-6 orc-panel rounded-lg p-4 flex flex-col justify-between gap-3">
                  <div className="space-y-2">
                    <div className="flex items-center justify-between gap-2 text-xs">
                      <span className="orc-display font-semibold tracking-wider text-[#29c7ff]">
                        BAND III RF LEVEL
                      </span>
                      <span className="orc-tabular font-semibold text-[#6bff00]">
                        {relPct}% · {sigDbfs.toFixed(1)} dBFS
                      </span>
                    </div>
                    <div
                      className="grid grid-cols-12 gap-1"
                      role="meter"
                      aria-label="Relative DAB+ RF signal level"
                      aria-valuemin={0}
                      aria-valuemax={100}
                      aria-valuenow={relPct}
                    >
                      {Array.from({ length: 12 }).map((_, i) => (
                        <div
                          key={i}
                          className={`h-4 rounded-[2px] ${
                            i < relLit
                              ? i >= 10
                                ? 'bg-[#ff3b3b]'
                                : i >= 8
                                  ? 'bg-[#ffd824]'
                                  : 'bg-[#29c7ff]'
                              : 'bg-[#142231]'
                          }`}
                        />
                      ))}
                    </div>
                  </div>
                  <div className="pt-2 border-t border-[#00bfff]/45">
                    <FmGainRail
                      gainAuto={gainAuto}
                      gainAutoSelecting={fm?.gain_auto_selecting}
                      gainTenthDb={gainTenthDb}
                      gainStepsTenthDb={fm?.gain_steps_tenth_db}
                      clippingPercent={clippingPct}
                      isPreview={isPreview}
                      compact
                      onToggleSmart={handleGainToggle}
                      onSetGainTenthDb={(val) => void onPreviewFmAction('gain_tenth_db', val)}
                    />
                  </div>
                </section>

                <section className="lg:col-span-6 orc-panel rounded-lg p-4 flex flex-col justify-between gap-3">
                  <div className="flex items-center justify-between gap-2 text-xs">
                    <h2 className="orc-display font-semibold tracking-wider text-[#29c7ff]">
                      DAB+ STEREO AUDIO OUTPUT
                    </h2>
                    <span className="orc-tabular text-[#8fa6b8]">
                      {status?.sound_enabled
                        ? `VOL ${volumeToPercent(status.volume)}%`
                        : 'MUTED'}
                    </span>
                  </div>
                  <StereoVuMeter
                    leftDb={leftDb}
                    rightDb={rightDb}
                    muted={status?.sound_enabled === false}
                  />
                </section>
              </div>
            </>
          ) : (
            <>
              {/* FM Analog & HD Radio 3-Column Broadcast Console */}
              <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-stretch">
                {/* Center Hero Broadcast Tuner */}
                <section className="lg:col-span-6 lg:order-2 orc-panel rounded-lg p-5 flex flex-col justify-between gap-5">
                  <div className="flex flex-wrap items-center justify-between gap-2 text-xs orc-tabular">
                    <div className="flex items-center gap-2">
                      <span className={running ? 'text-[#6bff00] font-semibold' : 'text-[#ff9a2e] font-semibold'}>
                        {running ? 'RUNNING' : 'STOPPED'}
                      </span>
                      <span className="text-[#4a6275]" aria-hidden="true">·</span>
                      <span className={stereo ? 'text-[#29c7ff] font-semibold' : 'text-[#8fa6b8]'}>
                        {stereo ? 'STEREO' : 'MONO'}
                      </span>
                      <span className="text-[#4a6275]" aria-hidden="true">·</span>
                      <span className={rdsLocked ? 'text-[#6bff00]' : rdsCarrier ? 'text-[#ffbe6b]' : 'text-[#7c96aa]'}>
                        {rdsLocked ? 'RDS LOCK' : rdsCarrier ? 'RDS CARRIER' : 'NO RDS'}
                      </span>
                      {isPreview && fm?.hd_radio?.available && (
                        <>
                          <span className="text-[#4a6275]" aria-hidden="true">·</span>
                          <span className="text-[#ffbe6b] font-semibold">
                            HD{fm.hd_radio.active_subchannel}
                          </span>
                        </>
                      )}
                    </div>
                    <div className="text-[#7c96aa]">
                      {activePresetNumber > 0
                        ? `MEM ${String(activePresetNumber).padStart(2, '0')}`
                        : 'VFO FREE'}
                      {pi ? ` · PI ${pi}` : ''}
                    </div>
                  </div>

                  {/* Hero Frequency Readout & RDS Station Block */}
                  <div className="text-center py-1">
                    <button
                      type="button"
                      disabled={isDisconnected}
                      onClick={() => setKeypadOpen(true)}
                      className="group inline-flex items-baseline gap-2.5 rounded-[8px] px-4 py-1.5 hover:bg-[#07240d] border border-transparent hover:border-[#5eff1a]/60 transition-colors disabled:opacity-50"
                      title="Click or press F to enter FM frequency directly"
                    >
                      <span className="orc-pixel text-4xl sm:text-5xl xl:text-6xl font-bold orc-tabular tracking-tight text-white group-hover:text-[#6bff00] transition-colors">
                        {formatFmMhz(freqHz)}
                      </span>
                      <span className="orc-pixel text-lg sm:text-xl font-bold orc-tabular text-[#6bff00]">
                        MHz
                      </span>
                    </button>

                    <div className="mt-2.5 flex flex-wrap items-center justify-center gap-x-2.5 gap-y-0.5">
                      <span className="orc-display text-lg sm:text-xl font-bold tracking-wider text-white">
                        {ps || 'No RDS Station ID'}
                      </span>
                      {pty && (
                        <span className="text-xs orc-tabular text-[#00d4ff]">· {pty}</span>
                      )}
                    </div>

                    <p className="mt-1 text-xs sm:text-sm text-[#9eb7c9] min-h-[2.5rem] max-w-lg mx-auto leading-relaxed">
                      {rt || 'RDS text unavailable — waiting for station RadioText'}
                    </p>
                  </div>

                  {/* Interactive FM Slide-Rule Broadcast Dial */}
                  <FmDialScale
                    frequencyHz={freqHz}
                    stepHz={stepHz}
                    spanHz={spanHz}
                    region={activeRegion}
                    presetsHz={presetsHz}
                    simulatedStations={isPreview ? fm?.simulated_stations : undefined}
                    showMarkers={localPrefs.showDialMarkers}
                    disabled={isDisconnected}
                    onTuneHz={handleTuneHz}
                  />

                  {/* 5-Key FM Tuner Transport Bar (Tab5 Firmware Hardware Deck) */}
                  <div className="grid grid-cols-2 sm:grid-cols-5 gap-2">
                    <button
                      type="button"
                      disabled={!isPreview}
                      onClick={() => void onPreviewFmAction('seek_down')}
                      className="min-h-[48px] px-2 flex flex-col items-center justify-center rounded-[8px] border border-[#00bfff]/55 bg-black text-xs orc-display font-semibold text-white hover:border-[#00d4ff] hover:bg-[#051822] whitespace-nowrap disabled:opacity-40 disabled:cursor-not-allowed"
                      title="Seek previous active carrier (Preview Sim · Shift+Left)"
                    >
                      <span className="inline-flex items-center gap-1">
                        <ChevronsLeft className="w-3.5 h-3.5" />
                        SEEK −
                      </span>
                      <span className="text-[10px] font-normal text-[#ff9a2e]">Preview</span>
                    </button>

                    <button
                      type="button"
                      disabled={isDisconnected}
                      onClick={() => void onFirmwareAction('step_down')}
                      className="min-h-[48px] px-2 flex flex-col items-center justify-center rounded-[8px] border border-[#00bfff]/65 bg-black text-xs orc-display font-semibold text-white hover:border-[#00d4ff] hover:bg-[#051822] whitespace-nowrap disabled:opacity-40 disabled:cursor-not-allowed"
                      title="Step frequency down (Left arrow)"
                    >
                      <span className="inline-flex items-center gap-1">
                        <ChevronLeft className="w-3.5 h-3.5" />
                        STEP −
                      </span>
                      <span className="text-[10px] font-normal orc-tabular text-[#6bff00]">
                        −{(stepHz / 1000).toFixed(0)}k
                      </span>
                    </button>

                    <button
                      type="button"
                      disabled={isDisconnected}
                      onClick={() => setKeypadOpen(true)}
                      className="col-span-2 sm:col-span-1 min-h-[48px] px-2 flex flex-col items-center justify-center rounded-[8px] border border-[#5eff1a] bg-[#0b4416] text-xs orc-display font-semibold text-[#00d4ff] hover:bg-[#105c1e] whitespace-nowrap disabled:opacity-40 disabled:cursor-not-allowed"
                      title="Direct frequency keypad (Shortcut: F)"
                    >
                      <span className="inline-flex items-center gap-1">
                        <Hash className="w-3.5 h-3.5 text-[#6bff00]" />
                        TUNE
                      </span>
                      <span className="text-[10px] font-normal text-[#c8f7b0]">Keypad</span>
                    </button>

                    <button
                      type="button"
                      disabled={isDisconnected}
                      onClick={() => void onFirmwareAction('step_up')}
                      className="min-h-[48px] px-2 flex flex-col items-center justify-center rounded-[8px] border border-[#00bfff]/65 bg-black text-xs orc-display font-semibold text-white hover:border-[#00d4ff] hover:bg-[#051822] whitespace-nowrap disabled:opacity-40 disabled:cursor-not-allowed"
                      title="Step frequency up (Right arrow)"
                    >
                      <span className="inline-flex items-center gap-1">
                        STEP +
                        <ChevronRight className="w-3.5 h-3.5" />
                      </span>
                      <span className="text-[10px] font-normal orc-tabular text-[#6bff00]">
                        +{(stepHz / 1000).toFixed(0)}k
                      </span>
                    </button>

                    <button
                      type="button"
                      disabled={!isPreview}
                      onClick={() => void onPreviewFmAction('seek_up')}
                      className="min-h-[48px] px-2 flex flex-col items-center justify-center rounded-[8px] border border-[#00bfff]/55 bg-black text-xs orc-display font-semibold text-white hover:border-[#00d4ff] hover:bg-[#051822] whitespace-nowrap disabled:opacity-40 disabled:cursor-not-allowed"
                      title="Seek next active carrier (Preview Sim · Shift+Right)"
                    >
                      <span className="inline-flex items-center gap-1">
                        SEEK +
                        <ChevronsRight className="w-3.5 h-3.5" />
                      </span>
                      <span className="text-[10px] font-normal text-[#ff9a2e]">Preview</span>
                    </button>
                  </div>
                </section>

                {/* Left Column: Preset Memory Bank + Relative RF Signal & Gain */}
                <div className="lg:col-span-3 lg:order-1 flex flex-col gap-4">
                  <section className="orc-panel rounded-lg p-4 flex flex-col gap-3">
                    <div className="flex items-center justify-between gap-2">
                      <div className="min-w-0">
                        <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
                          PRESET MEMORY
                        </h2>
                        <p className="text-[11px] text-[#7c96aa] orc-tabular">
                          {isPreview ? `${presetsHz.length}/10 · Sim` : 'FM.cfg not in API'}
                        </p>
                      </div>
                      <div className="flex items-center gap-1.5 shrink-0">
                        <button
                          type="button"
                          disabled={!isPreview || Boolean(fm?.preset_scanning)}
                          onClick={() => void onPreviewFmAction('scan_presets')}
                          className="min-h-[34px] min-w-[34px] inline-flex items-center justify-center rounded-[6px] border border-[#00bfff]/55 bg-black text-[#a8c5d9] hover:text-white hover:border-[#00d4ff] disabled:opacity-40"
                          aria-label="Scan and rebuild FM presets"
                          title="Scan and rebuild FM presets"
                        >
                          <RefreshCw
                            className={`w-3.5 h-3.5 ${fm?.preset_scanning ? 'animate-spin text-[#ffd824]' : ''}`}
                          />
                        </button>
                        <button
                          type="button"
                          disabled={!isPreview}
                          onClick={() => void onPreviewFmAction('save_preset')}
                          className="min-h-[34px] px-2.5 inline-flex items-center gap-1 rounded-[6px] border border-[#5eff1a] bg-[#0b4416] text-xs font-semibold text-[#6bff00] hover:bg-[#105c1e] whitespace-nowrap disabled:opacity-40"
                          title="Save current frequency to preset memory"
                        >
                          <Star className="w-3.5 h-3.5" />
                          <span>Save</span>
                        </button>
                      </div>
                    </div>

                    {presetsHz.length > 0 ? (
                      <div className="grid grid-cols-2 gap-1.5">
                        {presetsHz.map((pHz, idx) => {
                          const active = Math.abs(pHz - freqHz) < 10_000;
                          const stationMeta = fm?.simulated_stations.find(
                            (s) => Math.abs(s.frequency_hz - pHz) < 15_000,
                          );
                          return (
                            <div
                              key={pHz}
                              className={`flex items-center rounded-[6px] border transition-colors ${
                                active
                                  ? 'border-[#5eff1a] bg-[#0b4416]'
                                  : 'border-[#00bfff]/45 bg-black'
                              }`}
                            >
                              <button
                                type="button"
                                disabled={isDisconnected}
                                onClick={() => handleTuneHz(pHz)}
                                className="flex-1 min-h-[40px] px-2 py-1 text-left min-w-0"
                              >
                                <div className="flex items-center justify-between gap-1 text-xs orc-tabular">
                                  <span className="text-[10px] text-[#7c96aa]">
                                    {String(idx + 1).padStart(2, '0')}
                                  </span>
                                  <span
                                    className={
                                      active ? 'text-[#6bff00] font-semibold' : 'text-white font-medium'
                                    }
                                  >
                                    {formatFmMhz(pHz)}
                                  </span>
                                </div>
                                <div className="text-[10px] text-[#8fa6b8] truncate">
                                  {stationMeta?.ps || 'FM Memory'}
                                </div>
                              </button>
                              <button
                                type="button"
                                onClick={() => void onPreviewFmAction('delete_preset', pHz)}
                                className="min-h-[40px] px-1.5 text-[#6d8699] hover:text-[#ff8a8a] shrink-0"
                                aria-label={`Remove preset ${formatFmMhz(pHz)} MHz`}
                              >
                                <Trash2 className="w-3 h-3" />
                              </button>
                            </div>
                          );
                        })}
                      </div>
                    ) : (
                      <p className="text-xs text-[#7c96aa] py-2">
                        No presets loaded. Click Save or Scan to populate FM memory slots.
                      </p>
                    )}
                  </section>

                  <section className="orc-panel rounded-lg p-4 flex flex-col justify-between gap-4 flex-1">
                    <div className="space-y-2">
                      <div className="flex items-center justify-between gap-2 text-xs">
                        <span className="orc-display font-semibold tracking-wider text-[#29c7ff]">
                          RF SIGNAL
                        </span>
                        <span className="orc-tabular font-semibold text-[#6bff00]">
                          {relPct}% · {sigDbfs.toFixed(1)} dBFS
                        </span>
                      </div>
                      <div
                        className="grid grid-cols-12 gap-1"
                        role="meter"
                        aria-label="Relative FM RF signal level"
                        aria-valuemin={0}
                        aria-valuemax={100}
                        aria-valuenow={relPct}
                      >
                        {Array.from({ length: 12 }).map((_, i) => (
                          <div
                            key={i}
                            className={`h-5 rounded-[2px] ${
                              i < relLit
                                ? i >= 10
                                  ? 'bg-[#ff3b3b]'
                                  : i >= 8
                                    ? 'bg-[#ffd824]'
                                    : 'bg-[#6bff00]'
                                : 'bg-[#142231]'
                            }`}
                          />
                        ))}
                      </div>
                    </div>

                    <div className="pt-3 border-t border-[#00bfff]/45">
                      <FmGainRail
                        gainAuto={gainAuto}
                        gainAutoSelecting={fm?.gain_auto_selecting}
                        gainTenthDb={gainTenthDb}
                        gainStepsTenthDb={fm?.gain_steps_tenth_db}
                        clippingPercent={clippingPct}
                        isPreview={isPreview}
                        compact
                        onToggleSmart={handleGainToggle}
                        onSetGainTenthDb={(val) => void onPreviewFmAction('gain_tenth_db', val)}
                      />
                    </div>
                  </section>
                </div>

                {/* Right Column: Stereo VU + Quick Dial Stations (with HD indicator) */}
                <div className="lg:col-span-3 lg:order-3 flex flex-col gap-4">
                  <section className="orc-panel rounded-lg p-4 flex flex-col gap-3">
                    <div className="flex items-center justify-between gap-2 text-xs">
                      <h2 className="orc-display font-semibold tracking-wider text-[#29c7ff]">
                        STEREO VU
                      </h2>
                      <span className="orc-tabular text-[#8fa6b8]">
                        {status?.sound_enabled
                          ? `VOL ${volumeToPercent(status.volume)}%`
                          : 'MUTED'}
                      </span>
                    </div>
                    <StereoVuMeter
                      leftDb={leftDb}
                      rightDb={rightDb}
                      muted={status?.sound_enabled === false}
                    />
                  </section>

                  {isPreview && fm && fm.simulated_stations.length > 0 ? (
                    <section className="orc-panel rounded-lg p-4 flex flex-col gap-2.5 flex-1">
                      <div className="flex items-center justify-between gap-2 text-xs">
                        <h2 className="orc-display font-semibold tracking-wider text-[#ff9a2e]">
                          SIMULATED DIAL
                        </h2>
                        <span className="text-[11px] text-[#7c96aa]">FM &amp; HD carriers</span>
                      </div>
                      <div className="grid grid-cols-2 gap-1.5">
                        {fm.simulated_stations.map((st) => {
                          const active = Math.abs(st.frequency_hz - freqHz) < 15_000;
                          return (
                            <button
                              key={st.frequency_hz}
                              type="button"
                              onClick={() => handleTuneHz(st.frequency_hz)}
                              className={`min-h-[42px] px-2.5 py-1 rounded-[6px] border text-left transition-colors ${
                                active
                                  ? 'border-[#5eff1a] bg-[#0b4416]'
                                  : 'border-[#00bfff]/45 bg-black hover:border-[#00d4ff]'
                              }`}
                            >
                              <div className="flex items-center justify-between gap-1 text-xs">
                                <span
                                  className={`orc-tabular font-semibold ${
                                    active ? 'text-[#6bff00]' : 'text-white'
                                  }`}
                                >
                                  {formatFmMhz(st.frequency_hz)}
                                </span>
                                <span className="text-[11px] font-medium text-[#a6bccd] truncate">
                                  {st.ps}
                                </span>
                              </div>
                              <div className="flex items-center justify-between gap-1 text-[10px] text-[#7c96aa]">
                                <span className="truncate">{st.pty}</span>
                                {st.has_hd && (
                                  <span className="orc-tabular font-bold text-[#ffbe6b] shrink-0">
                                    HD{st.hd_count ?? ''}
                                  </span>
                                )}
                              </div>
                            </button>
                          );
                        })}
                      </div>
                    </section>
                  ) : (
                    <section className="orc-panel rounded-lg p-4 flex flex-col justify-between gap-2 flex-1">
                      <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
                        IF &amp; BANDPASS
                      </h2>
                      <dl className="space-y-1.5 text-xs orc-tabular">
                        <div className="flex justify-between">
                          <dt className="text-[#7c96aa]">Filter BW</dt>
                          <dd className="text-white">{formatBandwidthKhz(bwHz)}</dd>
                        </div>
                        <div className="flex justify-between">
                          <dt className="text-[#7c96aa]">Step Size</dt>
                          <dd className="text-white">{(stepHz / 1000).toFixed(0)} kHz</dd>
                        </div>
                        <div className="flex justify-between">
                          <dt className="text-[#7c96aa]">RF Span</dt>
                          <dd className="text-white">{formatSpanMhz(spanHz)}</dd>
                        </div>
                      </dl>
                    </section>
                  )}
                </div>
              </div>

              {/* HD Radio Quick-Switch Strip (FM mode) OR Expanded HD1–HD3 Multicast Deck (HD mode) */}
              <FmDigitalListenSection
                standard={standard}
                status={status}
                fm={fm}
                isPreview={isPreview}
                isDisconnected={isDisconnected}
                onPreviewFmAction={onPreviewFmAction}
                onSwitchStandard={handleSwitchStandard}
              />
            </>
          )}

          {/* Wide-Screen Live Spectrum Peek */}
          {localPrefs.showListenScope && (
            <section className="orc-panel rounded-lg p-4">
              <SpectrumWaterfall
                binsRef={binsRef}
                frequencyHz={freqHz}
                spanHz={spanHz}
                filterBandwidthHz={bwHz}
                minTuneHz={standard === 'dab' ? 174_000_000 : 76_000_000}
                maxTuneHz={standard === 'dab' ? 240_000_000 : 108_000_000}
                defaultPalette={localPrefs.defaultPalette}
                paletteOverride={localPrefs.defaultPalette}
                speedOverride={localPrefs.defaultSpeed}
                contrastLevel={localPrefs.contrastLevel}
                graphicsEnabled={graphicsEnabled}
                digitalOverlay={digitalOverlay}
                showControls={false}
                compact
                onTuneHz={handleTuneHz}
              />
            </section>
          )}
        </div>
      )}

      {/* ================= VIEW 2: SPECTRUM (MULTI-VIEW RF ANALYZER) ================= */}
      {view === 'spectrum' && (
        <div className="space-y-4">
          <div className="orc-panel rounded-lg p-4 sm:p-5 space-y-4">
            {/* Top Instrument Strip */}
            <div className="grid grid-cols-1 md:grid-cols-12 gap-4 items-center pb-3 border-b border-[#00bfff]/35">
              {/* Center Frequency */}
              <div className="md:col-span-4">
                <div className="text-[11px] orc-display tracking-wider text-[#00d4ff]">
                  {standard === 'dab' ? 'BAND III ENSEMBLE CENTER' : 'CENTER FREQUENCY'}
                </div>
                <div className="flex items-baseline gap-2.5 flex-wrap">
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => setKeypadOpen(true)}
                    className="orc-pixel text-2xl sm:text-3xl font-bold orc-tabular text-white hover:text-[#6bff00] transition-colors disabled:opacity-50"
                  >
                    {standard === 'dab' ? formatDabMhz(freqHz) : formatFmMhz(freqHz)}{' '}
                    <span className="text-base text-[#6bff00]">MHz</span>
                  </button>
                  <span className="orc-display text-sm font-semibold text-[#a6bccd]">
                    {standard === 'dab'
                      ? `${fm?.dab.active_block ?? '11D'} ${activeDabEns?.label ?? ''}`
                      : ps || ''}
                  </span>
                </div>
              </div>

              {/* Interactive Inline DSP Filter BW Stepper */}
              <div className="md:col-span-4 space-y-1">
                <div className="flex items-center justify-between gap-2 text-[11px]">
                  <span className="orc-display tracking-wider text-[#00d4ff]">
                    {standard === 'dab' ? 'OFDM CHANNEL MASK' : 'DSP FILTER BW'}
                  </span>
                  <span className="orc-tabular text-[#8fa6b8]">
                    {standard === 'dab'
                      ? fm?.dab.sync_locked
                        ? 'DAB+ LOCK'
                        : 'SEARCHING'
                      : `${stereo ? 'STEREO' : 'MONO'} · ${rdsLocked ? 'RDS' : rdsCarrier ? 'RDS…' : 'NO RDS'}`}{' '}
                    ·{' '}
                    <span className={clipping ? 'text-[#ff3b3b] font-semibold' : ''}>
                      {clipping ? 'IQ CLIP' : `${sigDbfs.toFixed(1)} dBFS`}
                    </span>
                  </span>
                </div>
                {standard === 'dab' ? (
                  <div className="min-h-[38px] flex items-center justify-between rounded-[6px] border border-[#00bfff]/60 bg-black px-3 text-xs orc-tabular">
                    <span className="font-bold text-[#00d4ff]">1536 kHz (Mode I)</span>
                    <span className="text-[#8fa6b8]">
                      {activeDabEns ? `SNR ${activeDabEns.snr_db.toFixed(1)} dB` : 'No Lock'}
                    </span>
                  </div>
                ) : (
                  <div className="flex items-center gap-2">
                    <button
                      type="button"
                      disabled={!isPreview}
                      onClick={() => void onPreviewFmAction('filter_down')}
                      className="min-h-[38px] min-w-[40px] rounded-[6px] border border-[#00bfff]/60 bg-black text-sm font-bold text-white hover:border-[#00d4ff] disabled:opacity-40"
                      aria-label="Narrow DSP filter bandwidth"
                    >
                      −
                    </button>
                    <div className="flex-1 text-center text-xl font-bold orc-tabular text-[#6bff00]">
                      {formatBandwidthKhz(bwHz)}
                    </div>
                    <button
                      type="button"
                      disabled={!isPreview}
                      onClick={() => void onPreviewFmAction('filter_up')}
                      className="min-h-[38px] min-w-[40px] rounded-[6px] border border-[#00bfff]/60 bg-black text-sm font-bold text-white hover:border-[#00d4ff] disabled:opacity-40"
                      aria-label="Widen DSP filter bandwidth"
                    >
                      +
                    </button>
                  </div>
                )}
              </div>

              {/* Compact Stereo VU */}
              <div className="md:col-span-4">
                <StereoVuMeter
                  leftDb={leftDb}
                  rightDb={rightDb}
                  muted={status?.sound_enabled === false}
                  compact
                />
              </div>
            </div>

            {/* Upgraded Multi-View Spectrum Analyzer (Split, Phosphor DPO, 3D RF Ridge, LED Bars, Channel Zoom) */}
            <FmSpectrumAnalyzer
              binsRef={binsRef}
              frequencyHz={freqHz}
              spanHz={spanHz}
              filterBandwidthHz={bwHz}
              minTuneHz={standard === 'dab' ? 174_000_000 : 76_000_000}
              maxTuneHz={standard === 'dab' ? 240_000_000 : 108_000_000}
              graphicsEnabled={graphicsEnabled}
              palette={localPrefs.defaultPalette}
              speed={localPrefs.defaultSpeed}
              contrastLevel={localPrefs.contrastLevel}
              viewMode={localPrefs.spectrumViewMode}
              showPeakHold={localPrefs.showPeakHold}
              showAverageTrace={localPrefs.showAverageTrace}
              showCarrierLabels={localPrefs.showCarrierLabels}
              digitalOverlay={digitalOverlay}
              stationHints={stationHints}
              disabled={isDisconnected}
              onTuneHz={handleTuneHz}
              onChangeViewMode={(mode) => updateLocalPrefs({ spectrumViewMode: mode })}
              onChangePalette={(pal) => updateLocalPrefs({ defaultPalette: pal })}
              onChangeSpeed={(spd) => updateLocalPrefs({ defaultSpeed: spd })}
              onTogglePeakHold={() => updateLocalPrefs({ showPeakHold: !localPrefs.showPeakHold })}
              onToggleAverageTrace={() =>
                updateLocalPrefs({ showAverageTrace: !localPrefs.showAverageTrace })
              }
              onToggleCarrierLabels={() =>
                updateLocalPrefs({ showCarrierLabels: !localPrefs.showCarrierLabels })
              }
            />

            {/* Bottom Span & Gain Rail */}
            <div className="grid grid-cols-1 md:grid-cols-12 gap-4 pt-3 border-t border-[#00bfff]/35 items-center">
              <div className="md:col-span-6 flex flex-wrap items-center gap-3">
                <span className="orc-display text-xs font-semibold tracking-wider text-[#00d4ff]">
                  SPAN
                </span>
                <span className="text-lg font-bold orc-tabular text-white min-w-[92px]">
                  {formatSpanMhz(spanHz)}
                </span>
                <div className="flex items-center gap-2">
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => void onFirmwareAction('span_down')}
                    className="min-h-[40px] min-w-[44px] rounded-[6px] border border-[#00bfff]/65 bg-black text-base font-bold text-white hover:border-[#00d4ff] disabled:opacity-40 disabled:cursor-not-allowed"
                    aria-label="Decrease RF span"
                  >
                    −
                  </button>
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => void onFirmwareAction('span_up')}
                    className="min-h-[40px] min-w-[44px] rounded-[6px] border border-[#00bfff]/65 bg-black text-base font-bold text-white hover:border-[#00d4ff] disabled:opacity-40 disabled:cursor-not-allowed"
                    aria-label="Increase RF span"
                  >
                    +
                  </button>
                </div>
                <span className="text-[11px] orc-tabular text-[#6bff00]">POST /api/action</span>
              </div>

              <div className="md:col-span-6">
                <FmGainRail
                  gainAuto={gainAuto}
                  gainAutoSelecting={fm?.gain_auto_selecting}
                  gainTenthDb={gainTenthDb}
                  gainStepsTenthDb={fm?.gain_steps_tenth_db}
                  clippingPercent={clippingPct}
                  isPreview={isPreview}
                  compact
                  onToggleSmart={handleGainToggle}
                  onSetGainTenthDb={(val) => void onPreviewFmAction('gain_tenth_db', val)}
                />
              </div>
            </div>
          </div>

          {/* Band Overview Dial (FM/HD) OR Band III Multiplex Quick-Jump Strip (DAB+) */}
          {standard === 'dab' ? (
            <section className="orc-panel rounded-lg p-4 flex flex-wrap items-center justify-between gap-3">
              <div className="text-xs orc-display font-semibold tracking-wider text-[#00d4ff]">
                BAND III QUICK JUMP
              </div>
              <div className="flex flex-wrap items-center gap-2">
                {(fm?.dab.ensembles ?? []).map((ens) => {
                  const active = ens.block === fm?.dab.active_block;
                  return (
                    <button
                      key={ens.block}
                      type="button"
                      onClick={() => void onPreviewFmAction('dab_select_channel', ens.block)}
                      className={`min-h-[36px] px-3 rounded-[6px] border text-xs orc-tabular font-semibold transition-colors ${
                        active
                          ? 'border-[#5eff1a] bg-[#0b4416] text-[#6bff00]'
                          : 'border-[#00bfff]/50 bg-black text-[#d4e1ec] hover:border-[#00d4ff]'
                      }`}
                    >
                      {ens.block} · {formatDabMhz(ens.frequency_hz)} MHz ({ens.label})
                    </button>
                  );
                })}
              </div>
            </section>
          ) : (
            <section className="orc-panel rounded-lg p-4">
              <FmDialScale
                frequencyHz={freqHz}
                stepHz={stepHz}
                spanHz={spanHz}
                region={activeRegion}
                presetsHz={presetsHz}
                simulatedStations={isPreview ? fm?.simulated_stations : undefined}
                showMarkers={localPrefs.showDialMarkers}
                disabled={isDisconnected}
                onTuneHz={handleTuneHz}
              />
            </section>
          )}
        </div>
      )}

      {/* ================= VIEW 3: STATION / DIGITAL (RDS + HD + DAB+) ================= */}
      {view === 'station_rds' && (
        <FmRdsView
          standard={standard}
          status={status}
          fm={fm}
          isPreview={isPreview}
          isDisconnected={isDisconnected}
          rdsHistory={rdsHistory}
          onClearHistory={() => setRdsHistory([])}
          onTuneHz={handleTuneHz}
          onOpenKeypad={() => setKeypadOpen(true)}
          onPreviewFmAction={onPreviewFmAction}
        />
      )}

      {/* ================= VIEW 4: RF HEALTH ================= */}
      {view === 'rf_health' && (
        <FmHealthView
          standard={standard}
          status={status}
          fm={fm}
          isPreview={isPreview}
          telemetryHistory={telemetryHistory}
        />
      )}

      {/* ================= VIEW 5: SETTINGS ================= */}
      {view === 'settings' && (
        <FmSettingsView
          standard={standard}
          status={status}
          fm={fm}
          isPreview={isPreview}
          isDisconnected={isDisconnected}
          localPrefs={localPrefs}
          onUpdateLocalPrefs={updateLocalPrefs}
          onFirmwareAction={onFirmwareAction}
          onPreviewFmAction={onPreviewFmAction}
          onSwitchStandard={handleSwitchStandard}
          onNavigate={onNavigate}
        />
      )}

      {/* Mobile Bottom 5-Tab FM View Switcher */}
      <nav
        className="sm:hidden fixed bottom-0 left-0 right-0 z-20 h-14 bg-black border-t border-[#00bfff]/65 grid grid-cols-5"
        aria-label="FM Broadcast mobile views"
      >
        {FM_TABS.map(({ id, shortLabel, icon: Icon }) => {
          const selected = view === id;
          return (
            <button
              key={id}
              type="button"
              onClick={() => setView(id)}
              className={`flex flex-col items-center justify-center gap-0.5 text-[10px] orc-display uppercase font-semibold whitespace-nowrap ${
                selected ? 'text-[#00d4ff] bg-[#0b4416] border-t-2 border-[#5eff1a]' : 'text-[#8fa6b8]'
              }`}
            >
              <Icon
                className={`w-4 h-4 ${selected ? 'text-[#6bff00]' : ''}`}
              />
              <span>{shortLabel}</span>
            </button>
          );
        })}
      </nav>

      <FrequencyKeypadModal
        open={keypadOpen}
        title={standard === 'dab' ? 'ENTER BAND III FREQUENCY' : 'ENTER FM FREQUENCY'}
        minMhz={standard === 'dab' ? 174.0 : 76.0}
        maxMhz={standard === 'dab' ? 240.0 : 108.0}
        initialMhz={freqHz / 1_000_000}
        onClose={() => setKeypadOpen(false)}
        onSubmitHz={handleTuneHz}
      />
    </div>
  );
};
