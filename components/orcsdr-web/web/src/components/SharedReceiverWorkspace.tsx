import React, { useMemo, useState } from 'react';
import {
  AlertCircle,
  ChevronLeft,
  ChevronRight,
  Hash,
  Home as HomeIcon,
  Info,
  Radio,
  Volume2,
  VolumeX,
} from 'lucide-react';
import type { ConnectionMode, DashboardId, FirmwareStatus } from '../types/orcsdr';
import { SpectrumWaterfall } from './SpectrumWaterfall';
import { FrequencyKeypadModal } from './FrequencyKeypadModal';
import { normalizeFirmwareMode } from '../utils/firmwareContract';
import { formatKhzLabel } from '../utils/bandProfile';

export interface SharedChannelPreset {
  id: string;
  label: string;
  frequencyHz: number;
  modeNote: string;
  description: string;
  category?: string;
  highlight?: boolean;
}

interface SharedReceiverWorkspaceProps {
  dashboardId: DashboardId;
  title: string;
  badge: string;
  accentColor: string;
  bandSummary: string;
  defaultHz: number;
  minHz: number;
  maxHz: number;
  expectedModeLabel: string;
  nativeCitation: string;
  limitations: string[];
  presets: SharedChannelPreset[];
  presetSectionTitle: string;
  presetsDisclaimer?: string;
  status: FirmwareStatus | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

function formatMHz(hz?: number): string {
  if (!hz || !Number.isFinite(hz)) return '---.---';
  return (hz / 1_000_000).toFixed(3);
}

export const SharedReceiverWorkspace: React.FC<SharedReceiverWorkspaceProps> = ({
  dashboardId,
  title,
  badge,
  accentColor,
  bandSummary,
  defaultHz,
  minHz,
  maxHz,
  expectedModeLabel,
  nativeCitation,
  limitations,
  presets,
  presetSectionTitle,
  presetsDisclaimer,
  status,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onNavigate,
}) => {
  const [keypadOpen, setKeypadOpen] = useState(false);
  const [pendingHz, setPendingHz] = useState<number | null>(null);
  const [lastCmdNote, setLastCmdNote] = useState<string | null>(null);

  const freqHz = status?.frequency_hz ?? defaultHz;
  const spanHz = status?.span_hz ?? 960_000;
  const stepHz = status?.step_hz ?? 25_000;
  const filterHz = status?.filter_bandwidth_hz ?? 12_500;
  const signalDbfs = status?.signal_dbfs ?? -90;
  const receiving = status?.receiving ?? false;
  const rtlReady = status?.rtl_ready ?? false;
  const soundEnabled = status?.sound_enabled ?? true;
  const modeLabel = normalizeFirmwareMode(status?.mode);
  const isDisconnected = connectionMode === 'disconnected';
  const isHardware = connectionMode === 'hardware';
  const inBand = freqHz >= minHz && freqHz <= maxHz;

  const activePreset = useMemo(
    () => presets.find((p) => Math.abs(p.frequencyHz - freqHz) <= 1000) ?? null,
    [presets, freqHz],
  );

  const sSegments = useMemo(() => {
    if (!receiving) return 0;
    const norm = Math.max(0, Math.min(1, (signalDbfs + 95) / 70));
    return Math.round(norm * 12);
  }, [receiving, signalDbfs]);

  const dispatchTune = async (targetHz: number, label?: string) => {
    const clamped = Math.max(24_000, Math.min(1_766_000_000, Math.round(targetHz)));
    setPendingHz(clamped);
    setLastCmdNote(`Queued tune=${clamped} (${formatMHz(clamped)} MHz${label ? ` · ${label}` : ''})`);
    try {
      await onFirmwareAction(`tune=${clamped}`);
    } finally {
      setPendingHz(null);
    }
  };

  return (
    <div className="mx-auto max-w-[1440px] space-y-4">
      {/* Native Shared Workspace Header */}
      <div className="orc-panel px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div
              className="flex h-10 w-10 items-center justify-center rounded-[8px] border bg-black"
              style={{
                borderColor: accentColor,
                color: accentColor,
              }}
            >
              <Radio className="h-5 w-5" />
            </div>
            <div>
              <div className="flex flex-wrap items-center gap-2">
                <h1 className="orc-pixel text-base font-bold tracking-wider text-white">{title}</h1>
                <span className="orc-tabular text-xs font-semibold" style={{ color: accentColor }}>
                  {badge}
                </span>
                <span className="text-[#00bfff]/45" aria-hidden="true">·</span>
                <span className="orc-display text-[11px] text-[#8ea4b5]">
                  RECEIVE-ONLY · SHARED WORKSPACE
                </span>
                {connectionMode === 'simulated' && (
                  <>
                    <span className="text-[#00bfff]/45" aria-hidden="true">·</span>
                    <span className="orc-display text-[11px] font-semibold text-[#ffbe2e]">
                      SIMULATED PREVIEW
                    </span>
                  </>
                )}
              </div>
              <p className="mt-0.5 text-xs text-[#8ea4b5]">{bandSummary}</p>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              onClick={() => void onFirmwareAction(`open=${dashboardId}`)}
              disabled={isDisconnected}
              className="min-h-[38px] rounded-[8px] border border-[#00bfff] bg-black px-3 py-1.5 orc-display text-[11px] font-bold text-[#00bfff] transition hover:border-[#5eff1a] hover:bg-[#07240d] hover:text-[#6bff00] disabled:opacity-40"
            >
              OPEN {title} ON DEVICE
            </button>
            <button
              type="button"
              onClick={() => onNavigate('home')}
              className="min-h-[38px] flex items-center gap-1.5 rounded-[8px] border border-[#5eff1a]/75 bg-[#0b4416] px-3 py-1.5 orc-display text-[11px] font-bold text-[#6bff00] hover:border-[#5eff1a] hover:text-white"
            >
              <HomeIcon className="h-3.5 w-3.5" />
              HOME VFO
            </button>
          </div>
        </div>
      </div>

      {/* Main Split: Left Frequency + Spectrum, Right Channel Presets & Scope */}
      <div className="grid grid-cols-1 gap-4 xl:grid-cols-12">
        <div className="space-y-4 xl:col-span-8">
          {/* Tuner Readout Bar */}
          <div className="orc-panel p-4">
            <div className="flex flex-wrap items-end justify-between gap-4">
              <div>
                <div className="flex flex-wrap items-center gap-2 orc-display text-[11px] tracking-widest text-[#00bfff] uppercase">
                  <span>TUNED FREQUENCY</span>
                  <span className="text-[#00bfff]/45" aria-hidden="true">·</span>
                  <span
                    className={
                      receiving
                        ? 'text-[#6bff00] font-bold'
                        : rtlReady
                        ? 'text-[#ffbe2e] font-bold'
                        : 'text-[#ff3b3b] font-bold'
                    }
                  >
                    {isDisconnected
                      ? 'DISCONNECTED'
                      : receiving
                      ? 'RECEIVING'
                      : rtlReady
                      ? 'IDLE'
                      : 'NO TUNER'}
                  </span>
                  {!inBand && !isDisconnected && (
                    <>
                      <span className="text-[#00bfff]/45" aria-hidden="true">·</span>
                      <span className="text-[#ffbe2e] font-bold">
                        OUTSIDE {title} BAND
                      </span>
                    </>
                  )}
                </div>
                <div className="mt-1.5 flex items-baseline gap-2.5 flex-wrap">
                  <button
                    type="button"
                    onClick={() => setKeypadOpen(true)}
                    disabled={isDisconnected}
                    className="orc-pixel text-3xl sm:text-4xl font-bold tracking-tight text-[#6bff00] hover:text-white disabled:opacity-50"
                    title="Open Direct Frequency Entry Keypad"
                  >
                    {formatMHz(freqHz)}
                  </button>
                  <span className="orc-display text-sm font-bold text-[#6bff00]">MHz</span>
                  {activePreset && (
                    <span className="ml-1 orc-display text-xs font-bold" style={{ color: accentColor }}>
                      {activePreset.label}
                    </span>
                  )}
                </div>
                {activePreset ? (
                  <div className="mt-1 text-xs text-[#d6e4f0]">{activePreset.description}</div>
                ) : (
                  <div className="mt-1 orc-tabular text-[11px] text-[#8ea4b5]">
                    Active firmware mode: {modeLabel.display} (expected {expectedModeLabel}) · Span{' '}
                    {formatKhzLabel(spanHz)} · Filter {formatKhzLabel(filterHz)}
                  </div>
                )}
              </div>

              {/* Relative Signal Meter */}
              <div className="min-w-[210px] rounded-[8px] border border-[#00bfff]/55 bg-black px-3 py-2">
                <div className="flex items-center justify-between orc-tabular text-[10px]">
                  <span className="text-[#00bfff] font-bold">RELATIVE RF LEVEL</span>
                  <span className="font-bold text-[#6bff00]">
                    {receiving && Number.isFinite(signalDbfs) ? `${signalDbfs.toFixed(1)} dBFS` : '-- dBFS'}
                  </span>
                </div>
                <div className="mt-1.5 grid grid-cols-12 gap-1">
                  {Array.from({ length: 12 }, (_, idx) => {
                    const active = idx < sSegments;
                    const color =
                      idx >= 10 ? 'bg-[#ff3b3b]' : idx >= 8 ? 'bg-[#ffd824]' : 'bg-[#5eff1a]';
                    return (
                      <div
                        key={idx}
                        className={`h-3 rounded-[1px] ${active ? color : 'bg-[#1a242c]'}`}
                      />
                    );
                  })}
                </div>
                <div className="mt-1 flex items-center justify-between orc-tabular text-[9px] text-[#7e98ad]">
                  <span>RELATIVE dBFS</span>
                  <span>
                    {status?.effective_sps
                      ? `${(status.effective_sps / 1000).toFixed(0)} kS/s`
                      : '-- kS/s'}
                  </span>
                </div>
              </div>
            </div>

            {/* Verified Firmware Tuning Controls */}
            <div className="mt-4 flex flex-wrap items-center gap-2 border-t border-[#00bfff]/35 pt-3">
              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void dispatchTune(freqHz - stepHz)}
                className="min-h-[38px] flex items-center gap-1 rounded-[8px] border border-[#00bfff]/65 bg-black px-3 py-1.5 orc-tabular text-xs font-bold text-white hover:border-[#5eff1a] hover:text-[#6bff00] disabled:opacity-40"
              >
                <ChevronLeft className="h-3.5 w-3.5 text-[#6bff00]" />
                -{formatKhzLabel(stepHz)}
              </button>
              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void dispatchTune(freqHz + stepHz)}
                className="min-h-[38px] flex items-center gap-1 rounded-[8px] border border-[#00bfff]/65 bg-black px-3 py-1.5 orc-tabular text-xs font-bold text-white hover:border-[#5eff1a] hover:text-[#6bff00] disabled:opacity-40"
              >
                +{formatKhzLabel(stepHz)}
                <ChevronRight className="h-3.5 w-3.5 text-[#6bff00]" />
              </button>
              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => setKeypadOpen(true)}
                className="min-h-[38px] flex items-center gap-1.5 rounded-[8px] border border-[#5eff1a] bg-[#0b4416] px-3 py-1.5 orc-display text-xs font-bold text-[#6bff00] hover:text-white disabled:opacity-40"
              >
                <Hash className="h-3.5 w-3.5" />
                DIRECT TUNE
              </button>

              <div className="h-5 w-px bg-[#00bfff]/35" />

              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('step_down')}
                className="min-h-[36px] rounded-[7px] border border-[#00bfff]/55 bg-black px-2.5 py-1 orc-display text-[11px] text-white hover:border-[#00bfff] disabled:opacity-40"
              >
                STEP -
              </button>
              <span className="orc-tabular text-[11px] font-bold text-[#6bff00]">{formatKhzLabel(stepHz)}</span>
              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('step_up')}
                className="min-h-[36px] rounded-[7px] border border-[#00bfff]/55 bg-black px-2.5 py-1 orc-display text-[11px] text-white hover:border-[#00bfff] disabled:opacity-40"
              >
                STEP +
              </button>

              <div className="h-5 w-px bg-[#00bfff]/35" />

              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('span_down')}
                className="min-h-[36px] rounded-[7px] border border-[#00bfff]/55 bg-black px-2.5 py-1 orc-display text-[11px] text-white hover:border-[#00bfff] disabled:opacity-40"
              >
                SPAN -
              </button>
              <span className="orc-tabular text-[11px] font-bold text-[#6bff00]">{formatKhzLabel(spanHz)}</span>
              <button
                type="button"
                disabled={isDisconnected}
                onClick={() => void onFirmwareAction('span_up')}
                className="min-h-[36px] rounded-[7px] border border-[#00bfff]/55 bg-black px-2.5 py-1 orc-display text-[11px] text-white hover:border-[#00bfff] disabled:opacity-40"
              >
                SPAN +
              </button>

              <div className="ml-auto flex items-center gap-2">
                <button
                  type="button"
                  disabled={isDisconnected}
                  onClick={() => void onFirmwareAction('sound_toggle')}
                  className={`min-h-[36px] flex items-center gap-1.5 rounded-[7px] border px-2.5 py-1 orc-display text-[11px] font-bold ${
                    soundEnabled
                      ? 'border-[#5eff1a] bg-[#0b4416] text-[#6bff00]'
                      : 'border-[#ff3b3b] bg-[#280707] text-[#ff8a8a]'
                  } disabled:opacity-40`}
                >
                  {soundEnabled ? (
                    <Volume2 className="h-3.5 w-3.5" />
                  ) : (
                    <VolumeX className="h-3.5 w-3.5" />
                  )}
                  {soundEnabled ? 'SPK ON' : 'MUTED'}
                </button>
              </div>
            </div>

            {lastCmdNote && (
              <div className="mt-2 orc-tabular text-[10px] text-[#8ea4b5]">
                {pendingHz !== null ? 'Dispatching: ' : 'Last action: '}
                {lastCmdNote} · Authoritative frequency confirmed via /api/status.
              </div>
            )}
          </div>

          {/* Live 64-bin Spectrum + Waterfall */}
          <div className="orc-panel p-3">
            <div className="mb-2 flex items-center justify-between orc-display text-[11px]">
              <span className="font-bold text-[#00bfff]">SPECTRUM &amp; WATERFALL (64 BINS)</span>
              <span className="text-[#8ea4b5]">TAP SPECTRUM TO TUNE</span>
            </div>
            <SpectrumWaterfall
              binsRef={binsRef}
              frequencyHz={freqHz}
              spanHz={spanHz}
              filterBandwidthHz={filterHz}
              minTuneHz={minHz}
              maxTuneHz={maxHz}
              graphicsEnabled={receiving && !isDisconnected}
              onTuneHz={
                isDisconnected ? undefined : (hz: number) => void dispatchTune(hz, 'Spectrum tap')
              }
            />
          </div>
        </div>

        {/* Right Column: Channel Presets & Honest Native Scope */}
        <div className="space-y-4 xl:col-span-4">
          <div className="orc-panel p-4">
            <div className="flex items-center justify-between pb-2 border-b border-[#00bfff]/35">
              <h2 className="orc-display text-xs font-bold tracking-wider text-[#00bfff] uppercase">
                {presetSectionTitle}
              </h2>
              <span className="orc-tabular text-[10px] text-[#8ea4b5]">
                {presets.length} CHANNELS
              </span>
            </div>
            {presetsDisclaimer && (
              <p className="mt-2 text-[11px] text-[#8ea4b5]">{presetsDisclaimer}</p>
            )}

            <div className="mt-3 max-h-[360px] space-y-1.5 overflow-y-auto pr-1">
              {presets.map((preset) => {
                const isSelected = Math.abs(preset.frequencyHz - freqHz) <= 1000;
                return (
                  <button
                    key={preset.id}
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => void dispatchTune(preset.frequencyHz, preset.label)}
                    className={`w-full rounded-[8px] border px-3 py-2 text-left transition disabled:opacity-40 ${
                      isSelected
                        ? 'border-[#5eff1a] bg-[#0b4416] text-white'
                        : preset.highlight
                        ? 'border-[#ffbe2e]/70 bg-black text-white hover:border-[#ffbe2e]'
                        : 'border-[#00bfff]/45 bg-black text-white hover:border-[#00bfff] hover:bg-[#031018]'
                    }`}
                  >
                    <div className="flex items-center justify-between gap-2">
                      <span className={`orc-display text-xs font-bold ${isSelected ? 'text-[#6bff00]' : 'text-white'}`}>
                        {preset.label}
                      </span>
                      <span className="orc-tabular text-xs font-semibold text-[#00bfff]">
                        {formatMHz(preset.frequencyHz)} MHz
                      </span>
                    </div>
                    <div className="mt-0.5 flex items-center justify-between gap-2 text-[11px] text-[#9cb4c7]">
                      <span className="truncate">{preset.description}</span>
                      <span className="shrink-0 orc-tabular text-[10px] text-[#7e98ad]">
                        {preset.modeNote}
                      </span>
                    </div>
                  </button>
                );
              })}
            </div>
          </div>

          {/* Native Scope & Truthful Limitations Card */}
          <div className="orc-panel p-4">
            <div className="flex items-center gap-2 orc-display text-xs font-bold tracking-wider text-[#00bfff] uppercase">
              <Info className="h-3.5 w-3.5 text-[#00bfff]" />
              NATIVE FIRMWARE SCOPE
            </div>
            <div className="mt-2 rounded-[7px] border border-[#00bfff]/35 bg-black px-2.5 py-2 orc-tabular text-[10px] text-[#8ea4b5]">
              Source: {nativeCitation}
            </div>
            <ul className="mt-2.5 space-y-1.5 text-xs text-[#c7d8e6]">
              {limitations.map((item, idx) => (
                <li key={idx} className="flex items-start gap-2">
                  <AlertCircle className="mt-0.5 h-3.5 w-3.5 shrink-0 text-[#ffbe2e]" />
                  <span>{item}</span>
                </li>
              ))}
            </ul>
            {isHardware && (
              <div className="mt-3 rounded-[7px] border border-[#5eff1a]/60 bg-[#07240d] px-2.5 py-2 text-[11px] text-[#a8ff8a]">
                Connected to live hardware: channel buttons send verified{' '}
                <code className="font-mono">POST /api/action tune=&lt;hz&gt;</code> and{' '}
                <code className="font-mono">open={dashboardId}</code>.
              </div>
            )}
          </div>
        </div>
      </div>

      <FrequencyKeypadModal
        open={keypadOpen}
        title={`TUNE ${title} FREQUENCY`}
        minMhz={minHz / 1_000_000}
        maxMhz={maxHz / 1_000_000}
        initialMhz={freqHz / 1_000_000}
        onClose={() => setKeypadOpen(false)}
        onSubmitHz={(hz: number) => {
          setKeypadOpen(false);
          void dispatchTune(hz, 'Direct entry');
        }}
      />
    </div>
  );
};
