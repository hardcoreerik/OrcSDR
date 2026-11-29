import React, { useState } from 'react';
import { X, ChevronLeft, ChevronRight, RefreshCw } from 'lucide-react';
import type {
  Ft8ClockSyncLevel,
  Ft8DigitalMode,
  Ft8HeardInfo,
  Ft8PreviewState,
} from '../../types/orcsdr';
import {
  FT8_BANDS,
  FT8_TUNE_STEPS_HZ,
  FT8_TUNE_STEP_LABELS,
  applyTuneEntryKey,
  applyTuneSteps,
  clockLongText,
  familyAvailable,
  formatDialMhz,
  formatUtcStamp,
  formatUtcTime,
  ft8InfoPage,
  modeFamilyIndex,
  modeFamilyName,
  parseExpertMhz,
  type Ft8TabId,
} from '../../utils/ft8Geo';

// ---- 1. About This Page (i) Info Modal (ft8_dashboard.cpp:1262-1282 & ft8_info_text.cpp) ----
interface InfoModalProps {
  tab: Ft8TabId;
  mode: Ft8DigitalMode;
  onClose: () => void;
}

export const Ft8InfoModal: React.FC<InfoModalProps> = ({ tab, mode, onClose }) => {
  const page = ft8InfoPage(tab, mode);
  const perPage = 3;
  const totalPages = Math.max(1, Math.ceil(page.paragraphs.length / perPage));
  const [pageIdx, setPageIdx] = useState(0);
  const slice = page.paragraphs.slice(pageIdx * perPage, pageIdx * perPage + perPage);

  return (
    <div
      className="fixed inset-0 z-50 bg-black/75 flex items-center justify-center p-4"
      role="dialog"
      aria-modal="true"
      aria-label={`About ${page.title}`}
      onClick={onClose}
    >
      <div
        className="w-full max-w-2xl rounded-lg border border-[#00bcff]/60 bg-[#08121d] p-5 space-y-4"
        onClick={(e) => e.stopPropagation()}
      >
        <div className="flex items-center justify-between gap-3 pb-3 border-b border-[#00bcff]/20">
          <h2 className="orc-display text-sm sm:text-base font-bold tracking-wider text-[#29c7ff]">
            ABOUT THIS PAGE — {page.title}
          </h2>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[38px] min-w-[38px] inline-flex items-center justify-center rounded border border-[#00bcff]/30 text-[#8fa6b8] hover:text-white"
            aria-label="Close help"
          >
            <X className="w-4 h-4" />
          </button>
        </div>

        <div className="space-y-3 min-h-[190px] text-sm leading-relaxed text-[#e8eef4]">
          {slice.map((para, idx) => (
            <p key={idx}>{para}</p>
          ))}
        </div>

        <div className="pt-3 border-t border-[#00bcff]/20 flex items-center justify-between gap-3 flex-wrap">
          <div className="flex items-center gap-2">
            <button
              type="button"
              disabled={pageIdx <= 0}
              onClick={() => setPageIdx((p) => Math.max(0, p - 1))}
              className="min-h-[40px] px-3.5 inline-flex items-center gap-1 rounded border border-[#00bcff]/35 bg-[#091826] text-xs font-semibold text-white hover:border-[#00bcff] disabled:opacity-35"
            >
              <ChevronLeft className="w-4 h-4" />
              PREV
            </button>
            <button
              type="button"
              disabled={pageIdx + 1 >= totalPages}
              onClick={() => setPageIdx((p) => Math.min(totalPages - 1, p + 1))}
              className="min-h-[40px] px-3.5 inline-flex items-center gap-1 rounded border border-[#00bcff]/35 bg-[#091826] text-xs font-semibold text-white hover:border-[#00bcff] disabled:opacity-35"
            >
              NEXT
              <ChevronRight className="w-4 h-4" />
            </button>
            <span className="text-xs orc-tabular text-[#8fa6b8] ml-1">
              PAGE {pageIdx + 1}/{totalPages}
            </span>
          </div>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[40px] px-5 rounded border border-[#00bcff]/50 bg-[#0d2236] text-xs font-semibold text-white hover:border-[#6bff00] hover:text-[#6bff00]"
          >
            CLOSE
          </button>
        </div>
      </div>
    </div>
  );
};

// ---- 2. Quick Switch Mode Popup (ft8_dashboard.cpp:1475-1484) ----
interface ModeQuickModalProps {
  mode: Ft8DigitalMode;
  capabilities: number;
  isPreview: boolean;
  onSelectMode: (mode: Ft8DigitalMode) => void;
  onClose: () => void;
}

export const Ft8ModeQuickModal: React.FC<ModeQuickModalProps> = ({
  mode,
  capabilities,
  isPreview,
  onSelectMode,
  onClose,
}) => {
  const currentFamily = modeFamilyIndex(mode);
  const families: Array<{ idx: 0 | 1 | 2; target: Ft8DigitalMode }> = [
    { idx: 0, target: 'ft8' },
    { idx: 1, target: 'ft4' },
    { idx: 2, target: 'js8_normal' },
  ];

  return (
    <div
      className="fixed inset-0 z-50 bg-black/75 flex items-center justify-center p-4"
      role="dialog"
      aria-modal="true"
      aria-label="Switch Mode"
      onClick={onClose}
    >
      <div
        className="w-full max-w-lg rounded-lg border border-[#00bcff]/60 bg-[#08121d] p-5 space-y-4"
        onClick={(e) => e.stopPropagation()}
      >
        <div className="flex items-center justify-between gap-2">
          <div>
            <h2 className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
              SWITCH MODE
            </h2>
            <p className="text-[11px] text-[#8fa6b8]">
              {isPreview ? 'Preview Sim — web_command.hpp extension needed on hardware' : 'Requires firmware API extension'}
            </p>
          </div>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[36px] min-w-[36px] inline-flex items-center justify-center rounded border border-[#00bcff]/30 text-[#8fa6b8] hover:text-white"
            aria-label="Close mode switcher"
          >
            <X className="w-4 h-4" />
          </button>
        </div>

        <div className="grid grid-cols-3 gap-2.5">
          {families.map(({ idx, target }) => {
            const avail = isPreview && familyAvailable(capabilities, idx);
            const selected = currentFamily === idx;
            return (
              <button
                key={idx}
                type="button"
                disabled={!avail}
                onClick={() => {
                  onSelectMode(target);
                  onClose();
                }}
                className={`min-h-[58px] px-3 rounded border text-sm font-bold orc-display tracking-wider transition-colors disabled:opacity-40 ${
                  selected
                    ? 'border-[#6bff00]/75 bg-[#0c2415] text-[#6bff00]'
                    : 'border-[#00bcff]/45 bg-[#0a1826] text-white hover:border-[#00bcff]'
                }`}
              >
                {modeFamilyName(idx)}
              </button>
            );
          })}
        </div>

        <p className="text-xs text-[#8fa6b8]">
          JS8 speeds are chosen in Setup.
        </p>
      </div>
    </div>
  );
};

// ---- 3. Receiver Gain Popup (ft8_dashboard.cpp:1382-1443) ----
interface GainModalProps {
  ft8: Ft8PreviewState;
  isPreview: boolean;
  onGainAuto: () => void;
  onGainManual: (tenthDb: number) => void;
  onToggleRtlAgc: (enabled: boolean) => void;
  onClose: () => void;
}

export const Ft8GainModal: React.FC<GainModalProps> = ({
  ft8,
  isPreview,
  onGainAuto,
  onGainManual,
  onToggleRtlAgc,
  onClose,
}) => {
  const steps = ft8.gain_steps_tenth_db;
  let selectedIdx = 0;
  let bestDiff = Infinity;
  for (let i = 0; i < steps.length; i++) {
    const d = Math.abs(steps[i] - ft8.gain_tenth_db);
    if (d < bestDiff) {
      bestDiff = d;
      selectedIdx = i;
    }
  }

  const clip = ft8.iq_clip_pct;
  const levelColor =
    clip >= 1.0 ? 'text-[#ff3b3b]' : clip >= 0.1 ? 'text-[#ff9a2e]' : 'text-[#6bff00]';
  const barColor =
    clip >= 1.0 ? 'bg-[#ff3b3b]' : clip >= 0.1 ? 'bg-[#ff9a2e]' : 'bg-[#6bff00]';
  const meterPct = Math.max(0, Math.min(100, ((ft8.iq_dbfs + 40) / 40) * 100));
  const advice =
    clip >= 1.0
      ? 'OVERLOADED: lower the gain or use AUTO. Clipping hides weak signals.'
      : clip >= 0.1
        ? 'Close to overload: do not raise the gain any further.'
        : ft8.iq_dbfs < -30.0
          ? 'Level is low: raise the gain to hear weak signals.'
          : 'Level looks good.';

  const stepAt = (idx: number) => {
    const clamped = Math.max(0, Math.min(steps.length - 1, idx));
    onGainManual(steps[clamped]);
  };

  return (
    <div
      className="fixed inset-0 z-50 bg-black/75 flex items-center justify-center p-4"
      role="dialog"
      aria-modal="true"
      aria-label="Receiver Gain"
      onClick={onClose}
    >
      <div
        className="w-full max-w-2xl rounded-lg border border-[#00bcff]/60 bg-[#08121d] p-5 space-y-4"
        onClick={(e) => e.stopPropagation()}
      >
        <div className="flex items-center justify-between gap-2 pb-3 border-b border-[#00bcff]/20">
          <div>
            <h2 className="orc-display text-sm sm:text-base font-bold tracking-wider text-[#29c7ff]">
              RECEIVER GAIN
            </h2>
            <p className="text-[11px] text-[#8fa6b8]">
              {isPreview ? 'Simulated Preview RF Gain & IQ Level' : 'Requires firmware API extension'}
            </p>
          </div>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[38px] px-4 rounded border border-[#00bcff]/45 bg-[#0c1d2e] text-xs font-semibold text-white hover:border-[#6bff00]"
          >
            CLOSE
          </button>
        </div>

        {/* Mode buttons matching kGainAuto, kGainManual, kGainRtlAgc */}
        <div className="grid grid-cols-2 sm:grid-cols-3 gap-2.5">
          <button
            type="button"
            disabled={!isPreview || !ft8.gain_available}
            onClick={onGainAuto}
            className={`min-h-[46px] rounded border text-xs font-bold orc-display tracking-wider disabled:opacity-40 ${
              ft8.gain_auto
                ? 'border-[#6bff00]/75 bg-[#0c2415] text-[#6bff00]'
                : 'border-[#00bcff]/40 bg-[#0a1826] text-white hover:border-[#00bcff]'
            }`}
          >
            AUTO
          </button>
          <button
            type="button"
            disabled={!isPreview || !ft8.gain_available || steps.length <= 1}
            onClick={() => stepAt(selectedIdx)}
            className={`min-h-[46px] rounded border text-xs font-bold orc-display tracking-wider disabled:opacity-40 ${
              !ft8.gain_auto
                ? 'border-[#ff9a2e]/75 bg-[#251709] text-[#ff9a2e]'
                : 'border-[#00bcff]/40 bg-[#0a1826] text-white hover:border-[#00bcff]'
            }`}
          >
            MANUAL
          </button>
          {ft8.rtl_agc_available && (
            <button
              type="button"
              disabled={!isPreview}
              onClick={() => onToggleRtlAgc(!ft8.rtl_agc)}
              className={`col-span-2 sm:col-span-1 min-h-[46px] rounded border text-xs font-bold orc-display tracking-wider disabled:opacity-40 ${
                ft8.rtl_agc
                  ? 'border-[#6bff00]/75 bg-[#0c2415] text-[#6bff00]'
                  : 'border-[#00bcff]/40 bg-[#0a1826] text-white hover:border-[#00bcff]'
              }`}
            >
              {ft8.rtl_agc ? 'RTL AGC ON' : 'RTL AGC OFF'}
            </button>
          )}
        </div>

        <div className={`text-sm font-medium orc-tabular ${ft8.gain_auto ? 'text-[#6bff00]' : 'text-[#ff9a2e]'}`}>
          {!ft8.gain_available
            ? 'Gain control is not available for this receiver or frequency.'
            : ft8.gain_auto
              ? `AUTO — the tuner chip sets its own gain (about ${(ft8.gain_tenth_db / 10).toFixed(1)} dB now)`
              : `MANUAL ${(ft8.gain_tenth_db / 10).toFixed(1)} dB`}
        </div>

        {/* Stepped Gain Bar matching kGainMinus / kGainBar / kGainPlus */}
        {ft8.gain_available && steps.length > 1 && (
          <div className="flex items-center gap-2">
            <button
              type="button"
              disabled={!isPreview}
              onClick={() => stepAt(ft8.gain_auto ? selectedIdx : selectedIdx - 1)}
              className="min-h-[48px] min-w-[48px] rounded border border-[#00bcff]/45 bg-[#0a1826] text-lg font-bold text-white hover:border-[#00bcff] disabled:opacity-40"
              aria-label="Decrease gain step"
            >
              −
            </button>
            <div className="flex-1 h-12 p-1 rounded border border-[#243a4d] bg-[#040a11] flex items-stretch gap-0.5">
              {steps.map((stepVal, i) => {
                const lit = i <= selectedIdx;
                return (
                  <button
                    key={stepVal}
                    type="button"
                    disabled={!isPreview}
                    onClick={() => onGainManual(stepVal)}
                    title={`${(stepVal / 10).toFixed(1)} dB`}
                    className={`flex-1 rounded-[1px] transition-colors ${
                      lit
                        ? ft8.gain_auto
                          ? 'bg-[#6bff00]/80 hover:bg-[#6bff00]'
                          : 'bg-[#ff9a2e]/90 hover:bg-[#ff9a2e]'
                        : 'bg-[#1a2b3c] hover:bg-[#2a455e]'
                    }`}
                  />
                );
              })}
            </div>
            <button
              type="button"
              disabled={!isPreview}
              onClick={() => stepAt(ft8.gain_auto ? selectedIdx : selectedIdx + 1)}
              className="min-h-[48px] min-w-[48px] rounded border border-[#00bcff]/45 bg-[#0a1826] text-lg font-bold text-white hover:border-[#00bcff] disabled:opacity-40"
              aria-label="Increase gain step"
            >
              +
            </button>
          </div>
        )}

        {/* Live IQ Input Level & Clipping Bar matching draw_gain_readout() */}
        <div className="space-y-2 pt-1">
          <div className={`flex items-center justify-between text-xs sm:text-sm orc-tabular font-semibold ${levelColor}`}>
            <span>INPUT LEVEL {ft8.iq_dbfs.toFixed(1)} dBFS</span>
            <span>CLIPPING {ft8.iq_clip_pct.toFixed(2)} %</span>
          </div>
          <div className="h-6 rounded border border-[#243a4d] bg-[#040a11] p-0.5 overflow-hidden">
            <div
              className={`h-full rounded-sm transition-all duration-150 ${barColor}`}
              style={{ width: `${meterPct}%` }}
            />
          </div>
          <p className={`text-xs sm:text-sm ${levelColor}`}>{advice}</p>
        </div>

        <div className="pt-2 border-t border-[#00bcff]/15 text-xs text-[#8fa6b8] space-y-1">
          <p>AUTO: the tuner chip adjusts its own gain.</p>
          <p>MANUAL: tap the bar or − / + to pick a gain. More gain hears weaker signals, until the input overloads. A quiet band usually needs more; a busy band less.</p>
          <p>Gain stays where you put it until you press AUTO.</p>
        </div>
      </div>
    </div>
  );
};

// ---- 4. Expert Tune Panel (ft8_dashboard.cpp:1562-1665) ----
interface ExpertTuneModalProps {
  dialHz: number;
  dialCustom: boolean;
  onTuneDial: (hz: number) => void;
  onTuneAuto: () => void;
  onClose: () => void;
}

const KEYPAD_KEYS = ['1', '2', '3', '4', '5', '6', '7', '8', '9', '.', '0', '<'];

export const Ft8ExpertTuneModal: React.FC<ExpertTuneModalProps> = ({
  dialHz,
  dialCustom,
  onTuneDial,
  onTuneAuto,
  onClose,
}) => {
  const [entry, setEntry] = useState('');
  const [stepIdx, setStepIdx] = useState(2); // 1 kHz default matching kDefaultStepIndex
  const [invalid, setInvalid] = useState(false);

  const handleKey = (key: string) => {
    const next = applyTuneEntryKey(entry, key);
    setEntry(next);
    setInvalid(false);
  };

  const handleEnter = () => {
    const parsed = parseExpertMhz(entry);
    if (parsed !== null) {
      setEntry('');
      setInvalid(false);
      onTuneDial(parsed);
    } else {
      setInvalid(true);
    }
  };

  const handleStep = (detents: number) => {
    setInvalid(false);
    const nextHz = applyTuneSteps(dialHz, detents, FT8_TUNE_STEPS_HZ[stepIdx]);
    onTuneDial(nextHz);
  };

  return (
    <div
      className="fixed inset-0 z-50 bg-black/75 flex items-center justify-center p-4"
      role="dialog"
      aria-modal="true"
      aria-label="Expert Tune Panel"
      onClick={onClose}
    >
      <div
        className="w-full max-w-2xl rounded-lg border border-[#00bcff]/60 bg-[#08121d] p-5 space-y-4"
        onClick={(e) => e.stopPropagation()}
      >
        <div className="flex items-center justify-between gap-2 pb-3 border-b border-[#00bcff]/20">
          <span className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
            TUNE (expert)
          </span>
          <span className={`text-xl sm:text-2xl font-bold orc-tabular ${dialCustom ? 'text-[#ff9a2e]' : 'text-white'}`}>
            {formatDialMhz(dialHz)}
          </span>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[38px] px-3.5 rounded border border-[#00bcff]/45 bg-[#0c1d2e] text-xs font-semibold text-white hover:border-[#6bff00]"
          >
            CLOSE
          </button>
        </div>

        <div className="grid grid-cols-1 md:grid-cols-2 gap-4">
          {/* Left: MHz numeric keypad */}
          <div className="space-y-2.5">
            <div className="min-h-[44px] px-3 flex items-center justify-between rounded border border-[#00bcff]/55 bg-[#040910] orc-tabular">
              <span className={entry ? 'text-lg font-semibold text-white' : 'text-sm text-[#7c96aa]'}>
                {entry ? `${entry} MHz` : 'type MHz'}
              </span>
              <span className="text-[11px] text-[#6bff00]">tune=</span>
            </div>

            <div className="grid grid-cols-3 gap-2">
              {KEYPAD_KEYS.map((k) => (
                <button
                  key={k}
                  type="button"
                  onClick={() => handleKey(k)}
                  className="min-h-[46px] rounded border border-[#00bcff]/35 bg-[#0a1826] text-base font-bold orc-tabular text-white hover:border-[#00bcff]"
                >
                  {k === '<' ? 'DEL' : k}
                </button>
              ))}
            </div>

            <div className="grid grid-cols-2 gap-2">
              <button
                type="button"
                onClick={handleEnter}
                className="min-h-[46px] rounded border border-[#6bff00]/65 bg-[#0c2415] text-sm font-bold orc-display tracking-wider text-[#6bff00] hover:bg-[#12361f]"
              >
                TUNE
              </button>
              <button
                type="button"
                disabled={!dialCustom}
                onClick={onTuneAuto}
                className="min-h-[46px] rounded border border-[#00bcff]/45 bg-[#0a1826] text-xs font-semibold text-white hover:border-[#00bcff] disabled:opacity-35"
              >
                AUTO (BAND TABLE)
              </button>
            </div>
          </div>

          {/* Right: Step size grid & -/+ step buttons */}
          <div className="flex flex-col justify-between gap-3">
            <div className="space-y-2">
              <div className="text-xs orc-display tracking-wider text-[#29c7ff]">
                STEP SIZE
              </div>
              <div className="grid grid-cols-3 gap-2">
                {FT8_TUNE_STEP_LABELS.map((label, i) => (
                  <button
                    key={label}
                    type="button"
                    onClick={() => setStepIdx(i)}
                    className={`min-h-[40px] rounded border text-xs font-semibold orc-tabular ${
                      stepIdx === i
                        ? 'border-[#6bff00]/75 bg-[#0c2415] text-[#6bff00]'
                        : 'border-[#00bcff]/30 bg-[#0a1826] text-white hover:border-[#00bcff]'
                    }`}
                  >
                    {label}
                  </button>
                ))}
              </div>
            </div>

            <div className="space-y-2">
              <div className="grid grid-cols-2 gap-2">
                <button
                  type="button"
                  onClick={() => handleStep(-1)}
                  className="min-h-[56px] rounded border border-[#00bcff]/45 bg-[#0a1826] text-sm font-bold text-white hover:border-[#00bcff]"
                >
                  − STEP
                </button>
                <button
                  type="button"
                  onClick={() => handleStep(1)}
                  className="min-h-[56px] rounded border border-[#00bcff]/45 bg-[#0a1826] text-sm font-bold text-white hover:border-[#00bcff]"
                >
                  + STEP
                </button>
              </div>
              <div className="grid grid-cols-2 gap-2">
                <button
                  type="button"
                  onClick={() => handleStep(-10)}
                  className="min-h-[44px] rounded border border-[#00bcff]/30 bg-[#08131f] text-xs font-semibold text-[#d4e1ec] hover:border-[#00bcff]"
                >
                  − 10 STEPS
                </button>
                <button
                  type="button"
                  onClick={() => handleStep(10)}
                  className="min-h-[44px] rounded border border-[#00bcff]/30 bg-[#08131f] text-xs font-semibold text-[#d4e1ec] hover:border-[#00bcff]"
                >
                  + 10 STEPS
                </button>
              </div>
              <p className="text-xs text-[#8fa6b8]">
                Typed values are MHz. Steps use the size chosen above.
              </p>
            </div>
          </div>
        </div>

        <div className={`pt-2 border-t border-[#00bcff]/15 text-xs orc-tabular ${invalid ? 'text-[#ff9a2e]' : 'text-[#8fa6b8]'}`}>
          {invalid
            ? 'ENTRY NOT ACCEPTED — TYPE MHz, e.g. 7.078'
            : dialCustom
              ? 'CUSTOM DIAL (AUTO returns to the band table)'
              : 'AUTO: band table dial'}
        </div>
      </div>
    </div>
  );
};

// ---- 5. Station History Popup (ft8_dashboard.cpp:1309-1360) ----
interface StationModalProps {
  station: Ft8HeardInfo;
  isPreview: boolean;
  onClose: () => void;
}

export const Ft8StationModal: React.FC<StationModalProps> = ({
  station,
  isPreview,
  onClose,
}) => {
  const statusLabel = station.worked
    ? 'WORKED'
    : station.count > 1
      ? 'HEARD BEFORE'
      : 'FIRST TIME HEARD';
  const statusTone = station.worked
    ? 'text-[#ff9a2e]'
    : station.count > 1
      ? 'text-[#29c7ff]'
      : 'text-[#6bff00]';

  const bands: string[] = [];
  for (const b of FT8_BANDS) {
    if (station.band_mask & (1 << b.index)) bands.push(b.label);
  }

  const modesSet = new Set<string>();
  for (let m = 0; m < 7; m++) {
    if (station.mode_mask & (1 << m)) {
      modesSet.add(m === 0 ? 'FT8' : m === 1 ? 'FT4' : 'JS8');
    }
  }
  const modes = Array.from(modesSet);

  return (
    <div
      className="fixed inset-0 z-50 bg-black/75 flex items-center justify-center p-4"
      role="dialog"
      aria-modal="true"
      aria-label={`Station history for ${station.callsign}`}
      onClick={onClose}
    >
      <div
        className="w-full max-w-lg rounded-lg border border-[#00bcff]/60 bg-[#08121d] p-5 space-y-4"
        onClick={(e) => e.stopPropagation()}
      >
        <div className="flex items-baseline justify-between gap-3 pb-3 border-b border-[#00bcff]/20">
          <h2 className="orc-display text-2xl font-bold text-[#6bff00] tracking-wide">
            {station.callsign}
          </h2>
          <span className={`orc-display text-xs font-bold tracking-wider ${statusTone}`}>
            {statusLabel}
          </span>
        </div>

        <dl className="divide-y divide-[#00bcff]/15 text-sm orc-tabular">
          <div className="py-2 flex items-center justify-between gap-3">
            <dt className="text-[#8fa6b8]">FIRST HEARD</dt>
            <dd className="text-white">{formatUtcStamp(station.first_utc)}</dd>
          </div>
          <div className="py-2 flex items-center justify-between gap-3">
            <dt className="text-[#8fa6b8]">LAST HEARD</dt>
            <dd className="text-white">{formatUtcStamp(station.last_utc)}</dd>
          </div>
          <div className="py-2 flex items-center justify-between gap-3">
            <dt className="text-[#8fa6b8]">TIMES HEARD</dt>
            <dd className="text-white">{station.count}</dd>
          </div>
          <div className="py-2 flex items-center justify-between gap-3">
            <dt className="text-[#8fa6b8]">BANDS</dt>
            <dd className="text-[#29c7ff]">{bands.length > 0 ? bands.join(' ') : '--'}</dd>
          </div>
          <div className="py-2 flex items-center justify-between gap-3">
            <dt className="text-[#8fa6b8]">MODES</dt>
            <dd className="text-white">{modes.length > 0 ? modes.join(' ') : '--'}</dd>
          </div>
          <div className="py-2 flex items-center justify-between gap-3">
            <dt className="text-[#8fa6b8]">SNR</dt>
            <dd className="text-white">
              {station.snr_known
                ? `best ${station.best_snr >= 0 ? `+${station.best_snr}` : station.best_snr} dB   last ${station.last_snr >= 0 ? `+${station.last_snr}` : station.last_snr} dB`
                : 'not available'}
            </dd>
          </div>
          <div className="py-2 flex items-center justify-between gap-3">
            <dt className="text-[#8fa6b8]">GRID</dt>
            <dd className="text-[#6bff00]">{station.grid || '--'}</dd>
          </div>
        </dl>

        <div className="flex items-center justify-between gap-3 pt-1">
          <span className="text-[11px] text-[#7c96aa]">
            {isPreview ? 'Simulated HeardDb (heard.journal not yet in LAN API)' : 'From device HeardDb'}
          </span>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[40px] px-5 rounded border border-[#00bcff]/50 bg-[#0d2236] text-xs font-semibold text-white hover:border-[#6bff00] hover:text-[#6bff00]"
          >
            CLOSE
          </button>
        </div>
      </div>
    </div>
  );
};

// ---- 6. UTC Clock & Sync Modal (represents ActionKind::open_clock -> open_clock_settings) ----
interface ClockModalProps {
  utcMs: number;
  clockValid: boolean;
  level: Ft8ClockSyncLevel;
  ageSeconds: number;
  isPreview: boolean;
  onSyncNow: () => void;
  onSetClockSim: (state: string) => void;
  onOpenSettings: () => void;
  onClose: () => void;
}

export const Ft8ClockModal: React.FC<ClockModalProps> = ({
  utcMs,
  clockValid,
  level,
  ageSeconds,
  isPreview,
  onSyncNow,
  onSetClockSim,
  onOpenSettings,
  onClose,
}) => {
  const utcStr = clockValid ? formatUtcTime(Math.floor(utcMs / 1000)) : '--:--:--';
  return (
    <div
      className="fixed inset-0 z-50 bg-black/75 flex items-center justify-center p-4"
      role="dialog"
      aria-modal="true"
      aria-label="UTC Slot Clock"
      onClick={onClose}
    >
      <div
        className="w-full max-w-lg rounded-lg border border-[#00bcff]/60 bg-[#08121d] p-5 space-y-4"
        onClick={(e) => e.stopPropagation()}
      >
        <div className="flex items-center justify-between gap-2 pb-3 border-b border-[#00bcff]/20">
          <h2 className="orc-display text-sm sm:text-base font-bold tracking-wider text-[#29c7ff]">
            UTC SLOT CLOCK
          </h2>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[36px] min-w-[36px] inline-flex items-center justify-center rounded border border-[#00bcff]/30 text-[#8fa6b8] hover:text-white"
            aria-label="Close clock panel"
          >
            <X className="w-4 h-4" />
          </button>
        </div>

        <div className="space-y-2 text-center py-2">
          <div className="text-3xl font-bold orc-tabular text-white">UTC {utcStr}</div>
          <div className={`text-sm font-semibold orc-tabular ${level === 'synced' || level === 'signal' ? 'text-[#6bff00]' : 'text-[#ff9a2e]'}`}>
            {clockLongText(level, ageSeconds)}
          </div>
          <p className="text-xs text-[#8fa6b8]">
            On Tab5, tapping the CLOCK chip opens the device time editor (ActionKind::open_clock). FT8/FT4 require UTC accuracy within a few hundred milliseconds.
          </p>
        </div>

        <div className="flex flex-wrap items-center gap-2">
          <button
            type="button"
            disabled={!isPreview}
            onClick={onSyncNow}
            className="flex-1 min-h-[42px] px-4 inline-flex items-center justify-center gap-1.5 rounded border border-[#6bff00]/65 bg-[#0c2415] text-xs font-semibold text-[#6bff00] hover:bg-[#12361f] disabled:opacity-40"
          >
            <RefreshCw className="w-3.5 h-3.5" />
            Sync NTP Now (Preview Sim)
          </button>
          <button
            type="button"
            onClick={() => {
              onClose();
              onOpenSettings();
            }}
            className="min-h-[42px] px-4 rounded border border-[#00bcff]/45 bg-[#0a1826] text-xs font-semibold text-white hover:border-[#00bcff]"
          >
            Open Settings
          </button>
        </div>

        {isPreview && (
          <div className="pt-3 border-t border-[#00bcff]/15 space-y-2">
            <div className="text-[11px] orc-tabular text-[#ff9a2e]">
              Preview Clock State Test (Simulated Only)
            </div>
            <div className="grid grid-cols-2 sm:grid-cols-4 gap-1.5">
              {(['synced', 'signal', 'stale', 'unsynced'] as const).map((st) => (
                <button
                  key={st}
                  type="button"
                  onClick={() => onSetClockSim(st)}
                  className={`min-h-[34px] rounded border text-xs font-semibold uppercase ${
                    level === st
                      ? 'border-[#6bff00]/70 bg-[#0c2415] text-[#6bff00]'
                      : 'border-[#00bcff]/25 bg-[#08131f] text-[#a6bccd] hover:text-white'
                  }`}
                >
                  {st === 'signal' ? 'VIA RF' : st}
                </button>
              ))}
            </div>
          </div>
        )}
      </div>
    </div>
  );
};
