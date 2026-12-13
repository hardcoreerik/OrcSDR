import React, { useEffect, useRef, useState } from 'react';
import { AlertCircle, Eye, Home as HomeIcon, Maximize2, Minimize2, Sparkles } from 'lucide-react';
import type { ConnectionMode, DashboardId, FirmwareStatus } from '../types/orcsdr';
import { WATERFALL_PALETTES, waterfallRgb, type WaterfallPaletteId } from '../utils/waterfallPalettes';
import { dtDecayFactor, expSmoothingAlpha } from '../utils/spectrumFrameClock';

interface VisualizerDashboardPageProps {
  status: FirmwareStatus | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onNavigate: (id: DashboardId) => void;
}

// Mirrors all 12 native View enum entries in apps/orcsdr-tab5/ui/rf_visualizer_controls.hpp:8-23
type VizModeId =
  | 'spectrum'
  | 'waterfall'
  | 'phosphor'
  | 'spectrum3d'
  | 'occupancy'
  | 'peak_average'
  | 'polar'
  | 'channelizer'
  | 'constellation'
  | 'iqscope'
  | 'doppler'
  | 'audio_spectrogram';

interface VizModeSpec {
  id: VizModeId;
  label: string;
  supportedOn64BinHttp: boolean;
  requirementNote: string;
}

const VIZ_MODES: VizModeSpec[] = [
  { id: 'spectrum', label: 'SPECTRUM', supportedOn64BinHttp: true, requirementNote: 'Live 64-bin /api/spectrum' },
  { id: 'waterfall', label: 'WATERFALL', supportedOn64BinHttp: true, requirementNote: 'Live 64-bin /api/spectrum' },
  { id: 'phosphor', label: 'PHOSPHOR', supportedOn64BinHttp: true, requirementNote: 'Browser persistence decay on 64-bin FFT' },
  { id: 'spectrum3d', label: 'SPECTRUM 3D', supportedOn64BinHttp: true, requirementNote: 'Isometric ridgeline over 64-bin history' },
  { id: 'occupancy', label: 'OCCUPANCY', supportedOn64BinHttp: true, requirementNote: 'Browser threshold hit-rate per bin' },
  { id: 'peak_average', label: 'PEAK / AVG', supportedOn64BinHttp: true, requirementNote: 'Peak-hold + EMA average over 64 bins' },
  { id: 'polar', label: 'POLAR', supportedOn64BinHttp: true, requirementNote: 'Radial FFT magnitude plot (64 bins)' },
  { id: 'channelizer', label: 'CHANNELIZER', supportedOn64BinHttp: true, requirementNote: '8 sub-band energy meters from 64 bins' },
  { id: 'constellation', label: 'CONSTELLATION', supportedOn64BinHttp: false, requirementNote: 'Requires raw/filtered I/Q stream (not in /api/spectrum)' },
  { id: 'iqscope', label: 'IQ SCOPE', supportedOn64BinHttp: false, requirementNote: 'Requires time-domain I/Q stream (not in /api/spectrum)' },
  { id: 'doppler', label: 'DOPPLER', supportedOn64BinHttp: false, requirementNote: 'Requires high-res coherent carrier FFT (>64 bins)' },
  { id: 'audio_spectrogram', label: 'AUDIO SPEC', supportedOn64BinHttp: false, requirementNote: 'Requires PCM audio FFT tap (see ORCA stream)' },
];

