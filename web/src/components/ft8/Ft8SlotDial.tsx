import React, { useEffect, useState } from 'react';
import type { Ft8DecoderState, Ft8DigitalMode } from '../../types/orcsdr';
import { decoderStateName, slotClock, slotSecondsText } from '../../utils/ft8Geo';

interface Ft8SlotDialProps {
  mode: Ft8DigitalMode;
  clockValid: boolean;
  decoderState: Ft8DecoderState;
  candidateCount: number;
  lastSlotDecodes: number;
}

function decoderToneClass(state: Ft8DecoderState): string {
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

export const Ft8SlotDial: React.FC<Ft8SlotDialProps> = ({
  mode,
  clockValid,
  decoderState,
  candidateCount,
  lastSlotDecodes,
}) => {
  const [nowMs, setNowMs] = useState<number>(() => Date.now());

  // 10 Hz smooth countdown matching ft8_dashboard.cpp draw_slot_dial()
  useEffect(() => {
    const timer = window.setInterval(() => {
      setNowMs(Date.now());
    }, 100);
    return () => window.clearInterval(timer);
  }, []);

  const slot = slotClock(nowMs, mode);
  const progress = clockValid ? slot.elapsedMs / slot.periodMs : 0;
  const radius = 58;
  const circumference = 2 * Math.PI * radius;
  const dashOffset = circumference * (1 - progress);
  const slotSec = slotSecondsText(mode);

  return (
    <section className="orc-panel rounded-lg p-4 flex flex-col items-center justify-between gap-3 h-full">
      <div className="w-full flex items-center justify-between gap-2">
        <span className="orc-display text-xs sm:text-sm font-semibold tracking-wider text-[#29c7ff]">
          {slotSec} SECOND SLOT
        </span>
        <span className="text-[11px] orc-tabular text-[#7c96aa]">
          {slot.firstHalfMinute ? '00/15s' : '30/45s'}
        </span>
      </div>

      {/* Circular Slot Arc Dial matching draw_slot_dial() */}
      <div className="relative w-40 h-40 flex items-center justify-center my-1">
        <svg viewBox="0 0 140 140" className="w-full h-full -rotate-90" aria-hidden="true">
          <circle
            cx="70"
            cy="70"
            r={radius}
            fill="none"
            stroke="#243a4d"
            strokeWidth="7"
          />
          {clockValid && (
            <circle
              cx="70"
              cy="70"
              r={radius}
              fill="none"
              stroke={decoderState === 'decoding' ? '#ffe633' : '#6bff00'}
              strokeWidth="7"
              strokeDasharray={circumference}
              strokeDashoffset={dashOffset}
              strokeLinecap="butt"
            />
          )}
        </svg>
        <div className="absolute inset-0 flex flex-col items-center justify-center text-center">
          <span className="text-4xl font-bold orc-tabular text-white leading-none">
            {clockValid ? (slot.remainingMs / 1000).toFixed(1) : '--.-'}
          </span>
          <span className="mt-1 text-xs text-[#8fa6b8]">seconds</span>
        </div>
      </div>

      {/* Decoder Status & Last Slot Summary matching ft8_dashboard.cpp:612-618 */}
      <div className="w-full space-y-2.5 text-center">
        <div>
          <div className={`orc-display text-base font-bold tracking-wider ${decoderToneClass(decoderState)}`}>
            {decoderStateName(decoderState)}
          </div>
          <div className="text-xs orc-tabular text-[#d4e1ec] mt-0.5">
            {candidateCount} candidates
          </div>
        </div>
        <div className="pt-2.5 border-t border-[#00bcff]/20 flex items-center justify-between text-xs orc-tabular">
          <span className="text-[#8fa6b8]">LAST SLOT</span>
          <span className="font-semibold text-[#6bff00]">{lastSlotDecodes} decoded</span>
        </div>
      </div>
    </section>
  );
};
