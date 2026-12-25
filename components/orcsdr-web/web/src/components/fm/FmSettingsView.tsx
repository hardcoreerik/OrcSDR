import React from 'react';
import type { DashboardId, FirmwareStatus, PreviewFmState } from '../../types/orcsdr';
import { volumeToPercent } from '../../utils/firmwareContract';
import {
  FM_REGION_LIST,
  type FmLocalPrefs,
  type FmRegionId,
} from '../../utils/fmBroadcast';
import type { BroadcastStandard } from '../../utils/fmDigitalBroadcast';
import { SPECTRUM_VIEW_MODES, type SpectrumViewMode } from '../../utils/fmSpectrumUtils';
import { FmGainRail } from './FmGainRail';
import {
  WATERFALL_PALETTES,
  WATERFALL_SPEEDS,
  type WaterfallPaletteId,
  type WaterfallSpeedId,
} from '../../utils/waterfallPalettes';

interface FmSettingsViewProps {
  standard: BroadcastStandard;
  status: FirmwareStatus | null;
  fm: PreviewFmState | null;
  isPreview: boolean;
  isDisconnected: boolean;
  localPrefs: FmLocalPrefs;
  onUpdateLocalPrefs: (patch: Partial<FmLocalPrefs>) => void;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewFmAction: (action: string, value?: number | string | boolean) => Promise<void>;
  onSwitchStandard: (std: BroadcastStandard) => void;
  onNavigate: (id: DashboardId) => void;
}

const STEP_OPTIONS = [50_000, 100_000, 200_000];
const FILTER_OPTIONS = [120_000, 150_000, 180_000, 200_000, 240_000];

