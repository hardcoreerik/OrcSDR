import React, { useState } from 'react';

export interface TelemetryPoint {
  timeLabel: string;
  signalDbfs: number;
  dspPercent: number | null;
}

interface FmSignalSparklineProps {
  points: TelemetryPoint[];
}

export const FmSignalSparkline: React.FC<FmSignalSparklineProps> = ({ points }) => {
  const [hoverIdx, setHoverIdx] = useState<number | null>(null);

  const width = 1000;
  const height = 112;
  const padX = 4;
  const padY = 10;
  const plotW = width - padX * 2;
  const plotH = height - padY * 2;

  const hasData = points.length >= 2;
  const activePoint =
    hoverIdx !== null && points[hoverIdx]
      ? points[hoverIdx]
      : points[points.length - 1] ?? null;

  const buildPath = (getVal: (p: TelemetryPoint) => number | null, min: number, max: number) => {
    const segments: string[] = [];
    points.forEach((p, idx) => {
      const v = getVal(p);
      if (v === null || !Number.isFinite(v)) return;
      const x = padX + (idx / Math.max(1, points.length - 1)) * plotW;
      const norm = Math.max(0, Math.min(1, (v - min) / Math.max(1, max - min)));
      const y = padY + (1 - norm) * plotH;
      segments.push(`${segments.length === 0 ? 'M' : 'L'} ${x.toFixed(1)} ${y.toFixed(1)}`);
    });
    return segments.join(' ');
  };

  const signalPath = hasData ? buildPath((p) => p.signalDbfs, -80, 0) : '';
  const dspPath = hasData ? buildPath((p) => p.dspPercent, 0, 100) : '';

  const handleMouseMove = (e: React.MouseEvent<SVGSVGElement>) => {
    if (!hasData) return;
    const rect = e.currentTarget.getBoundingClientRect();
    const ratio = Math.max(0, Math.min(1, (e.clientX - rect.left) / Math.max(1, rect.width)));
    setHoverIdx(Math.round(ratio * (points.length - 1)));
  };

  const probeX =
    hoverIdx !== null && hasData
      ? padX + (hoverIdx / Math.max(1, points.length - 1)) * plotW
      : null;

  return (
    <div className="space-y-2">
      <div className="flex flex-wrap items-center justify-between gap-2 text-xs">
        <div className="flex items-center gap-3">
          <span className="orc-display font-semibold tracking-wider text-[#29c7ff]">
            SESSION SIGNAL &amp; DSP TREND
          </span>
          <span className="text-[11px] text-[#7c96aa]">
            Browser ring buffer · {points.length}/60 samples
          </span>
        </div>
        {activePoint && (
          <div className="flex items-center gap-3 orc-tabular text-[11px]">
            <span className="text-[#8fa6b8]">{activePoint.timeLabel}</span>
            <span className="text-[#6bff00]">RF {activePoint.signalDbfs.toFixed(1)} dBFS</span>
            <span className="text-[#29c7ff]">
              DSP {activePoint.dspPercent !== null ? `${activePoint.dspPercent}%` : 'N/A'}
            </span>
          </div>
        )}
      </div>

      <div className="rounded border border-[#00bfff]/45 bg-black p-2">
        {hasData ? (
          <svg
            viewBox={`0 0 ${width} ${height}`}
            preserveAspectRatio="none"
            className="w-full h-28 cursor-crosshair block"
            role="img"
            aria-label="Rolling FM RF signal and DSP load trend chart"
            onMouseMove={handleMouseMove}
            onMouseLeave={() => setHoverIdx(null)}
          >
            {/* Horizontal grid lines */}
            {[0.25, 0.5, 0.75].map((f) => {
              const y = padY + f * plotH;
              return (
                <line
                  key={f}
                  x1={padX}
                  y1={y}
                  x2={width - padX}
                  y2={y}
                  stroke="rgba(41, 199, 255, 0.12)"
                  strokeWidth="1"
                />
              );
            })}

            {/* DSP Load Line (Cyan dashed) */}
            {dspPath && (
              <path
                d={dspPath}
                fill="none"
                stroke="#29c7ff"
                strokeWidth="1.5"
                strokeDasharray="4 3"
              />
            )}

            {/* Signal dBFS Line (Phosphor green solid) */}
            {signalPath && (
              <path
                d={signalPath}
                fill="none"
                stroke="#6bff00"
                strokeWidth="2"
              />
            )}

            {/* Hover crosshair */}
            {probeX !== null && (
              <line
                x1={probeX}
                y1={padY}
                x2={probeX}
                y2={height - padY}
                stroke="rgba(255, 255, 255, 0.45)"
                strokeWidth="1"
              />
            )}
          </svg>
        ) : (
          <div className="h-28 flex items-center justify-center text-xs text-[#7c96aa] orc-tabular">
            Collecting live /api/status telemetry samples…
          </div>
        )}
      </div>

      <div className="flex flex-wrap items-center justify-between gap-2 text-[11px] orc-tabular text-[#7c96aa]">
        <span>Solid green: RF Signal (−80 to 0 dBFS) · Dashed cyan: DSP Max Time (0–100%)</span>
        <span>Pauses automatically when browser tab is hidden</span>
      </div>
    </div>
  );
};
