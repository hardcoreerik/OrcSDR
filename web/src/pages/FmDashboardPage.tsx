import React, { useState } from 'react';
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
import { volumeToPercent } from '../utils/firmwareContract';

type FmView = 'listen' | 'spectrum' | 'station_rds' | 'rf_health' | 'settings';

interface FmDashboardPageProps {
  status: FirmwareStatus | null;
  preview: PreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewFmAction: (action: string, value?: number) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

const FM_TABS: Array<{ id: FmView; label: string; icon: React.ComponentType<{ className?: string }> }> = [
  { id: 'listen', label: 'Listen', icon: Radio },
  { id: 'spectrum', label: 'Spectrum', icon: Activity },
  { id: 'station_rds', label: 'Station / RDS', icon: Info },
  { id: 'rf_health', label: 'RF Health', icon: HeartPulse },
  { id: 'settings', label: 'Settings', icon: Sliders },
];

function formatFmMhz(hz?: number): string {
  if (!hz) return '—';
  return (hz / 1_000_000).toFixed(1);
}

function relativePercent(dbfs: number): number {
  return Math.max(0, Math.min(100, Math.round((dbfs + 90) * (100 / 90))));
}

function segmentMeterLit(dbfs: number, segments = 10, floorDb = -40, topDb = 0): number {
  const norm = Math.max(0, Math.min(1, (dbfs - floorDb) / (topDb - floorDb)));
  return Math.round(norm * segments);
}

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

  const isPreview = connectionMode === 'simulated' && preview !== null;
  const isDisconnected = connectionMode === 'disconnected';
  const fm = preview?.fm ?? null;

  const freqHz = status?.frequency_hz ?? 89700000;
  const sigDbfs = status?.signal_dbfs ?? -90;
  const relPct = relativePercent(sigDbfs);
  const relLit = segmentMeterLit(sigDbfs, 10, -40, 0);
  const leftDb = status?.left_dbfs ?? -90;
  const rightDb = status?.right_dbfs ?? -90;
  const spanHz = status?.span_hz ?? 960000;
  const bwHz = status?.filter_bandwidth_hz ?? 180000;
  const stepHz = status?.step_hz ?? 100000;
  const running = Boolean(status?.receiving && status?.rtl_ready);
  const stereo = Boolean(status?.stereo);
  const rdsCarrier = Boolean(status?.rds_carrier);
  const rdsLocked = Boolean(status?.rds_locked);
  const ps = status?.program_service || '—';
  const rt = status?.radio_text || 'RDS text unavailable';
  const pi = status?.pi_code || '—';
  const pty = fm?.program_type || '—';
  const graphicsEnabled = fm ? fm.graphics_enabled : true;

  const gainAuto = fm ? fm.gain_auto : true;
  const gainTenthDb = fm ? fm.gain_tenth_db : 280;
  const clippingPct = fm ? fm.clipping_percent : 0;
  const clipping = clippingPct > 0.1;

  const handleGainToggle = () => {
    if (!isPreview) return;
    if (gainAuto) {
      void onPreviewFmAction('gain_tenth_db', gainTenthDb);
    } else {
      void onPreviewFmAction('gain_auto');
    }
  };

  const renderGainControl = (compact = false) => (
    <div className="space-y-2">
      <div className="flex items-center justify-between gap-2 text-xs">
        <span className="orc-display tracking-wider text-[#29c7ff]">
          {compact ? 'GAIN' : 'RF GAIN'}
        </span>
        <span className="orc-tabular text-[11px] text-[#8fa6b8]">
          {isPreview ? 'Preview Sim' : 'Firmware API gap'}
        </span>
      </div>
      <div className="flex items-center gap-2.5">
        <button
          type="button"
          disabled={!isPreview}
          onClick={handleGainToggle}
          className={`min-h-[40px] px-3 rounded border text-xs font-semibold orc-tabular whitespace-nowrap transition-colors disabled:opacity-45 disabled:cursor-not-allowed ${
            gainAuto
              ? 'border-[#6bff00]/65 bg-[#0c2414] text-[#6bff00]'
              : 'border-[#ff9a2e]/70 bg-[#251709] text-[#ff9a2e]'
          }`}
        >
          {gainAuto ? 'SMART' : 'MANUAL'}
        </button>
        <div className="flex-1 min-w-0">
          <div className="flex items-center justify-between text-[11px] orc-tabular mb-1">
            <span className="text-[#8fa6b8]">0.0 dB</span>
            <span
              className={
                clipping
                  ? 'text-[#ff3b3b] font-semibold'
                  : gainAuto
                    ? 'text-[#6bff00]'
                    : 'text-white'
              }
            >
              {clipping
                ? `CLIP ${clippingPct.toFixed(2)}%`
                : gainAuto
                  ? fm?.gain_auto_selecting
                    ? 'SMART…'
                    : `SMART ${(gainTenthDb / 10).toFixed(1)} dB`
                  : `${(gainTenthDb / 10).toFixed(1)} dB`}
            </span>
            <span className="text-[#8fa6b8]">49.6</span>
          </div>
          <input
            type="range"
            min={0}
            max={496}
            step={1}
            value={gainTenthDb}
            disabled={!isPreview}
            onChange={(e) => void onPreviewFmAction('gain_tenth_db', Number(e.target.value))}
            aria-label="RF tuner gain in tenths of a decibel"
            className="w-full accent-[#6bff00] disabled:opacity-40 cursor-pointer"
          />
        </div>
      </div>
    </div>
  );

