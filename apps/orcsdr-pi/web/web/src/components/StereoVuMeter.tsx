import React, { useEffect, useRef, useState } from 'react';

// Mirrors apps/orcsdr-tab5/ui/fm_dashboard.cpp Stereo VU specification:
// - 14 segments, range -10..+20 pre-AGC programme dB
// - Instant attack, 20 dB/s smooth release, 1000 ms peak hold
// - Green (0..8), Yellow (9..11), Red (12..13)
const VU_SEGMENTS = 14;
const VU_FLOOR_DB = -10;
const VU_TOP_DB = 20;
const VU_RELEASE_DB_PER_S = 20;
const VU_PEAK_HOLD_MS = 1000;

interface VuChannelState {
  levelDb: number;
  peakDb: number;
  peakMs: number;
}

function segmentsLit(db: number): number {
  const norm = Math.max(0, Math.min(1, (db - VU_FLOOR_DB) / (VU_TOP_DB - VU_FLOOR_DB)));
  return Math.round(norm * VU_SEGMENTS);
}

function segmentColorClass(idx: number): string {
  if (idx >= VU_SEGMENTS - 2) return 'bg-[#ff3b3b]';
  if (idx >= VU_SEGMENTS - 5) return 'bg-[#ffd824]';
  return 'bg-[#6bff00]';
}

interface StereoVuMeterProps {
  leftDb: number;
  rightDb: number;
  muted?: boolean;
  compact?: boolean;
}

export const StereoVuMeter: React.FC<StereoVuMeterProps> = ({
  leftDb,
  rightDb,
  muted = false,
  compact = false,
}) => {
  const targetRef = useRef({ leftDb, rightDb });
  const stateRef = useRef<[VuChannelState, VuChannelState]>([
    { levelDb: -90, peakDb: -90, peakMs: 0 },
    { levelDb: -90, peakDb: -90, peakMs: 0 },
  ]);
  const [renderLevels, setRenderLevels] = useState({
    leftLit: 0,
    leftPeak: -1,
    rightLit: 0,
    rightPeak: -1,
  });

  useEffect(() => {
    targetRef.current = {
      leftDb: muted ? -90 : leftDb,
      rightDb: muted ? -90 : rightDb,
    };
  }, [leftDb, rightDb, muted]);

  useEffect(() => {
    let lastTime = performance.now();
    const timer = window.setInterval(() => {
      const now = performance.now();
      const dtS = Math.min(0.2, (now - lastTime) / 1000);
      lastTime = now;
      const fall = VU_RELEASE_DB_PER_S * dtS;

      const step = (ch: VuChannelState, inputDb: number) => {
        ch.levelDb = inputDb >= ch.levelDb ? inputDb : Math.max(inputDb, ch.levelDb - fall);
        if (ch.levelDb >= ch.peakDb) {
          ch.peakDb = ch.levelDb;
          ch.peakMs = now;
        } else if (now - ch.peakMs > VU_PEAK_HOLD_MS) {
          ch.peakDb = Math.max(ch.levelDb, ch.peakDb - fall);
        }
      };

      step(stateRef.current[0], targetRef.current.leftDb);
      step(stateRef.current[1], targetRef.current.rightDb);

      const leftLit = segmentsLit(stateRef.current[0].levelDb);
      const leftPeak = segmentsLit(stateRef.current[0].peakDb) - 1;
      const rightLit = segmentsLit(stateRef.current[1].levelDb);
      const rightPeak = segmentsLit(stateRef.current[1].peakDb) - 1;

      setRenderLevels((prev) =>
        prev.leftLit === leftLit &&
        prev.leftPeak === leftPeak &&
        prev.rightLit === rightLit &&
        prev.rightPeak === rightPeak
          ? prev
          : { leftLit, leftPeak, rightLit, rightPeak },
      );
    }, 50);

    return () => window.clearInterval(timer);
  }, []);

  const renderRow = (label: string, lit: number, peak: number, dbValue: number) => (
    <div className="flex items-center gap-2.5">
      <span className="w-4 text-xs font-bold orc-tabular text-[#e8eef4]">{label}</span>
      <div className="flex-1 grid grid-cols-14 gap-1" aria-label={`${label} channel VU meter`}>
        {Array.from({ length: VU_SEGMENTS }).map((_, i) => {
          const active = i < lit || i === peak;
          return (
            <div
              key={i}
              className={`${compact ? 'h-4' : 'h-6'} rounded-[2px] transition-colors duration-75 ${
                active ? segmentColorClass(i) : 'bg-[#162535]'
              }`}
            />
          );
        })}
      </div>
      <span className="w-12 text-right text-[11px] orc-tabular text-[#8fa6b8]">
        {muted || dbValue <= -80 ? '—' : `${dbValue >= 0 ? '+' : ''}${dbValue.toFixed(0)}`}
      </span>
    </div>
  );

  return (
    <div className="flex flex-col gap-2.5">
      {renderRow('L', renderLevels.leftLit, renderLevels.leftPeak, leftDb)}
      {renderRow('R', renderLevels.rightLit, renderLevels.rightPeak, rightDb)}
      <div className="flex justify-between pl-6 pr-14 text-[10px] orc-tabular text-[#6c869a]">
        <span>-10</span>
        <span>0</span>
        <span>+10</span>
        <span>+20</span>
      </div>
    </div>
  );
};
