import React from 'react';
import {
  DEFAULT_RTL_GAIN_STEPS_TENTH_DB,
  formatGainReadout,
  snapGainTenthDb,
} from '../../utils/fmBroadcast';

interface FmGainRailProps {
  gainAuto: boolean;
  gainAutoSelecting?: boolean;
  gainTenthDb: number;
  gainStepsTenthDb?: readonly number[];
  clippingPercent: number;
  isPreview: boolean;
  compact?: boolean;
  onToggleSmart: () => void;
  onSetGainTenthDb: (value: number) => void;
}

export const FmGainRail: React.FC<FmGainRailProps> = ({
  gainAuto,
  gainAutoSelecting = false,
  gainTenthDb,
  gainStepsTenthDb = DEFAULT_RTL_GAIN_STEPS_TENTH_DB,
  clippingPercent,
  isPreview,
  compact = false,
  onToggleSmart,
  onSetGainTenthDb,
}) => {
  const readout = formatGainReadout({
    gainAuto,
    gainAutoSelecting,
    gainTenthDb,
    clippingPercent,
  });

  const minStep = gainStepsTenthDb[0] ?? 0;
  const maxStep = gainStepsTenthDb[gainStepsTenthDb.length - 1] ?? 496;

  return (
    <div className="w-full min-w-0 space-y-2">
      {/* Header Row — guaranteed zero collision between label and active gain value */}
      <div className="flex items-center justify-between gap-2 text-xs">
        <div className="flex items-center gap-2 min-w-0">
          <span className="orc-display font-semibold tracking-wider text-[#29c7ff] whitespace-nowrap">
            RF GAIN
          </span>
          {!compact && (
            <span className="text-[11px] text-[#7c96aa] truncate">
              {isPreview ? 'Preview Sim' : 'Firmware API gap'}
            </span>
          )}
        </div>
        <div className="flex items-center gap-2 orc-tabular shrink-0">
          <span
            className={`text-xs font-semibold whitespace-nowrap ${
              readout.tone === 'clip'
                ? 'text-[#ff3b3b]'
                : readout.tone === 'nominal'
                  ? 'text-[#6bff00]'
                  : 'text-[#e8eef4]'
            }`}
          >
            {readout.label} {readout.valueText}
          </span>
        </div>
      </div>

      {/* Mode Button + Slider Track — strictly contained inside parent width */}
      <div className="flex items-center gap-3 min-w-0">
        <button
          type="button"
          disabled={!isPreview}
          onClick={onToggleSmart}
          aria-pressed={gainAuto}
          className={`min-h-[40px] px-3 rounded-[6px] border text-xs orc-display font-semibold orc-tabular whitespace-nowrap shrink-0 transition-colors disabled:opacity-45 disabled:cursor-not-allowed ${
            gainAuto
              ? 'border-[#5eff1a] bg-[#0b4416] text-[#6bff00] hover:bg-[#105c1e]'
              : 'border-[#ff9a2e] bg-[#2a1704] text-[#ffbe6b] hover:bg-[#3a2007]'
          }`}
        >
          {gainAuto ? 'SMART' : 'MANUAL'}
        </button>

        <div className="flex-1 min-w-0 space-y-1">
          <input
            type="range"
            min={minStep}
            max={maxStep}
            step={1}
            value={gainTenthDb}
            disabled={!isPreview}
            onChange={(e) => {
              const snapped = snapGainTenthDb(Number(e.target.value), gainStepsTenthDb);
              onSetGainTenthDb(snapped);
            }}
            aria-label="RF tuner gain in tenths of a decibel"
            className="w-full h-2 accent-[#6bff00] disabled:opacity-40 cursor-pointer"
          />
          <div className="flex items-center justify-between text-[10px] orc-tabular text-[#7c96aa]">
            <span>{(minStep / 10).toFixed(1)} dB</span>
            <span>25.4</span>
            <span>{(maxStep / 10).toFixed(1)} dB</span>
          </div>
        </div>
      </div>
    </div>
  );
};
