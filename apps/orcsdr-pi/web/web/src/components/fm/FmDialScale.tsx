import React, { useMemo, useRef, useState } from 'react';
import {
  dialRatioToFreqHz,
  formatFmMhz,
  freqToDialRatio,
  type FmRegionSpec,
} from '../../utils/fmBroadcast';

export interface FmDialMarker {
  frequencyHz: number;
  label: string;
  kind: 'preset' | 'simulated';
}

interface FmDialScaleProps {
  frequencyHz: number;
  stepHz: number;
  spanHz: number;
  region: FmRegionSpec;
  presetsHz: number[];
  simulatedStations?: Array<{ frequency_hz: number; ps: string; pty: string }>;
  showMarkers?: boolean;
  disabled?: boolean;
  onTuneHz: (hz: number) => void;
}

export const FmDialScale: React.FC<FmDialScaleProps> = ({
  frequencyHz,
  stepHz,
  spanHz,
  region,
  presetsHz,
  simulatedStations = [],
  showMarkers = true,
  disabled = false,
  onTuneHz,
}) => {
  const trackRef = useRef<HTMLDivElement>(null);
  const [dragging, setDragging] = useState(false);
  const [hoverHz, setHoverHz] = useState<number | null>(null);
  const [hoverRatio, setHoverRatio] = useState<number | null>(null);

  const activeRatio = freqToDialRatio(frequencyHz, region);
  const spanWidthPct = Math.max(
    1.2,
    Math.min(25, (spanHz / Math.max(1, region.maxHz - region.minHz)) * 100),
  );

  // Build major (every 2 MHz) and minor (every 0.5 MHz) ticks across the region
  const ticks = useMemo(() => {
    const startMhz = Math.ceil((region.minHz / 1_000_000) * 2) / 2;
    const endMhz = Math.floor((region.maxHz / 1_000_000) * 2) / 2;
    const list: Array<{ mhz: number; ratio: number; major: boolean }> = [];
    for (let m = startMhz; m <= endMhz + 0.001; m += 0.5) {
      const hz = Math.round(m * 1_000_000);
      const ratio = freqToDialRatio(hz, region);
      const major = Math.abs(m - Math.round(m)) < 0.01 && Math.round(m) % 2 === 0;
      list.push({ mhz: Math.round(m * 10) / 10, ratio, major });
    }
    return list;
  }, [region]);

  // Merge preset markers and simulated carrier markers cleanly without overlapping duplicates
  const markers = useMemo<FmDialMarker[]>(() => {
    if (!showMarkers) return [];
    const out: FmDialMarker[] = [];
    const presetSet = new Set(presetsHz.map((hz) => Math.round(hz / 10_000)));
    for (const hz of presetsHz) {
      if (hz < region.minHz || hz > region.maxHz) continue;
      const st = simulatedStations.find((s) => Math.abs(s.frequency_hz - hz) < 15_000);
      out.push({
        frequencyHz: hz,
        label: st?.ps || formatFmMhz(hz),
        kind: 'preset',
      });
    }
    for (const st of simulatedStations) {
      if (st.frequency_hz < region.minHz || st.frequency_hz > region.maxHz) continue;
      if (presetSet.has(Math.round(st.frequency_hz / 10_000))) continue;
      out.push({
        frequencyHz: st.frequency_hz,
        label: st.ps,
        kind: 'simulated',
      });
    }
    return out;
  }, [presetsHz, simulatedStations, region, showMarkers]);

  const computeFromClientX = (clientX: number): { hz: number; ratio: number } | null => {
    const el = trackRef.current;
    if (!el) return null;
    const rect = el.getBoundingClientRect();
    const ratio = Math.max(0, Math.min(1, (clientX - rect.left) / Math.max(1, rect.width)));
    const hz = dialRatioToFreqHz(ratio, region, stepHz);
    return { hz, ratio: freqToDialRatio(hz, region) };
  };

  const handlePointerDown = (e: React.PointerEvent<HTMLDivElement>) => {
    if (disabled) return;
    e.currentTarget.setPointerCapture(e.pointerId);
    setDragging(true);
    const res = computeFromClientX(e.clientX);
    if (res) {
      setHoverHz(res.hz);
      setHoverRatio(res.ratio);
    }
  };

  const handlePointerMove = (e: React.PointerEvent<HTMLDivElement>) => {
    const res = computeFromClientX(e.clientX);
    if (!res) return;
    setHoverHz(res.hz);
    setHoverRatio(res.ratio);
  };

  const handlePointerUp = (e: React.PointerEvent<HTMLDivElement>) => {
    if (!dragging) return;
    setDragging(false);
    const res = computeFromClientX(e.clientX);
    if (res && !disabled) {
      onTuneHz(res.hz);
    }
  };

  const handlePointerLeave = () => {
    if (!dragging) {
      setHoverHz(null);
      setHoverRatio(null);
    }
  };

  const handleKeyDown = (e: React.KeyboardEvent<HTMLDivElement>) => {
    if (disabled) return;
    if (e.key === 'ArrowRight' || e.key === 'ArrowUp') {
      e.preventDefault();
      onTuneHz(Math.min(region.maxHz, frequencyHz + stepHz));
    } else if (e.key === 'ArrowLeft' || e.key === 'ArrowDown') {
      e.preventDefault();
      onTuneHz(Math.max(region.minHz, frequencyHz - stepHz));
    }
  };

  return (
    <div className="space-y-1.5 select-none">
      <div className="flex items-center justify-between gap-2 text-[11px] orc-tabular text-[#8fa6b8]">
        <span>
          FM Dial · {formatFmMhz(region.minHz)} – {formatFmMhz(region.maxHz)} MHz ({region.shortLabel})
        </span>
        <span className="text-[#d4e1ec]">
          {hoverHz !== null
            ? `Tune to ${formatFmMhz(hoverHz)} MHz`
            : 'Click or drag dial · ← / → to step'}
        </span>
      </div>

      {/* Interactive Calibrated Slide-Rule Track */}
      <div
        ref={trackRef}
        role="slider"
        tabIndex={disabled ? -1 : 0}
        aria-label="FM Broadcast Frequency Dial"
        aria-valuemin={region.minHz}
        aria-valuemax={region.maxHz}
        aria-valuenow={frequencyHz}
        aria-valuetext={`${formatFmMhz(frequencyHz)} MHz`}
        onPointerDown={handlePointerDown}
        onPointerMove={handlePointerMove}
        onPointerUp={handlePointerUp}
        onPointerCancel={() => setDragging(false)}
        onPointerLeave={handlePointerLeave}
        onKeyDown={handleKeyDown}
        className={`relative h-16 w-full rounded-[6px] bg-black border border-[#00bfff]/55 overflow-hidden ${
          disabled ? 'opacity-50 cursor-not-allowed' : 'cursor-crosshair'
        }`}
      >
        {/* Active RF Span Window */}
        <div
          className="pointer-events-none absolute top-0 bottom-0 bg-[#29c7ff]/10 border-x border-[#00bfff]/55"
          style={{
            left: `calc(${activeRatio * 100}% - ${spanWidthPct / 2}%)`,
            width: `${spanWidthPct}%`,
          }}
        />

        {/* Tick Ruler */}
        <div className="pointer-events-none absolute inset-x-0 bottom-0 h-8">
          {ticks.map((t) => (
            <div
              key={t.mhz}
              className="absolute bottom-0 -translate-x-1/2 flex flex-col items-center"
              style={{ left: `${t.ratio * 100}%` }}
            >
              {t.major && (
                <span className="text-[10px] orc-tabular text-[#7c96aa] mb-0.5 leading-none">
                  {t.mhz.toFixed(0)}
                </span>
              )}
              <div
                className={
                  t.major
                    ? 'w-px h-3 bg-[#29c7ff]/50'
                    : 'w-px h-1.5 bg-[#29c7ff]/20'
                }
              />
            </div>
          ))}
        </div>

        {/* Station & Preset Markers along Upper Track */}
        {markers.map((m) => {
          const r = freqToDialRatio(m.frequencyHz, region);
          const isTuned = Math.abs(m.frequencyHz - frequencyHz) < 15_000;
          const alignClass =
            r < 0.06
              ? 'translate-x-0 items-start'
              : r > 0.94
                ? '-translate-x-full items-end'
                : '-translate-x-1/2 items-center';
          return (
            <button
              key={`${m.kind}-${m.frequencyHz}`}
              type="button"
              disabled={disabled}
              onPointerDown={(e) => e.stopPropagation()}
              onClick={(e) => {
                e.stopPropagation();
                onTuneHz(m.frequencyHz);
              }}
              title={`${m.label} (${formatFmMhz(m.frequencyHz)} MHz) · ${
                m.kind === 'preset' ? 'Saved Preset' : 'Preview Station'
              }`}
              style={{ left: `${r * 100}%` }}
              className={`absolute top-1.5 px-1 py-0.5 flex flex-col group focus-visible:outline-1 ${alignClass}`}
            >
              <span
                className={`block w-1.5 h-1.5 rounded-full transition-transform group-hover:scale-125 ${
                  isTuned
                    ? 'bg-[#6bff00]'
                    : m.kind === 'preset'
                      ? 'bg-[#29c7ff]'
                      : 'bg-[#ff9a2e]/85'
                }`}
              />
              <span
                className={`hidden sm:block text-[9px] orc-tabular leading-tight mt-0.5 px-1 rounded-[2px] whitespace-nowrap ${
                  isTuned
                    ? 'text-[#6bff00] font-semibold bg-black/95'
                    : m.kind === 'preset'
                      ? 'text-[#9bdcf7]'
                      : 'text-[#a38b72] group-hover:text-[#ffc485]'
                }`}
              >
                {m.label}
              </span>
            </button>
          );
        })}

        {/* Hover Crosshair Probe */}
        {hoverRatio !== null && (
          <div
            className="pointer-events-none absolute top-0 bottom-0 w-px bg-white/40"
            style={{ left: `${hoverRatio * 100}%` }}
          />
        )}

        {/* Calibrated Active Tuning Needle */}
        <div
          className="pointer-events-none absolute top-0 bottom-0 -translate-x-1/2 flex flex-col items-center"
          style={{ left: `${activeRatio * 100}%` }}
        >
          <div className="w-2.5 h-1.5 bg-[#6bff00] rounded-b-[2px]" />
          <div className="w-[2px] flex-1 bg-[#6bff00]" />
        </div>
      </div>
    </div>
  );
};
