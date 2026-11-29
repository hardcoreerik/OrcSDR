import React, { useEffect } from 'react';
import { ChevronLeft, ChevronRight, RotateCcw, X } from 'lucide-react';
import {
  LORA_REGIONS,
  formatLoraMhz,
  loraDefaultSlot,
  loraFrequencyHz,
  loraSlotCount,
} from '../../utils/loraRadio';

interface LoraChannelModalProps {
  open: boolean;
  regionIndex: number;
  slot: number;
  isSimulated: boolean;
  onClose: () => void;
  onRegionPrev: () => void;
  onRegionNext: () => void;
  onRegionSelect: (index: number) => void;
  onSlotPrev: () => void;
  onSlotNext: () => void;
  onSlotSelect: (slot: number) => void;
  onSlotDefault: () => void;
}

export const LoraChannelModal: React.FC<LoraChannelModalProps> = ({
  open,
  regionIndex,
  slot,
  isSimulated,
  onClose,
  onRegionPrev,
  onRegionNext,
  onRegionSelect,
  onSlotPrev,
  onSlotNext,
  onSlotSelect,
  onSlotDefault,
}) => {
  useEffect(() => {
    if (!open) return;
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === 'Escape') onClose();
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [open, onClose]);

  if (!open) return null;

  const safeIdx = Math.max(0, Math.min(regionIndex, LORA_REGIONS.length - 1));
  const region = LORA_REGIONS[safeIdx];
  const totalSlots = loraSlotCount(safeIdx);
  const defSlot = loraDefaultSlot(safeIdx);
  const activeSlot = Math.max(1, Math.min(slot, totalSlots));
  const freqHz = loraFrequencyHz(safeIdx, activeSlot);
  const isDefault = activeSlot === defSlot;

  return (
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-black/75 p-4 backdrop-blur-xs"
      role="dialog"
      aria-modal="true"
      aria-labelledby="lora-channel-modal-title"
      onClick={onClose}
    >
      <div
        className="w-full max-w-lg rounded-sm border border-[#29c7ff]/50 bg-[#08121e] shadow-2xl"
        onClick={(e) => e.stopPropagation()}
      >
        {/* Header mirroring lora_dashboard.cpp:854-879 */}
        <div className="flex items-center justify-between border-b border-[#29c7ff]/25 px-4 py-3">
          <div>
            <h2
              id="lora-channel-modal-title"
              className="orc-display text-base font-bold tracking-wider text-[#e8eef4]"
            >
              MESHTASTIC LONGFAST
            </h2>
            <p className="mt-0.5 text-xs text-[#8fa6b8] orc-tabular">
              SF11 · BW 250 kHz · CR 4/5 · PASSIVE RX ONLY
            </p>
          </div>
          <button
            type="button"
            onClick={onClose}
            aria-label="Close channel picker"
            className="flex h-10 w-10 items-center justify-center rounded-sm border border-[#29c7ff]/30 text-[#8fa6b8] transition hover:border-[#29c7ff] hover:text-[#e8eef4]"
          >
            <X className="h-4 w-4" />
          </button>
        </div>

        <div className="space-y-4 p-4">
          {/* REGION stepper + direct select (all 24 regions from lora_channel_control.cpp) */}
          <div className="rounded-sm border border-[#29c7ff]/20 bg-[#050c15] p-3">
            <div className="flex items-center justify-between text-[11px] uppercase tracking-wider text-[#8fa6b8]">
              <span>REGION ({safeIdx + 1} / {LORA_REGIONS.length})</span>
              <span className="orc-tabular">
                {formatLoraMhz(region.startHz)} – {formatLoraMhz(region.endHz)}
              </span>
            </div>
            <div className="mt-2 flex items-center gap-2">
              <button
                type="button"
                disabled={!isSimulated}
                onClick={onRegionPrev}
                aria-label="Previous region"
                className="flex h-11 w-11 shrink-0 items-center justify-center rounded-sm border border-[#29c7ff]/35 bg-[#0a1826] text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00] disabled:opacity-40 disabled:cursor-not-allowed"
              >
                <ChevronLeft className="h-5 w-5" />
              </button>
              <select
                aria-label="Select Meshtastic LongFast region"
                disabled={!isSimulated}
                value={safeIdx}
                onChange={(e) => onRegionSelect(Number(e.target.value))}
                className="h-11 min-w-0 flex-1 rounded-sm border border-[#29c7ff]/35 bg-[#071320] px-3 text-center text-sm font-semibold tracking-wider text-[#e8eef4] orc-tabular disabled:opacity-45 disabled:cursor-not-allowed"
              >
                {LORA_REGIONS.map((r, idx) => (
                  <option key={r.code} value={idx}>
                    {r.code} ({(r.startHz / 1e6).toFixed(2)}–{(r.endHz / 1e6).toFixed(2)} MHz)
                  </option>
                ))}
              </select>
              <button
                type="button"
                disabled={!isSimulated}
                onClick={onRegionNext}
                aria-label="Next region"
                className="flex h-11 w-11 shrink-0 items-center justify-center rounded-sm border border-[#29c7ff]/35 bg-[#0a1826] text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00] disabled:opacity-40 disabled:cursor-not-allowed"
              >
                <ChevronRight className="h-5 w-5" />
              </button>
            </div>
          </div>

          {/* SLOT stepper + range slider + default reset */}
          <div className="rounded-sm border border-[#29c7ff]/20 bg-[#050c15] p-3">
            <div className="flex items-center justify-between text-[11px] uppercase tracking-wider text-[#8fa6b8]">
              <span>CHANNEL SLOT</span>
              <span className="orc-tabular">
                DEFAULT SLOT {defSlot} OF {totalSlots}
              </span>
            </div>
            <div className="mt-2 flex items-center gap-2">
              <button
                type="button"
                disabled={!isSimulated}
                onClick={onSlotPrev}
                aria-label="Previous slot"
                className="flex h-11 w-11 shrink-0 items-center justify-center rounded-sm border border-[#29c7ff]/35 bg-[#0a1826] text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00] disabled:opacity-40 disabled:cursor-not-allowed"
              >
                <ChevronLeft className="h-5 w-5" />
              </button>
              <div className="flex h-11 flex-1 items-center justify-center rounded-sm border border-[#29c7ff]/25 bg-[#071320] px-3 text-sm font-bold text-[#e8eef4] orc-tabular">
                SLOT {activeSlot} / {totalSlots}
              </div>
              <button
                type="button"
                disabled={!isSimulated}
                onClick={onSlotNext}
                aria-label="Next slot"
                className="flex h-11 w-11 shrink-0 items-center justify-center rounded-sm border border-[#29c7ff]/35 bg-[#0a1826] text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00] disabled:opacity-40 disabled:cursor-not-allowed"
              >
                <ChevronRight className="h-5 w-5" />
              </button>
            </div>

            {totalSlots > 1 && (
              <div className="mt-3 flex items-center gap-3">
                <input
                  type="range"
                  min={1}
                  max={totalSlots}
                  disabled={!isSimulated}
                  value={activeSlot}
                  onChange={(e) => onSlotSelect(Number(e.target.value))}
                  aria-label="Channel slot slider"
                  className="h-2 flex-1 accent-[#6bff00] disabled:opacity-40"
                />
                <button
                  type="button"
                  onClick={onSlotDefault}
                  disabled={!isSimulated || isDefault}
                  className="inline-flex h-9 shrink-0 items-center gap-1.5 whitespace-nowrap rounded-sm border border-[#29c7ff]/35 bg-[#0a1826] px-2.5 text-xs font-medium text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00] disabled:opacity-40 disabled:cursor-not-allowed"
                >
                  <RotateCcw className="h-3.5 w-3.5" />
                  DEFAULT ({defSlot})
                </button>
              </div>
            )}
          </div>

          {/* Center frequency & default slot status (lora_dashboard.cpp:869-875) */}
          <div className="flex flex-wrap items-center justify-between gap-2 rounded-sm border border-[#29c7ff]/25 bg-[#06101a] px-3.5 py-3">
            <div>
              <div className="text-[11px] uppercase tracking-wider text-[#8fa6b8]">
                CENTER FREQUENCY
              </div>
              <div
                className={`mt-0.5 text-xl font-bold orc-tabular ${
                  isDefault ? 'text-[#6bff00]' : 'text-[#e8eef4]'
                }`}
              >
                {formatLoraMhz(freqHz)}
              </div>
            </div>
            <div className="text-right">
              <div
                className={`text-xs font-semibold tracking-wide orc-tabular ${
                  isDefault ? 'text-[#6bff00]' : 'text-[#ff9a2e]'
                }`}
              >
                {isDefault ? `DEFAULT SLOT ${defSlot}` : `CUSTOM SLOT ${activeSlot}`}
              </div>
              <div className="mt-0.5 text-[11px] text-[#8fa6b8]">
                {isSimulated
                  ? 'Preview simulation only (real firmware requires LoRa channel API)'
                  : 'Disabled on hardware — firmware LoRa channel API required'}
              </div>
            </div>
          </div>

          {/* Honest firmware protocol note */}
          <p className="text-[11px] leading-relaxed text-[#8fa6b8]">
            Region table mirrors <span className="orc-tabular text-[#c8d8e6]">lora_channel_control.cpp</span>{' '}
            (24 Meshtastic LongFast SF11/BW250 plans). On current firmware,{' '}
            <span className="orc-tabular text-[#c8d8e6]">open=lora</span> opens the saved channel, while{' '}
            <span className="orc-tabular text-[#c8d8e6]">POST /api/action tune=&lt;hz&gt;</span> routes through{' '}
            <span className="orc-tabular text-[#c8d8e6]">home_tune_to(hz, true)</span> and leaves{' '}
            <span className="orc-tabular text-[#c8d8e6]">RtlBand::lora</span>. In-band LoRa slot selection over
            LAN requires a firmware LoRa API (currently serial <span className="orc-tabular text-[#c8d8e6]">RTL_LORA_PLAN</span>).
          </p>
        </div>

        <div className="flex justify-end border-t border-[#29c7ff]/20 px-4 py-3">
          <button
            type="button"
            onClick={onClose}
            className="h-10 whitespace-nowrap rounded-sm border border-[#6bff00]/60 bg-[#6bff00]/15 px-5 text-xs font-bold tracking-wider text-[#6bff00] transition hover:bg-[#6bff00]/25"
          >
            CLOSE
          </button>
        </div>
      </div>
    </div>
  );
};