  return (
    <div className="flex flex-col gap-4 pb-16 sm:pb-4">
      {/* Dashboard Top Subheader & 5-View Navigation Tabs */}
      <div className="flex flex-col sm:flex-row sm:items-center sm:justify-between gap-3 pb-3 border-b border-[#00bcff]/20">
        <div>
          <h1 className="orc-display text-xl sm:text-2xl font-bold tracking-wide text-white">
            FM Broadcast
          </h1>
          <p className="text-xs sm:text-sm text-[#8fa6b8]">
            76.0 – 108.0 MHz · Step {(stepHz / 1000).toFixed(0)} kHz · Filter{' '}
            {Math.round(bwHz / 1000)} kHz ·{' '}
            <span className={isPreview ? 'text-[#ff9a2e]' : 'text-[#6bff00]'}>
              {isPreview ? 'Simulated Preview' : 'Tab5 / ESP32-P4 LAN'}
            </span>
          </p>
        </div>

        {/* Desktop & Tablet 5-view segmented bar */}
        <div
          className="hidden sm:flex items-center gap-1 bg-[#071019] p-1 rounded-md border border-[#00bcff]/25 overflow-x-auto"
          role="tablist"
          aria-label="FM Radio views"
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
                className={`min-h-[38px] px-3 inline-flex items-center gap-1.5 rounded text-xs font-semibold whitespace-nowrap transition-colors ${
                  selected
                    ? 'bg-[#0e2436] text-[#29c7ff] border border-[#00bcff]/50'
                    : 'text-[#8fa6b8] hover:text-white border border-transparent'
                }`}
              >
                <Icon className={`w-3.5 h-3.5 ${selected && id === 'listen' ? 'text-[#6bff00]' : ''}`} />
                <span>{label}</span>
              </button>
            );
          })}
        </div>
      </div>

      {/* ================= VIEW 1: LISTEN ================= */}
      {view === 'listen' && (
        <div className="space-y-4">
          {/* Responsive 3-zone instrument grid (adapts cleanly from phone -> tablet -> 1440px desktop) */}
          <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-stretch">
            {/* Center Hero Frequency & RDS (first on mobile for immediate focus) */}
            <section className="lg:col-span-6 lg:order-2 orc-panel rounded-lg p-5 flex flex-col justify-between gap-4">
              <div className="flex items-center justify-between text-xs">
                <span className="orc-display tracking-wider text-[#29c7ff]">
                  TUNED FREQUENCY
                </span>
                <span className="orc-tabular text-[#8fa6b8]">
                  {running ? 'RUNNING' : 'STOPPED'} · {stereo ? 'STEREO' : 'MONO'} ·{' '}
                  {rdsLocked ? 'RDS LOCK' : rdsCarrier ? 'RDS CARRIER' : 'NO RDS'}
                </span>
              </div>

              <div className="text-center py-2">
                <button
                  type="button"
                  onClick={() => setKeypadOpen(true)}
                  className="group inline-flex items-baseline gap-2.5 rounded-md px-4 py-2 hover:bg-[#0c1c2c] transition-colors"
                  title="Click to enter FM frequency directly"
                >
                  <span className="text-5xl sm:text-6xl xl:text-7xl font-bold orc-tabular tracking-tight text-white">
                    {formatFmMhz(freqHz)}
                  </span>
                  <span className="text-xl sm:text-2xl font-semibold orc-tabular text-[#6bff00]">
                    MHz
                  </span>
                </button>
                <div className="mt-3 orc-display text-xl sm:text-2xl font-semibold text-white">
                  {ps}
                </div>
                <p className="mt-1 text-xs sm:text-sm text-[#a6bccd] min-h-[2.5rem] max-w-lg mx-auto">
                  {rt}
                </p>
              </div>

              {/* 5-Button FM Tuner Bar matching fm_dashboard.cpp:365 */}
              <div className="grid grid-cols-2 sm:grid-cols-5 gap-2">
                <button
                  type="button"
                  disabled={!isPreview}
                  onClick={() => void onPreviewFmAction('seek_down')}
                  className="min-h-[48px] px-2 flex flex-col items-center justify-center rounded border border-[#00bcff]/25 bg-[#091522] text-xs font-semibold text-[#d4e1ec] hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
                  title="Simulated seek down (not yet in firmware web_command.hpp)"
                >
                  <span className="inline-flex items-center gap-1 whitespace-nowrap">
                    <ChevronsLeft className="w-3.5 h-3.5" />
                    SEEK -
                  </span>
                  <span className="text-[10px] font-normal text-[#ff9a2e]">Sim</span>
                </button>

                <button
                  type="button"
                  disabled={isDisconnected}
                  onClick={() => void onFirmwareAction('step_down')}
                  className="min-h-[48px] px-2 flex flex-col items-center justify-center rounded border border-[#00bcff]/35 bg-[#0a1826] text-xs font-semibold text-white hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
                >
                  <span className="inline-flex items-center gap-1 whitespace-nowrap">
                    <ChevronLeft className="w-3.5 h-3.5" />
                    STEP -
                  </span>
                  <span className="text-[10px] font-normal text-[#6bff00]">/api/action</span>
                </button>

                <button
                  type="button"
                  disabled={isDisconnected}
                  onClick={() => setKeypadOpen(true)}
                  className="col-span-2 sm:col-span-1 min-h-[48px] px-2 flex flex-col items-center justify-center rounded border border-[#00bcff]/60 bg-[#0c2235] text-xs font-semibold text-[#7ad7ff] hover:text-white hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
                >
                  <span className="inline-flex items-center gap-1 whitespace-nowrap">
                    <Hash className="w-3.5 h-3.5" />
                    ENTER
                  </span>
                  <span className="text-[10px] font-normal text-[#6bff00]">tune=</span>
                </button>

                <button
                  type="button"
                  disabled={isDisconnected}
                  onClick={() => void onFirmwareAction('step_up')}
                  className="min-h-[48px] px-2 flex flex-col items-center justify-center rounded border border-[#00bcff]/35 bg-[#0a1826] text-xs font-semibold text-white hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
                >
                  <span className="inline-flex items-center gap-1 whitespace-nowrap">
                    STEP +
                    <ChevronRight className="w-3.5 h-3.5" />
                  </span>
                  <span className="text-[10px] font-normal text-[#6bff00]">/api/action</span>
                </button>

                <button
                  type="button"
                  disabled={!isPreview}
                  onClick={() => void onPreviewFmAction('seek_up')}
                  className="min-h-[48px] px-2 flex flex-col items-center justify-center rounded border border-[#00bcff]/25 bg-[#091522] text-xs font-semibold text-[#d4e1ec] hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
                  title="Simulated seek up (not yet in firmware web_command.hpp)"
                >
                  <span className="inline-flex items-center gap-1 whitespace-nowrap">
                    SEEK +
                    <ChevronsRight className="w-3.5 h-3.5" />
                  </span>
                  <span className="text-[10px] font-normal text-[#ff9a2e]">Sim</span>
                </button>
              </div>
            </section>

            {/* Left Column: Presets + Relative Level & RF Gain */}
            <div className="lg:col-span-3 lg:order-1 flex flex-col gap-4">
              {/* Presets Panel */}
              <section className="orc-panel rounded-lg p-4 flex flex-col gap-3">
                <div className="flex items-center justify-between gap-2">
                  <div>
                    <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
                      PRESETS
                    </h2>
                    <p className="text-[11px] text-[#7c96aa]">
                      {isPreview ? 'Preview Sim (FM.cfg not in LAN API)' : 'Unavailable over LAN API'}
                    </p>
                  </div>
                  <button
                    type="button"
                    disabled={!isPreview}
                    onClick={() => void onPreviewFmAction('save_preset')}
                    className="min-h-[36px] px-2.5 inline-flex items-center gap-1 rounded border border-[#6bff00]/55 bg-[#0b2313] text-xs font-semibold text-[#6bff00] hover:bg-[#10321b] disabled:opacity-40"
                    title="Save current frequency to presets"
                  >
                    <Star className="w-3.5 h-3.5" />
                    <span>Save</span>
                  </button>
                </div>

                {fm && fm.presets_hz.length > 0 ? (
                  <div className="grid grid-cols-2 gap-1.5">
                    {fm.presets_hz.map((pHz, idx) => {
                      const active = Math.abs(pHz - freqHz) < 10000;
                      return (
                        <div
                          key={pHz}
                          className={`flex items-center rounded border ${
                            active
                              ? 'border-[#6bff00]/65 bg-[#0c2315]'
                              : 'border-[#00bcff]/20 bg-[#08131f]'
                          }`}
                        >
                          <button
                            type="button"
                            onClick={() => void onFirmwareAction(`tune=${pHz}`)}
                            className="flex-1 min-h-[38px] px-2.5 text-left text-xs orc-tabular flex items-center justify-between gap-1"
                          >
                            <span className="text-[#7c96aa]">
                              {String(idx + 1).padStart(2, '0')}
                            </span>
                            <span className={active ? 'text-[#6bff00] font-semibold' : 'text-white'}>
                              {(pHz / 1_000_000).toFixed(1)}
                            </span>
                          </button>
                          <button
                            type="button"
                            onClick={() => void onPreviewFmAction('delete_preset', pHz)}
                            className="min-h-[38px] px-1.5 text-[#6d8699] hover:text-[#ff8a8a]"
                            aria-label={`Remove preset ${(pHz / 1_000_000).toFixed(1)} MHz`}
                          >
                            <Trash2 className="w-3 h-3" />
                          </button>
                        </div>
                      );
                    })}
                  </div>
                ) : (
                  <p className="text-xs text-[#7c96aa]">
                    No saved presets loaded.
                  </p>
                )}
              </section>

              {/* Relative Level & RF Gain Panel */}
              <section className="orc-panel rounded-lg p-4 flex flex-col gap-3 flex-1 justify-between">
                <div>
                  <div className="flex items-center justify-between text-xs mb-2">
                    <span className="orc-display tracking-wider text-[#29c7ff]">
                      RELATIVE LEVEL
                    </span>
                    <span className="orc-tabular font-semibold text-[#6bff00]">
                      {relPct}% ({sigDbfs.toFixed(1)} dBFS)
                    </span>
                  </div>
                  <div className="grid grid-cols-10 gap-1" aria-label="Relative RF signal meter">
                    {Array.from({ length: 10 }).map((_, i) => (
                      <div
                        key={i}
                        className={`h-5 rounded-[2px] ${
                          i < relLit
                            ? i >= 7
                              ? 'bg-[#ffd824]'
                              : 'bg-[#6bff00]'
                            : 'bg-[#162535]'
                        }`}
                      />
                    ))}
                  </div>
                </div>

                <div className="pt-3 border-t border-[#00bcff]/15">
                  {renderGainControl(true)}
                </div>
              </section>
            </div>

            {/* Right Column: Stereo VU + Simulated Band Quick-Pick */}
            <div className="lg:col-span-3 lg:order-3 flex flex-col gap-4">
              <section className="orc-panel rounded-lg p-4 flex flex-col gap-3">
                <div className="flex items-center justify-between text-xs">
                  <h2 className="orc-display font-semibold tracking-wider text-[#29c7ff]">
                    STEREO VU
                  </h2>
                  <span className="orc-tabular text-[#8fa6b8]">
                    {status?.sound_enabled
                      ? `VOL ${volumeToPercent(status.volume)}% (${status.volume}/255)`
                      : 'MUTED'}
                  </span>
                </div>
                <StereoVuMeter
                  leftDb={leftDb}
                  rightDb={rightDb}
                  muted={status?.sound_enabled === false}
                />
              </section>

              {/* Simulated Preview Band Guide (only shown in preview mode so users can test real tune= commands easily) */}
              {isPreview && fm && fm.simulated_stations.length > 0 && (
                <section className="orc-panel rounded-lg p-4 flex flex-col gap-2.5 flex-1">
                  <div className="flex items-center justify-between text-xs">
                    <h2 className="orc-display font-semibold tracking-wider text-[#ff9a2e]">
                      SIMULATED DIAL
                    </h2>
                    <span className="text-[11px] text-[#8fa6b8]">Preview test carriers</span>
                  </div>
                  <div className="grid grid-cols-2 gap-1.5">
                    {fm.simulated_stations.map((st) => {
                      const active = Math.abs(st.frequency_hz - freqHz) < 15000;
                      return (
                        <button
                          key={st.frequency_hz}
                          type="button"
                          onClick={() => void onFirmwareAction(`tune=${st.frequency_hz}`)}
                          className={`min-h-[38px] px-2.5 rounded border text-left text-xs transition-colors flex items-center justify-between gap-1 ${
                            active
                              ? 'border-[#6bff00]/65 bg-[#0c2315] text-[#6bff00]'
                              : 'border-[#00bcff]/20 bg-[#08131f] text-[#d4e1ec] hover:border-[#00bcff]/60'
                          }`}
                        >
                          <span className="orc-tabular font-semibold">
                            {(st.frequency_hz / 1_000_000).toFixed(1)}
                          </span>
                          <span className="text-[11px] text-[#8fa6b8] truncate">{st.ps}</span>
                        </button>
                      );
                    })}
                  </div>
                </section>
              )}
            </div>
          </div>

          {/* Desktop/Tablet Purposeful Wide-Screen Live Spectrum Peek */}
          <section className="orc-panel rounded-lg p-4">
            <SpectrumWaterfall
              binsRef={binsRef}
              frequencyHz={freqHz}
              spanHz={spanHz}
              filterBandwidthHz={bwHz}
              minTuneHz={76000000}
              maxTuneHz={108000000}
              defaultPalette="FM"
              graphicsEnabled={graphicsEnabled}
              compact
              onTuneHz={(hz) => void onFirmwareAction(`tune=${hz}`)}
            />
          </section>
        </div>
      )}

      {/* ================= VIEW 2: SPECTRUM ================= */}
      {view === 'spectrum' && (
        <div className="orc-panel rounded-lg p-4 sm:p-5 space-y-4">
          {/* Top Telemetry Row (mirrors fm_dashboard.cpp:436-531) */}
          <div className="grid grid-cols-1 md:grid-cols-12 gap-4 items-center pb-3 border-b border-[#00bcff]/15">
            <div className="md:col-span-4">
              <div className="text-[11px] orc-display tracking-wider text-[#29c7ff]">
                CENTER FREQUENCY
              </div>
              <button
                type="button"
                onClick={() => setKeypadOpen(true)}
                className="text-3xl sm:text-4xl font-bold orc-tabular text-white hover:text-[#6bff00] transition-colors"
              >
                {formatFmMhz(freqHz)}{' '}
                <span className="text-lg text-[#6bff00]">MHz</span>
              </button>
            </div>

            <div className="md:col-span-3">
              <div className="text-[11px] orc-display tracking-wider text-[#29c7ff]">
                DSP FILTER BW
              </div>
              <div className="text-2xl font-bold orc-tabular text-[#6bff00]">
                {Math.round(bwHz / 1000)} kHz
              </div>
              <div className="text-xs orc-tabular text-[#8fa6b8] mt-0.5">
                {stereo ? 'STEREO' : 'MONO'} ·{' '}
                {rdsLocked ? 'RDS LOCK' : rdsCarrier ? 'RDS...' : 'NO RDS'} ·{' '}
                <span className={clipping ? 'text-[#ff3b3b] font-semibold' : ''}>
                  {clipping ? 'IQ CLIP' : `IQ ${sigDbfs.toFixed(1)} dBFS`}
                </span>
              </div>
            </div>

            <div className="md:col-span-5">
              <StereoVuMeter
                leftDb={leftDb}
                rightDb={rightDb}
                muted={status?.sound_enabled === false}
                compact
              />
            </div>
          </div>

          {/* Interactive Spectrum + Waterfall */}
          <SpectrumWaterfall
            binsRef={binsRef}
            frequencyHz={freqHz}
            spanHz={spanHz}
            filterBandwidthHz={bwHz}
            minTuneHz={76000000}
            maxTuneHz={108000000}
            defaultPalette="FM"
            graphicsEnabled={graphicsEnabled}
            onTuneHz={(hz) => void onFirmwareAction(`tune=${hz}`)}
          />

          {/* Bottom Controls Row: Span (-/+) + Gain */}
          <div className="grid grid-cols-1 md:grid-cols-12 gap-4 pt-3 border-t border-[#00bcff]/15 items-center">
            <div className="md:col-span-6 flex flex-wrap items-center gap-3">
              <span className="orc-display text-xs tracking-wider text-[#29c7ff]">SPAN</span>
              <span className="text-lg font-bold orc-tabular text-white min-w-[90px]">
                {(spanHz / 1_000_000).toFixed(2)} MHz
              </span>
              <div className="flex items-center gap-2">
                <button
                  type="button"
                  disabled={isDisconnected}
                  onClick={() => void onFirmwareAction('span_down')}
                  className="min-h-[42px] min-w-[48px] rounded border border-[#00bcff]/45 bg-[#091826] text-base font-bold text-white hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
                  aria-label="Decrease span"
                >
                  −
                </button>
                <button
                  type="button"
                  disabled={isDisconnected}
                  onClick={() => void onFirmwareAction('span_up')}
                  className="min-h-[42px] min-w-[48px] rounded border border-[#00bcff]/45 bg-[#091826] text-base font-bold text-white hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
                  aria-label="Increase span"
                >
                  +
                </button>
              </div>
              <span className="text-[11px] orc-tabular text-[#6bff00]">API: /api/action</span>
            </div>

            <div className="md:col-span-6">{renderGainControl(true)}</div>
          </div>
        </div>
      )}

      {/* ================= VIEW 3: STATION / RDS ================= */}
      {view === 'station_rds' && (
        <div className="space-y-4">
          {/* Station Header Strip */}
          <section className="orc-panel rounded-lg p-5 flex flex-col sm:flex-row sm:items-center justify-between gap-4">
            <div className="flex items-baseline gap-2.5">
              <span className="text-4xl sm:text-5xl font-bold orc-tabular text-white">
                {formatFmMhz(freqHz)}
              </span>
              <span className="text-xl font-semibold orc-tabular text-[#6bff00]">MHz</span>
            </div>
            <div className="sm:text-right">
              <div className="orc-display text-2xl font-bold text-white">{ps}</div>
              <div className="text-xs sm:text-sm text-[#9eb7c9] mt-0.5">{rt}</div>
            </div>
          </section>

          <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-stretch">
            {/* Now Playing 11-Bar Level Graphic (mirrors fm_dashboard.cpp:565-569) */}
            <section className="lg:col-span-3 orc-panel rounded-lg p-4 flex flex-col justify-between gap-4">
              <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
                NOW PLAYING
              </h2>
              <div className="h-36 flex items-end justify-between gap-1.5 px-2 py-2 bg-[#040910] border border-[#00bcff]/15 rounded">
                {Array.from({ length: 11 }).map((_, i) => {
                  const wave = Math.sin(i * 1.7 + freqHz * 1e-6) * 0.5 + 0.5;
                  const levelNorm = Math.max(0, Math.min(1, (leftDb + 10) / 30));
                  const pct = Math.round(14 + wave * 82 * levelNorm);
                  return (
                    <div
                      key={i}
                      className={`flex-1 rounded-t-[2px] transition-all duration-150 ${
                        i < 8 ? 'bg-[#6bff00]' : 'bg-[#29c7ff]/60'
                      }`}
                      style={{ height: `${status?.sound_enabled === false ? 8 : pct}%` }}
                    />
                  );
                })}
              </div>
              <p className="text-xs text-[#9eb7c9] text-center truncate">
                {status?.radio_text || 'Waiting for RadioText'}
              </p>
            </section>

            {/* RDS Information Table (PS / RT / PI / PTY) */}
            <section className="lg:col-span-6 orc-panel rounded-lg p-5">
              <div className="flex items-center justify-between pb-3 border-b border-[#00bcff]/15">
                <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
                  RDS INFORMATION
                </h2>
                <span className="text-[11px] orc-tabular text-[#8fa6b8]">
                  PS/RT/PI: /api/status · PTY: Preview Sim
                </span>
              </div>

              <dl className="divide-y divide-[#00bcff]/15">
                {[
                  { tag: 'PS', label: 'Program Service', value: ps },
                  { tag: 'RT', label: 'RadioText', value: status?.radio_text || '—' },
                  { tag: 'PI', label: 'Program Identification', value: pi },
                  { tag: 'PTY', label: 'Program Type', value: pty },
                ].map((row) => (
                  <div key={row.tag} className="py-3.5 flex items-center gap-4">
                    <dt className="w-12 h-11 shrink-0 rounded border border-[#00bcff]/45 flex items-center justify-center orc-display text-sm font-bold text-[#29c7ff]">
                      {row.tag}
                    </dt>
                    <dd className="min-w-0 flex-1">
                      <div className="text-[11px] text-[#7c96aa]">{row.label}</div>
                      <div className="text-sm sm:text-base font-medium orc-tabular text-white break-words">
                        {row.value}
                      </div>
                    </dd>
                  </div>
                ))}
              </dl>
            </section>

            {/* Stereo / Pilot / Decoder Status Triad */}
            <div className="lg:col-span-3 flex flex-col gap-3">
              {[
                {
                  title: 'STEREO STATUS',
                  value: stereo ? 'Stereo' : 'Mono',
                  ok: stereo,
                },
                {
                  title: 'PILOT STATUS',
                  value: rdsCarrier ? 'Present' : 'Searching',
                  ok: rdsCarrier,
                },
                {
                  title: 'DECODER STATUS',
                  value: rdsLocked ? 'Locked' : 'Searching',
                  ok: rdsLocked,
                },
              ].map((item) => (
                <section
                  key={item.title}
                  className="orc-panel rounded-lg p-4 flex-1 flex flex-col justify-between"
                >
                  <div className="orc-display text-xs tracking-wider text-[#29c7ff]">
                    {item.title}
                  </div>
                  <div
                    className={`orc-display text-2xl font-bold mt-2 ${
                      item.ok ? 'text-[#6bff00]' : 'text-[#8fa6b8]'
                    }`}
                  >
                    {item.value}
                  </div>
                </section>
              ))}
            </div>
          </div>
        </div>
      )}

      {/* ================= VIEW 4: RF HEALTH ================= */}
      {view === 'rf_health' && (
        <div className="space-y-4">
          {/* Top Triad */}
          <div className="grid grid-cols-1 sm:grid-cols-3 gap-4">
            {[
              {
                title: 'FREQUENCY',
                value: `${formatFmMhz(freqHz)} MHz`,
                healthy: running,
                source: '/api/status',
              },
              {
                title: 'STATUS',
                value: running ? 'RUNNING' : 'STOPPED',
                healthy: running,
                source: '/api/status',
              },
              {
                title: 'STATION',
                value: ps,
                healthy: rdsLocked,
                source: '/api/status',
              },
            ].map((card) => (
              <section key={card.title} className="orc-panel rounded-lg p-4">
                <div className="flex items-center justify-between text-xs">
                  <span className="orc-display tracking-wider text-[#29c7ff]">{card.title}</span>
                  <span className="orc-tabular text-[10px] text-[#7c96aa]">{card.source}</span>
                </div>
                <div
                  className={`mt-2 text-2xl font-bold orc-tabular ${
                    card.healthy ? 'text-[#6bff00]' : 'text-[#ff9a2e]'
                  }`}
                >
                  {card.value}
                </div>
              </section>
            ))}
          </div>

          {/* 8 Health Metrics Grid (mirrors fm_dashboard.cpp:621-645) */}
          <div className="grid grid-cols-1 sm:grid-cols-2 xl:grid-cols-4 gap-3">
            {[
              {
                title: 'EFFECTIVE SAMPLE RATE',
                value: status
                  ? `${(status.effective_sps / 1000).toFixed(1)} / ${((fm?.target_sps ?? 960000) / 1000).toFixed(1)} kS/s`
                  : '—',
                healthy:
                  status !== null &&
                  status.effective_sps >= (fm?.target_sps ?? 960000) * 0.95,
                source: '/api/status',
              },
              {
                title: 'USB OVERRUNS',
                value: fm ? String(fm.usb_overruns) : 'API Gap',
                healthy: fm ? fm.usb_overruns === 0 : false,
                source: fm ? 'Preview Sim' : 'Not in /api/status',
              },
              {
                title: 'CONSUMER DROPS',
                value: fm ? String(fm.consumer_drops) : 'API Gap',
                healthy: fm ? fm.consumer_drops === 0 : false,
                source: fm ? 'Preview Sim' : 'Not in /api/status',
              },
              {
                title: 'AUDIO UNDERRUNS',
                value: fm ? String(fm.audio_underruns) : 'API Gap',
                healthy: fm ? fm.audio_underruns === 0 : false,
                source: fm ? 'Preview Sim' : 'Not in /api/status',
              },
              {
                title: 'DSP MAX TIME',
                value: fm ? `${fm.dsp_percent}%` : 'API Gap',
                healthy: fm ? fm.dsp_percent < 80 : false,
                source: fm ? 'Preview Sim' : 'Not in /api/status',
              },
              {
                title: 'AUDIO RING PRESSURE',
                value: fm ? `${fm.audio_ring_pressure_percent}%` : 'API Gap',
                healthy: fm ? fm.audio_ring_pressure_percent < 80 : false,
                source: fm ? 'Preview Sim' : 'Not in /api/status',
              },
              {
                title: 'WI-FI STATE',
                value: status?.wifi_connected ? 'Connected' : 'Offline',
                healthy: Boolean(status?.wifi_connected),
                source: '/api/status',
              },
              {
                title: 'DRIVER STATE',
                value: status?.rtl_ready ? 'Ready' : 'Waiting',
                healthy: Boolean(status?.rtl_ready),
                source: '/api/status',
              },
            ].map((m) => (
              <section key={m.title} className="orc-panel rounded-lg p-4">
                <div className="flex items-center justify-between gap-2 text-[11px]">
                  <span className="orc-display tracking-wider text-[#29c7ff] truncate">
                    {m.title}
                  </span>
                </div>
                <div
                  className={`mt-2 text-xl font-bold orc-tabular ${
                    m.healthy ? 'text-[#6bff00]' : 'text-[#ff9a2e]'
                  }`}
                >
                  {m.value}
                </div>
                <div className="mt-1 text-[11px] orc-tabular text-[#7c96aa]">{m.source}</div>
              </section>
            ))}
          </div>

          {/* Last Error Bar */}
          <section className="orc-panel rounded-lg p-4 flex flex-wrap items-center justify-between gap-3">
            <div className="flex items-center gap-3 text-sm">
              <span className="orc-display text-xs tracking-wider text-[#29c7ff]">
                LAST ERROR
              </span>
              <span className="orc-tabular text-[#d4e1ec]">
                {fm?.last_error ||
                  (!status?.rtl_ready
                    ? 'RTL-SDR waiting'
                    : isPreview
                      ? 'No driver error (simulated preview counters)'
                      : 'Detailed driver error string not yet exposed in /api/status')}
              </span>
            </div>
            <span
              className={`orc-display text-lg font-bold ${
                status?.rtl_ready ? 'text-[#6bff00]' : 'text-[#ff9a2e]'
              }`}
            >
              {status?.rtl_ready ? 'GOOD' : 'CHECK'}
            </span>
          </section>
        </div>
      )}

      {/* ================= VIEW 5: SETTINGS ================= */}
      {view === 'settings' && (
        <div className="grid grid-cols-1 lg:grid-cols-2 gap-4 items-start">
          {/* Left: FM Audio & Tuning */}
          <section className="orc-panel rounded-lg p-5 space-y-4">
            <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
              FM AUDIO & TUNING
            </h2>

            {/* Sound & Volume (Real /api/action — firmware volume 0..255 step 16) */}
            <div className="grid grid-cols-3 gap-2">
              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('sound_toggle')}
                className={`min-h-[48px] rounded border text-xs font-semibold transition-colors disabled:opacity-40 disabled:cursor-not-allowed ${
                  status?.sound_enabled
                    ? 'border-[#6bff00]/65 bg-[#0c2315] text-[#6bff00]'
                    : 'border-[#ff3b3b]/65 bg-[#260c0c] text-[#ff8a8a]'
                }`}
              >
                SOUND: {status?.sound_enabled ? 'ON' : 'OFF'}
              </button>
              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('volume_down')}
                className="min-h-[48px] rounded border border-[#00bcff]/40 bg-[#091826] text-xs font-semibold orc-tabular text-white hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
              >
                VOL − ({volumeToPercent(status?.volume)}%)
              </button>
              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('volume_up')}
                className="min-h-[48px] rounded border border-[#00bcff]/40 bg-[#091826] text-xs font-semibold orc-tabular text-white hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
              >
                VOL + ({status?.volume ?? 0}/255)
              </button>
            </div>
            <p className="text-[11px] orc-tabular text-[#6bff00]">
              Connected to real firmware endpoint: POST /api/action (sound_toggle, volume_down, volume_up · 0–255 step 16)
            </p>

            {/* Step Size & Filter BW (Preview Sim) */}
            <div className="grid grid-cols-3 gap-2 pt-2 border-t border-[#00bcff]/15">
              <button
                type="button"
                disabled={!isPreview}
                onClick={() => void onPreviewFmAction('step_cycle')}
                className="min-h-[48px] rounded border border-[#00bcff]/30 bg-[#091522] text-xs font-semibold orc-tabular text-white hover:border-[#00bcff] disabled:opacity-40"
              >
                STEP {(stepHz / 1000).toFixed(0)} kHz
              </button>
              <button
                type="button"
                disabled={!isPreview}
                onClick={() => void onPreviewFmAction('filter_down')}
                className="min-h-[48px] rounded border border-[#00bcff]/30 bg-[#091522] text-xs font-semibold orc-tabular text-white hover:border-[#00bcff] disabled:opacity-40"
              >
                BW − ({Math.round(bwHz / 1000)}k)
              </button>
              <button
                type="button"
                disabled={!isPreview}
                onClick={() => void onPreviewFmAction('filter_up')}
                className="min-h-[48px] rounded border border-[#00bcff]/30 bg-[#091522] text-xs font-semibold orc-tabular text-white hover:border-[#00bcff] disabled:opacity-40"
              >
                BW +
              </button>
            </div>

            {/* Spectrum Graphics & Recording */}
            <div className="space-y-2">
              <button
                type="button"
                disabled={!isPreview}
                onClick={() => void onPreviewFmAction('graphics_toggle')}
                className="min-h-[48px] w-full px-4 flex items-center justify-between rounded border border-[#00bcff]/30 bg-[#091522] text-xs font-semibold hover:border-[#00bcff] disabled:opacity-40"
              >
                <span>SPECTRUM GRAPHICS</span>
                <span className={graphicsEnabled ? 'text-[#6bff00]' : 'text-[#ff3b3b]'}>
                  {graphicsEnabled ? 'ON' : 'OFF'}
                </span>
              </button>

              <button
                type="button"
                disabled={!isPreview}
                onClick={() => void onPreviewFmAction('recording_toggle')}
                className="min-h-[48px] w-full px-4 flex items-center justify-between rounded border border-[#ff3b3b]/45 bg-[#180d10] text-xs font-semibold hover:border-[#ff3b3b] disabled:opacity-40"
              >
                <span>AUDIO RECORDING (SIMULATED ONLY)</span>
                <span className={status?.recording ? 'text-[#ff3b3b]' : 'text-[#8fa6b8]'}>
                  {status?.recording ? 'ACTIVE (SIM)' : 'STANDBY'}
                </span>
              </button>
            </div>

            <div className="pt-3 border-t border-[#00bcff]/15">
              {renderGainControl(false)}
            </div>
          </section>

          {/* Right: FM Operations */}
          <section className="orc-panel rounded-lg p-5 space-y-3">
            <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
              FM OPERATIONS
            </h2>

            <button
              type="button"
              disabled={!isPreview || Boolean(fm?.preset_scanning)}
              onClick={() => void onPreviewFmAction('scan_presets')}
              className="min-h-[50px] w-full px-4 flex items-center justify-between rounded border border-[#00bcff]/40 bg-[#091826] text-xs font-semibold hover:border-[#00bcff] disabled:opacity-45"
            >
              <span>SCAN / REBUILD PRESETS</span>
              <span
                className={`orc-tabular ${
                  fm?.preset_scanning ? 'text-[#ffd824]' : 'text-[#ff9a2e]'
                }`}
              >
                {fm?.preset_scanning ? 'SCANNING…' : isPreview ? 'PREVIEW SIM' : 'API GAP'}
              </span>
            </button>

            <button
              type="button"
              onClick={() => onNavigate('settings')}
              className="min-h-[50px] w-full px-4 flex items-center justify-between rounded border border-[#00bcff]/40 bg-[#091826] text-xs font-semibold text-white hover:border-[#00bcff]"
            >
              <span>DEVICE SETTINGS</span>
              <span className="orc-tabular text-[#8fa6b8]">open=settings</span>
            </button>

            <button
              type="button"
              onClick={() => onNavigate('home')}
              className="min-h-[50px] w-full px-4 flex items-center justify-between rounded border border-[#6bff00]/55 bg-[#0b2313] text-xs font-semibold text-[#6bff00] hover:bg-[#10321b]"
            >
              <span>HOME / SMART VFO</span>
              <span className="orc-tabular">open=home</span>
            </button>

            <div className="pt-3 border-t border-[#00bcff]/15 text-xs text-[#8fa6b8] space-y-1.5">
              <p className="font-semibold text-[#d4e1ec]">
                Firmware Integration Note (fm_dashboard.cpp)
              </p>
              <p>
                Tuning (<code className="orc-tabular text-[#29c7ff]">tune=</code>), step (<code className="orc-tabular text-[#29c7ff]">step_down</code>/<code className="orc-tabular text-[#29c7ff]">step_up</code>), span (<code className="orc-tabular text-[#29c7ff]">span_down</code>/<code className="orc-tabular text-[#29c7ff]">span_up</code>), audio (<code className="orc-tabular text-[#29c7ff]">sound_toggle</code>, <code className="orc-tabular text-[#29c7ff]">volume_*</code>), and ORCA WebSocket audio (<code className="orc-tabular text-[#29c7ff]">/api/audio/stream</code>) already map directly to Tab5 <code className="orc-tabular">web_console.cpp</code>.
              </p>
              <p>
                Seek, presets (<code className="orc-tabular">FM.cfg</code>), step-size cycle, DSP filter BW, SMART/MANUAL RF gain, recording, and RF Health counters currently run on the preview simulation layer and are automatically disabled if connected to firmware without those endpoints.
              </p>
            </div>
          </section>
        </div>
      )}

      {/* Mobile Bottom FM View Switcher (keeps sticky mobile height compact) */}
      <nav
        className="sm:hidden fixed bottom-0 left-0 right-0 z-20 h-14 bg-[#050b12]/95 backdrop-blur border-t border-[#00bcff]/25 grid grid-cols-5"
        aria-label="FM Radio mobile views"
      >
        {FM_TABS.map(({ id, label, icon: Icon }) => {
          const selected = view === id;
          return (
            <button
              key={id}
              type="button"
              onClick={() => setView(id)}
              className={`flex flex-col items-center justify-center gap-0.5 text-[10px] font-medium ${
                selected ? 'text-[#29c7ff] bg-[#0c1e2e]' : 'text-[#8fa6b8]'
              }`}
            >
              <Icon className={`w-4 h-4 ${selected && id === 'listen' ? 'text-[#6bff00]' : ''}`} />
              <span className="truncate max-w-full px-1">{label.split(' ')[0]}</span>
            </button>
          );
        })}
      </nav>

      <FrequencyKeypadModal
        open={keypadOpen}
        title="ENTER FM FREQUENCY"
        minMhz={76.0}
        maxMhz={108.0}
        initialMhz={freqHz / 1_000_000}
        onClose={() => setKeypadOpen(false)}
        onSubmitHz={(hz) => void onFirmwareAction(`tune=${hz}`)}
      />
    </div>
  );
};