export const VisualizerDashboardPage: React.FC<VisualizerDashboardPageProps> = ({
  status,
  connectionMode,
  binsRef,
  onNavigate,
}) => {
  const [mode, setMode] = useState<VizModeId>('phosphor');
  const [palette, setPalette] = useState<WaterfallPaletteId>('PLASMA');
  const [decay, setDecay] = useState(0.92);
  const [threshold, setThreshold] = useState(0.42);
  const [expanded, setExpanded] = useState(false);

  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const historyRef = useRef<number[][]>([]);
  const peakRef = useRef<Float32Array>(new Float32Array(64));
  const avgRef = useRef<Float32Array>(new Float32Array(64));
  const occHitsRef = useRef<Float32Array>(new Float32Array(64));
  const occTotalRef = useRef<number>(0);

  const modeSpec = VIZ_MODES.find((m) => m.id === mode) ?? VIZ_MODES[0];
  const receiving = (status?.receiving ?? false) && connectionMode !== 'disconnected';

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    if (!ctx) return;

    let rafId = 0;
    let lastMs = 0;

    const colorFor = (v: number): string => {
      const [r, g, b] = waterfallRgb(palette, v);
      return `rgb(${r},${g},${b})`;
    };

    const draw = (nowMs: number) => {
      if (document.hidden) {
        lastMs = nowMs;
        rafId = requestAnimationFrame(draw);
        return;
      }
      const dtMs = lastMs > 0 ? Math.min(50, Math.max(1, nowMs - lastMs)) : 16.6667;
      lastMs = nowMs;

      const w = canvas.width;
      const h = canvas.height;
      const bins = binsRef.current ?? new Float32Array(64);
      const n = bins.length;

      // Update derived histories only when receiving (dt-normalized for 60Hz/120Hz parity)
      if (receiving) {
        const snap = Array.from(bins);
        historyRef.current.unshift(snap);
        if (historyRef.current.length > 96) historyRef.current.pop();
        occTotalRef.current += 1;
        const peakDecay = dtDecayFactor(0.996, dtMs);
        const avgAlpha = expSmoothingAlpha(dtMs, 220);
        for (let i = 0; i < n; i++) {
          peakRef.current[i] = Math.max(bins[i], peakRef.current[i] * peakDecay);
          avgRef.current[i] += (bins[i] - avgRef.current[i]) * avgAlpha;
          if (bins[i] >= threshold) occHitsRef.current[i] += 1;
        }
      }

      if (mode === 'phosphor') {
        ctx.fillStyle = `rgba(6, 10, 16, ${(1 - decay).toFixed(3)})`;
        ctx.fillRect(0, 0, w, h);
      } else {
        ctx.fillStyle = '#060a10';
        ctx.fillRect(0, 0, w, h);
      }

      if (!modeSpec.supportedOn64BinHttp) {
        ctx.fillStyle = '#94a3b8';
        ctx.font = '14px monospace';
        ctx.textAlign = 'center';
        ctx.fillText(`${modeSpec.label}: UNAVAILABLE ON 64-BIN HTTP SPECTRUM`, w / 2, h / 2 - 12);
        ctx.fillStyle = '#64748b';
        ctx.font = '12px monospace';
        ctx.fillText(modeSpec.requirementNote, w / 2, h / 2 + 12);
        ctx.textAlign = 'left';
        rafId = requestAnimationFrame(draw);
        return;
      }

      if (!receiving) {
        ctx.fillStyle = '#64748b';
        ctx.font = '13px monospace';
        ctx.textAlign = 'center';
        ctx.fillText('RECEIVER IDLE OR DISCONNECTED — NO LIVE SPECTRUM FRAMES', w / 2, h / 2);
        ctx.textAlign = 'left';
        rafId = requestAnimationFrame(draw);
        return;
      }

      // Render chosen 64-bin mode cleanly
      if (mode === 'spectrum' || mode === 'phosphor') {
        ctx.strokeStyle = mode === 'phosphor' ? '#38bdf8' : '#22d3ee';
        ctx.lineWidth = mode === 'phosphor' ? 2.2 : 2;
        ctx.beginPath();
        for (let i = 0; i < n; i++) {
          const x = (i / (n - 1)) * w;
          const y = h - 24 - bins[i] * (h - 48);
          if (i === 0) ctx.moveTo(x, y);
          else ctx.lineTo(x, y);
        }
        ctx.stroke();
      } else if (mode === 'waterfall') {
        const rows = historyRef.current;
        const rowH = Math.max(2, h / Math.max(1, rows.length));
        for (let r = 0; r < rows.length; r++) {
          const row = rows[r];
          for (let i = 0; i < n; i++) {
            ctx.fillStyle = colorFor(row[i]);
            ctx.fillRect((i / n) * w, r * rowH, w / n + 1, rowH + 1);
          }
        }
      } else if (mode === 'spectrum3d') {
        const rows = historyRef.current.slice(0, 32);
        for (let r = rows.length - 1; r >= 0; r--) {
          const row = rows[r];
          const baseY = h - 20 - r * ((h - 110) / 32);
          ctx.strokeStyle = colorFor(1 - r / 32);
          ctx.lineWidth = 1.4;
          ctx.beginPath();
          for (let i = 0; i < n; i++) {
            const x = 30 + (i / (n - 1)) * (w - 60) + (r - 16) * 1.4;
            const y = baseY - row[i] * 78;
            if (i === 0) ctx.moveTo(x, y);
            else ctx.lineTo(x, y);
          }
          ctx.stroke();
        }
      } else if (mode === 'peak_average') {
        // Peak trace (amber) + Average trace (cyan) + Instant (emerald)
        const traces: Array<[Float32Array, string]> = [
          [peakRef.current, '#f59e0b'],
          [avgRef.current, '#22d3ee'],
          [bins, '#34d399'],
        ];
        for (const [arr, color] of traces) {
          ctx.strokeStyle = color;
          ctx.lineWidth = 1.8;
          ctx.beginPath();
          for (let i = 0; i < n; i++) {
            const x = (i / (n - 1)) * w;
            const y = h - 24 - arr[i] * (h - 48);
            if (i === 0) ctx.moveTo(x, y);
            else ctx.lineTo(x, y);
          }
          ctx.stroke();
        }
      } else if (mode === 'occupancy') {
        const denom = Math.max(1, occTotalRef.current);
        for (let i = 0; i < n; i++) {
          const frac = occHitsRef.current[i] / denom;
          const barH = frac * (h - 40);
          ctx.fillStyle = colorFor(frac);
          ctx.fillRect((i / n) * w + 1, h - 20 - barH, w / n - 2, barH);
        }
      } else if (mode === 'polar') {
        const cx = w / 2;
        const cy = h / 2;
        const maxR = Math.min(w, h) * 0.42;
        ctx.strokeStyle = '#1e293b';
        for (const frac of [0.33, 0.66, 1]) {
          ctx.beginPath();
          ctx.arc(cx, cy, maxR * frac, 0, Math.PI * 2);
          ctx.stroke();
        }
        ctx.strokeStyle = '#38bdf8';
        ctx.lineWidth = 2;
        ctx.beginPath();
        for (let i = 0; i <= n; i++) {
          const val = bins[i % n];
          const ang = (i / n) * Math.PI * 2 - Math.PI / 2;
          const r = 18 + val * (maxR - 18);
          const x = cx + Math.cos(ang) * r;
          const y = cy + Math.sin(ang) * r;
          if (i === 0) ctx.moveTo(x, y);
          else ctx.lineTo(x, y);
        }
        ctx.stroke();
      } else if (mode === 'channelizer') {
        const channels = 8;
        const per = n / channels;
        const pad = 16;
        const colW = (w - pad * (channels + 1)) / channels;
        for (let c = 0; c < channels; c++) {
          let peak = 0;
          for (let j = 0; j < per; j++) peak = Math.max(peak, bins[c * per + j]);
          const barH = peak * (h - 60);
          const x = pad + c * (colW + pad);
          ctx.fillStyle = colorFor(peak);
          ctx.fillRect(x, h - 36 - barH, colW, barH);
          ctx.fillStyle = '#94a3b8';
          ctx.font = '11px monospace';
          ctx.fillText(`CH ${c + 1}`, x + 4, h - 14);
        }
      }

      rafId = requestAnimationFrame(draw);
    };

    rafId = requestAnimationFrame(draw);
    return () => cancelAnimationFrame(rafId);
  }, [binsRef, mode, palette, decay, threshold, receiving, modeSpec]);

  return (
    <div className="mx-auto max-w-[1440px] space-y-4">
      <div className="rounded-lg border border-[#00bfff]/55 bg-black px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="flex h-10 w-10 items-center justify-center rounded-md border border-fuchsia-500/40 bg-fuchsia-500/15 text-fuchsia-300">
              <Sparkles className="h-5 w-5" />
            </div>
            <div>
              <div className="flex flex-wrap items-center gap-2">
                <h1 className="orc-pixel text-base font-bold tracking-wider text-slate-100">RF VISUALIZER</h1>
                <span className="rounded border border-fuchsia-500/40 bg-fuchsia-500/10 px-2 py-0.5 font-mono text-[10px] font-bold text-fuchsia-300">
                  12 NATIVE VIEWS · 8 LIVE ON 64-BIN HTTP
                </span>
                <span className="rounded border border-[#00bfff]/55 bg-black px-2 py-0.5 font-mono text-[10px] text-slate-300">
                  DISTINCT FROM RF LAB & DSP LAB
                </span>
              </div>
              <p className="mt-0.5 text-xs text-slate-400">
                Full-screen RF visualizer mirroring <code className="font-mono">rf_visualizer_controls.hpp</code>. Browser-side presentation on real 64-bin <code className="font-mono">/api/spectrum</code> frames — zero DSP offload claimed.
              </p>
            </div>
          </div>

          <div className="flex items-center gap-2">
            <button
              type="button"
              onClick={() => setExpanded((v) => !v)}
              className="flex items-center gap-1.5 rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 font-mono text-[11px] text-slate-200"
            >
              {expanded ? <Minimize2 className="h-3.5 w-3.5" /> : <Maximize2 className="h-3.5 w-3.5" />}
              {expanded ? 'COMPACT' : 'FULL HEIGHT'}
            </button>
            <button
              type="button"
              onClick={() => onNavigate('home')}
              className="flex items-center gap-1.5 rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 font-mono text-[11px] text-slate-300"
            >
              <HomeIcon className="h-3.5 w-3.5" />
              HOME
            </button>
          </div>
        </div>

        {/* 12 Native Mode Selector */}
        <div className="mt-3 flex flex-wrap gap-1.5 border-t border-[#00bfff]/55 pt-3">
          {VIZ_MODES.map((m) => (
            <button
              key={m.id}
              type="button"
              onClick={() => setMode(m.id)}
              className={`rounded border px-2.5 py-1 font-mono text-[11px] font-semibold transition ${
                mode === m.id
                  ? 'border-fuchsia-400 bg-fuchsia-500/20 text-fuchsia-100'
                  : m.supportedOn64BinHttp
                  ? 'border-[#00bfff]/55 bg-black text-slate-300 hover:border-[#00bfff]/55'
                  : 'border-[#00bfff]/55/70 bg-black text-slate-500'
              }`}
            >
              {m.label}
              {!m.supportedOn64BinHttp && ' · IQ/API'}
            </button>
          ))}
        </div>
      </div>

      {/* Main Canvas Stage */}
      <div className="rounded-lg border border-[#00bfff]/55 bg-black p-3">
        <div className="mb-2 flex flex-wrap items-center justify-between gap-2 font-mono text-[11px] text-slate-400">
          <div className="flex items-center gap-2">
            <Eye className="h-3.5 w-3.5 text-fuchsia-300" />
            <span>
              {modeSpec.label} · {status?.frequency_hz ? `${(status.frequency_hz / 1e6).toFixed(3)} MHz` : '---.--- MHz'} · Span{' '}
              {status?.span_hz ? `${(status.span_hz / 1000).toFixed(0)} kHz` : '—'}
            </span>
          </div>
          <div className="flex flex-wrap items-center gap-3">
            <label className="flex items-center gap-1.5">
              <span>PALETTE</span>
              <select
                value={palette}
                onChange={(e) => setPalette(e.target.value as WaterfallPaletteId)}
                className="rounded border border-[#00bfff]/55 bg-black px-2 py-0.5 text-[11px] text-slate-200"
              >
                {WATERFALL_PALETTES.map((p) => (
                  <option key={p} value={p}>
                    {p}
                  </option>
                ))}
              </select>
            </label>
            {mode === 'phosphor' && (
              <label className="flex items-center gap-1.5">
                <span>DECAY</span>
                <input
                  type="range"
                  min={0.75}
                  max={0.98}
                  step={0.01}
                  value={decay}
                  onChange={(e) => setDecay(Number(e.target.value))}
                  className="w-20 accent-fuchsia-400"
                />
              </label>
            )}
            {mode === 'occupancy' && (
              <label className="flex items-center gap-1.5">
                <span>THRESH</span>
                <input
                  type="range"
                  min={0.1}
                  max={0.9}
                  step={0.05}
                  value={threshold}
                  onChange={(e) => setThreshold(Number(e.target.value))}
                  className="w-20 accent-fuchsia-400"
                />
              </label>
            )}
          </div>
        </div>

        <canvas
          ref={canvasRef}
          width={1200}
          height={expanded ? 540 : 380}
          className="w-full rounded border border-[#00bfff]/55 bg-[#060a10]"
        />

        <div className="mt-2 flex items-start gap-2 font-mono text-[10px] text-slate-400">
          <AlertCircle className="mt-0.5 h-3.5 w-3.5 shrink-0 text-amber-400" />
          <span>
            Resolution disclosure: Current firmware <code className="font-mono">GET /api/spectrum</code> supplies 64 unsigned byte bins (max ~4 Hz poll). Constellation, IQ Scope, Doppler, and Audio Spectrogram require future higher-resolution FFT/IQ streaming endpoints and are honestly marked unavailable rather than synthesized.
          </span>
        </div>
      </div>
    </div>
  );
};