export const FmSettingsView: React.FC<FmSettingsViewProps> = ({
  standard,
  status,
  fm,
  isPreview,
  isDisconnected,
  localPrefs,
  onUpdateLocalPrefs,
  onFirmwareAction,
  onPreviewFmAction,
  onSwitchStandard,
  onNavigate,
}) => {
  const stepHz = status?.step_hz ?? 100_000;
  const bwHz = status?.filter_bandwidth_hz ?? 180_000;
  const graphicsEnabled = fm ? fm.graphics_enabled : true;
  const gainAuto = fm ? fm.gain_auto : true;
  const gainTenthDb = fm ? fm.gain_tenth_db : 280;
  const clippingPct = fm ? fm.clipping_percent : 0;
  const volPct = volumeToPercent(status?.volume);
  const hd = fm?.hd_radio ?? null;
  const dab = fm?.dab ?? null;

  return (
    <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-start">
      {/* Left Column: Broadcast Standard, Audio, Tuning, Passband & RF Gain */}
      <section className="lg:col-span-7 orc-panel rounded-lg p-5 space-y-5">
        <div className="flex items-center justify-between gap-2 pb-3 border-b border-[#00bfff]/45">
          <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
            BROADCAST STANDARD &amp; AUDIO TUNING
          </h2>
          <span className="text-[11px] orc-tabular text-[#6bff00]">
            Audio: live POST /api/action
          </span>
        </div>

        {/* Broadcast Standard & Digital Decoder Controls */}
        <div className="space-y-2.5">
          <div className="flex items-center justify-between text-xs">
            <span className="text-[#a6bccd] font-medium">Active Broadcast Demodulator</span>
            <span className="orc-tabular text-[11px] text-[#7c96aa]">
              {isPreview ? 'Preview Sim' : 'Hardware: Analog WBFM only'}
            </span>
          </div>
          <div className="grid grid-cols-3 gap-2">
            {(
              [
                ['fm', 'FM Analog'],
                ['hd', 'HD Radio'],
                ['dab', 'DAB / DAB+'],
              ] as const
            ).map(([id, label]) => {
              const active = standard === id;
              return (
                <button
                  key={id}
                  type="button"
                  onClick={() => onSwitchStandard(id)}
                  className={`min-h-[42px] px-2.5 rounded border text-xs font-semibold whitespace-nowrap transition-colors ${
                    active
                      ? id === 'hd'
                        ? 'border-[#ff9a2e]/70 bg-[#1b1207] text-[#ffbe6b]'
                        : id === 'dab'
                          ? 'border-[#29c7ff]/70 bg-[#062738] text-[#29c7ff]'
                          : 'border-[#6bff00]/65 bg-[#0b4416] text-[#6bff00]'
                      : 'border-[#00bfff]/45 bg-black text-[#d4e1ec] hover:border-[#00bcff]'
                  }`}
                >
                  {label}
                </button>
              );
            })}
          </div>

          <div className="grid grid-cols-1 sm:grid-cols-2 gap-2 pt-1">
            <button
              type="button"
              disabled={!isPreview || !hd?.available}
              onClick={() => void onPreviewFmAction('hd_blend_toggle')}
              className="min-h-[42px] px-3 flex items-center justify-between gap-2 rounded border border-[#ff9a2e]/35 bg-[#120d06] text-xs font-medium hover:border-[#ff9a2e] disabled:opacity-40"
            >
              <span className="whitespace-nowrap text-[#d4e1ec]">HD Audio Blend</span>
              <span className="orc-tabular text-[#ffbe6b] whitespace-nowrap">
                {hd?.blend_mode === 'force_analog' ? 'FORCE ANALOG' : 'AUTO DIGITAL'}
              </span>
            </button>

            <button
              type="button"
              disabled={!isPreview || Boolean(dab?.scanning)}
              onClick={() => void onPreviewFmAction('dab_scan')}
              className="min-h-[42px] px-3 flex items-center justify-between gap-2 rounded border border-[#00bfff]/55 bg-black text-xs font-medium hover:border-[#29c7ff] disabled:opacity-40"
            >
              <span className="whitespace-nowrap text-[#d4e1ec]">DAB+ Band III Scan</span>
              <span className="orc-tabular text-[#29c7ff] whitespace-nowrap">
                {dab?.scanning ? 'SCANNING…' : `${dab?.ensembles.length ?? 0} MUXES`}
              </span>
            </button>
          </div>
        </div>

        {/* Receiver Sound & Volume */}
        <div className="pt-4 border-t border-[#00bfff]/45 space-y-2.5">
          <div className="flex items-center justify-between text-xs">
            <span className="text-[#a6bccd] font-medium">Receiver Output &amp; Volume</span>
            <span className="orc-tabular text-[#8fa6b8]">
              {status?.sound_enabled ? `${volPct}% (${status.volume}/255)` : 'Muted'}
            </span>
          </div>
          <div className="grid grid-cols-3 gap-2">
            <button
              type="button"
              disabled={isDisconnected}
              onClick={() => void onFirmwareAction('sound_toggle')}
              className={`min-h-[44px] px-3 rounded border text-xs font-semibold whitespace-nowrap transition-colors disabled:opacity-40 disabled:cursor-not-allowed ${
                status?.sound_enabled
                  ? 'border-[#6bff00]/65 bg-[#0b4416] text-[#6bff00]'
                  : 'border-[#ff3b3b]/65 bg-[#260c0c] text-[#ff8a8a]'
              }`}
            >
              SOUND {status?.sound_enabled ? 'ON' : 'OFF'}
            </button>
            <button
              type="button"
              disabled={isDisconnected}
              onClick={() => void onFirmwareAction('volume_down')}
              className="min-h-[44px] px-3 rounded border border-[#00bfff]/60 bg-black text-xs font-semibold orc-tabular text-white hover:border-[#00bcff] whitespace-nowrap disabled:opacity-40 disabled:cursor-not-allowed"
            >
              VOL −
            </button>
            <button
              type="button"
              disabled={isDisconnected}
              onClick={() => void onFirmwareAction('volume_up')}
              className="min-h-[44px] px-3 rounded border border-[#00bfff]/60 bg-black text-xs font-semibold orc-tabular text-white hover:border-[#00bcff] whitespace-nowrap disabled:opacity-40 disabled:cursor-not-allowed"
            >
              VOL +
            </button>
          </div>
        </div>

        {/* Step Size Direct Selector */}
        <div className="pt-4 border-t border-[#00bfff]/45 space-y-2.5">
          <div className="flex items-center justify-between text-xs">
            <span className="text-[#a6bccd] font-medium">FM Tuning Step Size</span>
            <span className="orc-tabular text-[11px] text-[#7c96aa]">
              {isPreview ? 'Preview Sim' : 'Firmware API gap'}
            </span>
          </div>
          <div className="grid grid-cols-3 gap-2">
            {(fm?.step_options_hz ?? STEP_OPTIONS).map((optHz) => {
              const active = stepHz === optHz;
              return (
                <button
                  key={optHz}
                  type="button"
                  disabled={!isPreview}
                  onClick={() => void onPreviewFmAction('step_set', optHz)}
                  className={`min-h-[42px] px-3 rounded border text-xs font-semibold orc-tabular whitespace-nowrap transition-colors disabled:opacity-40 disabled:cursor-not-allowed ${
                    active
                      ? 'border-[#6bff00]/65 bg-[#0b4416] text-[#6bff00]'
                      : 'border-[#00bfff]/45 bg-black text-[#d4e1ec] hover:border-[#00bcff]'
                  }`}
                >
                  {(optHz / 1000).toFixed(0)} kHz
                </button>
              );
            })}
          </div>
        </div>

        {/* DSP Filter Bandwidth Direct Selector */}
        <div className="pt-4 border-t border-[#00bfff]/45 space-y-2.5">
          <div className="flex items-center justify-between text-xs">
            <span className="text-[#a6bccd] font-medium">DSP IF Filter Bandwidth</span>
            <span className="orc-tabular text-[11px] text-[#7c96aa]">
              Active {Math.round(bwHz / 1000)} kHz · {isPreview ? 'Preview Sim' : 'Firmware API gap'}
            </span>
          </div>
          <div className="grid grid-cols-3 sm:grid-cols-5 gap-2">
            {(fm?.filter_options_hz ?? FILTER_OPTIONS).map((optHz) => {
              const active = Math.abs(bwHz - optHz) < 5000;
              return (
                <button
                  key={optHz}
                  type="button"
                  disabled={!isPreview}
                  onClick={() => void onPreviewFmAction('filter_set', optHz)}
                  className={`min-h-[42px] px-2 rounded border text-xs font-semibold orc-tabular whitespace-nowrap transition-colors disabled:opacity-40 disabled:cursor-not-allowed ${
                    active
                      ? 'border-[#29c7ff]/75 bg-[#062738] text-[#29c7ff]'
                      : 'border-[#00bfff]/45 bg-black text-[#d4e1ec] hover:border-[#00bcff]'
                  }`}
                >
                  {Math.round(optHz / 1000)} kHz
                </button>
              );
            })}
          </div>
        </div>

        {/* Spectrum Graphics & Recording */}
        <div className="pt-4 border-t border-[#00bfff]/45 grid grid-cols-1 sm:grid-cols-2 gap-2.5">
          <button
            type="button"
            disabled={!isPreview}
            onClick={() => void onPreviewFmAction('graphics_toggle')}
            className="min-h-[46px] px-4 flex items-center justify-between gap-2 rounded border border-[#00bfff]/60 bg-black text-xs font-semibold hover:border-[#00bcff] disabled:opacity-40"
          >
            <span className="whitespace-nowrap">Spectrum Graphics</span>
            <span className={`orc-tabular ${graphicsEnabled ? 'text-[#6bff00]' : 'text-[#ff3b3b]'}`}>
              {graphicsEnabled ? 'ON' : 'OFF'}
            </span>
          </button>

          <button
            type="button"
            disabled={!isPreview}
            onClick={() => void onPreviewFmAction('recording_toggle')}
            className="min-h-[46px] px-4 flex items-center justify-between gap-2 rounded border border-[#ff3b3b]/40 bg-[#160c0f] text-xs font-semibold hover:border-[#ff3b3b] disabled:opacity-40"
          >
            <span className="whitespace-nowrap">Audio Recording (Sim)</span>
            <span className={`orc-tabular ${status?.recording ? 'text-[#ff3b3b]' : 'text-[#8fa6b8]'}`}>
              {status?.recording ? 'REC' : 'STANDBY'}
            </span>
          </button>
        </div>

        {/* RF Gain Rail — bounded cleanly inside left card */}
        <div className="pt-4 border-t border-[#00bfff]/45">
          <FmGainRail
            gainAuto={gainAuto}
            gainAutoSelecting={fm?.gain_auto_selecting}
            gainTenthDb={gainTenthDb}
            gainStepsTenthDb={fm?.gain_steps_tenth_db}
            clippingPercent={clippingPct}
            isPreview={isPreview}
            onToggleSmart={() =>
              void onPreviewFmAction(gainAuto ? 'gain_tenth_db' : 'gain_auto', gainTenthDb)
            }
            onSetGainTenthDb={(val) => void onPreviewFmAction('gain_tenth_db', val)}
          />
        </div>
      </section>

      {/* Right Column: FM Operations + Browser-Local Display Preferences + Honest Firmware Roadmap */}
      <div className="lg:col-span-5 flex flex-col gap-4">
        <section className="orc-panel rounded-lg p-5 space-y-3">
          <div className="flex items-center justify-between gap-2 pb-2 border-b border-[#00bfff]/45">
            <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
              FM OPERATIONS
            </h2>
            <span className="text-[11px] orc-tabular text-[#7c96aa]">
              {fm ? `${fm.preset_count}/10 presets` : 'LAN API'}
            </span>
          </div>

          <button
            type="button"
            disabled={!isPreview || Boolean(fm?.preset_scanning)}
            onClick={() => void onPreviewFmAction('scan_presets')}
            className="min-h-[48px] w-full px-4 flex items-center justify-between gap-2 rounded border border-[#00bfff]/60 bg-black text-xs font-semibold hover:border-[#00bcff] disabled:opacity-45"
          >
            <span className="whitespace-nowrap">Scan &amp; Rebuild Presets</span>
            <span
              className={`orc-tabular whitespace-nowrap ${
                fm?.preset_scanning ? 'text-[#ffd824]' : isPreview ? 'text-[#6bff00]' : 'text-[#8fa6b8]'
              }`}
            >
              {fm?.preset_scanning ? 'SCANNING…' : isPreview ? 'READY (SIM)' : 'API GAP'}
            </span>
          </button>

          <button
            type="button"
            onClick={() => onNavigate('settings')}
            className="min-h-[48px] w-full px-4 flex items-center justify-between gap-2 rounded border border-[#00bfff]/60 bg-black text-xs font-semibold text-white hover:border-[#00bcff]"
          >
            <span className="whitespace-nowrap">Device Settings</span>
            <span className="orc-tabular text-[#8fa6b8] whitespace-nowrap">open=settings</span>
          </button>

          <button
            type="button"
            onClick={() => onNavigate('home')}
            className="min-h-[48px] w-full px-4 flex items-center justify-between gap-2 rounded border border-[#6bff00]/55 bg-[#0b4416] text-xs font-semibold text-[#6bff00] hover:bg-[#10321b]"
          >
            <span className="whitespace-nowrap">Home / Smart VFO</span>
            <span className="orc-tabular whitespace-nowrap">open=home</span>
          </button>
        </section>

        {/* Browser-Local Display Preferences */}
        <section className="orc-panel rounded-lg p-5 space-y-4">
          <div className="flex items-center justify-between gap-2 pb-2 border-b border-[#00bfff]/45">
            <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
              BROWSER DISPLAY PREFERENCES
            </h2>
            <span className="text-[11px] orc-tabular text-[#7c96aa]">Saved locally</span>
          </div>

          <div className="space-y-1.5">
            <label htmlFor="fm-region-select" className="block text-xs text-[#a6bccd] font-medium">
              FM Broadcast Dial Region
            </label>
            <select
              id="fm-region-select"
              value={localPrefs.region}
              onChange={(e) => onUpdateLocalPrefs({ region: e.target.value as FmRegionId })}
              className="w-full min-h-[40px] rounded border border-[#00bfff]/60 bg-black px-3 text-xs text-white orc-tabular"
            >
              {FM_REGION_LIST.map((r) => (
                <option key={r.id} value={r.id}>
                  {r.label}
                </option>
              ))}
            </select>
          </div>

          <div className="space-y-1.5">
            <label htmlFor="fm-spec-view-select" className="block text-xs text-[#a6bccd] font-medium">
              Default Spectrum Visualization
            </label>
            <select
              id="fm-spec-view-select"
              value={localPrefs.spectrumViewMode}
              onChange={(e) =>
                onUpdateLocalPrefs({ spectrumViewMode: e.target.value as SpectrumViewMode })
              }
              className="w-full min-h-[40px] rounded border border-[#00bfff]/60 bg-black px-3 text-xs text-white orc-tabular"
            >
              {SPECTRUM_VIEW_MODES.map((m) => (
                <option key={m.id} value={m.id}>
                  {m.label}
                </option>
              ))}
            </select>
          </div>

          <div className="grid grid-cols-2 gap-3">
            <div className="space-y-1.5">
              <label htmlFor="fm-pal-select" className="block text-xs text-[#a6bccd]">
                Palette
              </label>
              <select
                id="fm-pal-select"
                value={localPrefs.defaultPalette}
                onChange={(e) =>
                  onUpdateLocalPrefs({ defaultPalette: e.target.value as WaterfallPaletteId })
                }
                className="w-full min-h-[40px] rounded border border-[#00bfff]/60 bg-black px-2.5 text-xs text-white orc-tabular"
              >
                {WATERFALL_PALETTES.map((p) => (
                  <option key={p} value={p}>
                    {p}
                  </option>
                ))}
              </select>
            </div>

            <div className="space-y-1.5">
              <label htmlFor="fm-spd-select" className="block text-xs text-[#a6bccd]">
                Scroll Speed
              </label>
              <select
                id="fm-spd-select"
                value={localPrefs.defaultSpeed}
                onChange={(e) =>
                  onUpdateLocalPrefs({ defaultSpeed: e.target.value as WaterfallSpeedId })
                }
                className="w-full min-h-[40px] rounded border border-[#00bfff]/60 bg-black px-2.5 text-xs text-white orc-tabular"
              >
                {WATERFALL_SPEEDS.map((s) => (
                  <option key={s} value={s}>
                    {s}
                  </option>
                ))}
              </select>
            </div>
          </div>

          <div className="space-y-2.5 pt-1">
            <div className="flex items-center justify-between text-xs">
              <label htmlFor="fm-contrast-range" className="text-[#a6bccd]">
                Spectrum / Waterfall Contrast
              </label>
              <span className="orc-tabular text-[#29c7ff]">{localPrefs.contrastLevel} / 7</span>
            </div>
            <input
              id="fm-contrast-range"
              type="range"
              min={1}
              max={7}
              step={1}
              value={localPrefs.contrastLevel}
              onChange={(e) => onUpdateLocalPrefs({ contrastLevel: Number(e.target.value) })}
              className="w-full accent-[#29c7ff] cursor-pointer"
            />

            <div className="grid grid-cols-2 gap-2 pt-1">
              <button
                type="button"
                aria-pressed={localPrefs.showDialMarkers}
                onClick={() =>
                  onUpdateLocalPrefs({ showDialMarkers: !localPrefs.showDialMarkers })
                }
                className={`min-h-[40px] px-3 rounded border text-xs font-medium flex items-center justify-between gap-2 ${
                  localPrefs.showDialMarkers
                    ? 'border-[#29c7ff]/50 bg-[#062738] text-white'
                    : 'border-[#00bfff]/45 bg-black text-[#7c96aa]'
                }`}
              >
                <span>Dial Markers</span>
                <span className="orc-tabular text-[11px]">
                  {localPrefs.showDialMarkers ? 'ON' : 'OFF'}
                </span>
              </button>

              <button
                type="button"
                aria-pressed={localPrefs.showListenScope}
                onClick={() =>
                  onUpdateLocalPrefs({ showListenScope: !localPrefs.showListenScope })
                }
                className={`min-h-[40px] px-3 rounded border text-xs font-medium flex items-center justify-between gap-2 ${
                  localPrefs.showListenScope
                    ? 'border-[#29c7ff]/50 bg-[#062738] text-white'
                    : 'border-[#00bfff]/45 bg-black text-[#7c96aa]'
                }`}
              >
                <span>Listen Scope</span>
                <span className="orc-tabular text-[11px]">
                  {localPrefs.showListenScope ? 'ON' : 'OFF'}
                </span>
              </button>
            </div>
          </div>
        </section>

        {/* Honest Hardware & Digital Broadcast Roadmap */}
        <section className="orc-panel rounded-lg p-4 text-xs text-[#8fa6b8] space-y-1.5">
          <div className="font-semibold text-[#d4e1ec]">
            Hardware API &amp; Digital Broadcast Status
          </div>
          <p className="leading-relaxed">
            Tab5 <code className="orc-tabular text-[#29c7ff]">web_console.cpp</code> handles live
            analog WBFM tuning, step, span, audio volume/mute, Stereo/RDS telemetry, and ORCA PCM
            streaming.
          </p>
          <p className="leading-relaxed">
            <strong className="text-[#ffbe6b]">HD Radio (NRSC-5)</strong> (≥744.2 kS/s IBOC) and{' '}
            <strong className="text-[#29c7ff]">DAB / DAB+</strong> (2.048 MS/s Band III) run in
            full interactive preview simulation here and await native ESP32-P4 / host-offload
            decoder endpoints on physical hardware.
          </p>
        </section>
      </div>
    </div>
  );
};
