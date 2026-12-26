import React, { useEffect, useRef } from 'react';
import type { SstvAudioCombPayload, SstvDemod, SstvSessionState } from '../../types/orcsdr';
import { SSTV_MAX_HZ, SSTV_MIN_HZ } from './SstvFreqKeypadModal';

/**
 * Exact port of apps/orcsdr-tab5/ui/sstv_tune.cpp::palette565 (teal -> amber -> white).
 */
export function sstvPaletteRgb(level: number): [number, number, number] {
  const v = Math.max(0, Math.min(255, Math.round(level)));
  if (v < 85) {
    const t = v / 85;
    return [0, Math.round(12 + t * 48), Math.round(20 + t * 68)];
  }
  if (v < 170) {
    const t = (v - 85) / 85;
    return [Math.round(t * 55), Math.round(60 + t * 135), Math.round(88 + t * 90)];
  }
  if (v < 230) {
    const t = (v - 170) / 60;
    return [
      Math.round(55 + t * 200),
      Math.round(195 - t * 27),
      Math.round(178 - t * 150),
    ];
  }
  const t = (v - 230) / 25;
  return [255, Math.round(168 + t * 87), Math.round(28 + t * 227)];
}

/**
 * Exact port of apps/orcsdr-tab5/ui/sstv_tune.cpp::from_touch.
 */
export function fromTouchHz(
  relX: number,
  centerHz: number,
  spanHz: number,
  stepHz: number,
): number {
  const clampedRel = Math.max(0, Math.min(1, relX));
  const raw = centerHz + (clampedRel - 0.5) * spanHz;
  const snapped = stepHz > 0 ? Math.round(raw / stepHz) * stepHz : Math.round(raw);
  return Math.max(SSTV_MIN_HZ, Math.min(SSTV_MAX_HZ, snapped));
}

interface SstvRfSpectrumWaterfallProps {
  binsRef: React.MutableRefObject<Float32Array>;
  centerHz: number;
  spanHz: number;
  stepHz: number;
  demod: SstvDemod;
  disabled?: boolean;
  simulated?: boolean;
  onTapTuneHz?: (hz: number) => void;
}

export const SstvRfSpectrumWaterfall: React.FC<SstvRfSpectrumWaterfallProps> = ({
  binsRef,
  centerHz,
  spanHz,
  stepHz,
  demod,
  disabled = false,
  simulated = false,
  onTapTuneHz,
}) => {
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const wfHistoryRef = useRef<Uint8Array[]>([]);

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    let rafId = 0;
    let lastHistPushMs = 0;

    const draw = (nowMs: number) => {
      rafId = window.requestAnimationFrame(draw);
      if (document.hidden) return;

      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const cssW = canvas.clientWidth || 560;
      const cssH = canvas.clientHeight || 200;
      const w = Math.max(120, Math.floor(cssW * dpr));
      const h = Math.max(100, Math.floor(cssH * dpr));
      if (canvas.width !== w || canvas.height !== h) {
        canvas.width = w;
        canvas.height = h;
      }
      const ctx = canvas.getContext('2d');
      if (!ctx) return;

      const bins = binsRef.current;
      const n = bins.length || 64;
      const row = new Uint8Array(n);
      for (let i = 0; i < n; i++) {
        row[i] = Math.max(0, Math.min(255, Math.round((bins[i] ?? 0) * 255)));
      }
      const hist = wfHistoryRef.current;
      const maxRows = 72;
      if (nowMs - lastHistPushMs >= 33 || hist.length === 0) {
        lastHistPushMs = nowMs;
        hist.unshift(row);
        if (hist.length > maxRows) hist.length = maxRows;
      } else {
        hist[0] = row;
      }

      ctx.fillStyle = '#000000';
      ctx.fillRect(0, 0, w, h);

      const specH = Math.floor(h * 0.38);
      const wfY = specH + 1;
      const wfH = h - wfY;

      // Subtle spectrum grid
      ctx.strokeStyle = '#182430';
      ctx.lineWidth = Math.max(1, dpr * 0.75);
      for (let g = 1; g <= 3; g++) {
        const y = Math.floor((specH * g) / 4) + 0.5;
        ctx.beginPath();
        ctx.moveTo(0, y);
        ctx.lineTo(w, y);
        ctx.stroke();
      }
      for (let g = 1; g <= 3; g++) {
        const x = Math.floor((w * g) / 4) + 0.5;
        ctx.beginPath();
        ctx.moveTo(x, 0);
        ctx.lineTo(x, h);
        ctx.stroke();
      }

      // RF spectrum filled trace
      ctx.beginPath();
      ctx.moveTo(0, specH);
      for (let i = 0; i < n; i++) {
        const x = (i / Math.max(1, n - 1)) * w;
        const y = specH - Math.max(2, (row[i] / 255) * (specH - 6 * dpr));
        ctx.lineTo(x, y);
      }
      ctx.lineTo(w, specH);
      ctx.closePath();
      const grad = ctx.createLinearGradient(0, 0, 0, specH);
      grad.addColorStop(0, 'rgba(44, 207, 255, 0.42)');
      grad.addColorStop(1, 'rgba(44, 207, 255, 0.06)');
      ctx.fillStyle = grad;
      ctx.fill();

      ctx.beginPath();
      for (let i = 0; i < n; i++) {
        const x = (i / Math.max(1, n - 1)) * w;
        const y = specH - Math.max(2, (row[i] / 255) * (specH - 6 * dpr));
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = '#2ccfff';
      ctx.lineWidth = Math.max(1.2, 1.5 * dpr);
      ctx.stroke();

      // Divider
      ctx.fillStyle = '#23303d';
      ctx.fillRect(0, specH, w, 1);

      // Scrolling waterfall rows using exact sstv_tune::palette565
      const rowStep = wfH / maxRows;
      const colW = w / n;
      for (let r = 0; r < hist.length; r++) {
        const line = hist[r];
        const y0 = wfY + r * rowStep;
        const rh = Math.ceil(rowStep) + 1;
        for (let b = 0; b < n; b++) {
          const [rr, gg, bb] = sstvPaletteRgb(line[b]);
          ctx.fillStyle = `rgb(${rr},${gg},${bb})`;
          ctx.fillRect(Math.floor(b * colW), Math.floor(y0), Math.ceil(colW) + 1, rh);
        }
      }

      // Passband overlays matching sstv_dashboard.cpp:785-810
      const cx = w * 0.5;
      const safeSpan = Math.max(10_000, spanHz);
      if (demod === 'NFM') {
        const dx = Math.max(3 * dpr, (6_000 / safeSpan) * w);
        ctx.fillStyle = 'rgba(44, 207, 255, 0.14)';
        ctx.fillRect(cx - dx, 0, dx * 2, h);
        ctx.strokeStyle = 'rgba(44, 207, 255, 0.75)';
        ctx.lineWidth = Math.max(1, dpr);
        ctx.beginPath();
        ctx.moveTo(cx - dx, 0);
        ctx.lineTo(cx - dx, h);
        ctx.moveTo(cx + dx, 0);
        ctx.lineTo(cx + dx, h);
        ctx.stroke();
      } else if (demod === 'USB') {
        const dx = Math.max(3 * dpr, (2_700 / safeSpan) * w);
        ctx.fillStyle = 'rgba(107, 255, 66, 0.16)';
        ctx.fillRect(cx, 0, dx, h);
        ctx.strokeStyle = 'rgba(107, 255, 66, 0.8)';
        ctx.lineWidth = Math.max(1, dpr);
        ctx.beginPath();
        ctx.moveTo(cx + dx, 0);
        ctx.lineTo(cx + dx, h);
        ctx.stroke();
      } else {
        const dx = Math.max(3 * dpr, (2_700 / safeSpan) * w);
        ctx.fillStyle = 'rgba(107, 255, 66, 0.16)';
        ctx.fillRect(cx - dx, 0, dx, h);
        ctx.strokeStyle = 'rgba(107, 255, 66, 0.8)';
        ctx.lineWidth = Math.max(1, dpr);
        ctx.beginPath();
        ctx.moveTo(cx - dx, 0);
        ctx.lineTo(cx - dx, h);
        ctx.stroke();
      }

      // Center amber cursor
      ctx.strokeStyle = '#ffa400';
      ctx.lineWidth = Math.max(1.2, 1.4 * dpr);
      ctx.beginPath();
      ctx.moveTo(cx, 0);
      ctx.lineTo(cx, h);
      ctx.stroke();
    };

    rafId = window.requestAnimationFrame(draw);
    return () => window.cancelAnimationFrame(rafId);
  }, [binsRef, demod, spanHz]);

  const handleClick = (e: React.MouseEvent<HTMLCanvasElement>) => {
    if (disabled || !onTapTuneHz) return;
    const rect = e.currentTarget.getBoundingClientRect();
    if (rect.width <= 0) return;
    const relX = (e.clientX - rect.left) / rect.width;
    onTapTuneHz(fromTouchHz(relX, centerHz, spanHz, stepHz));
  };

  const leftMhz = ((centerHz - spanHz / 2) / 1_000_000).toFixed(3);
  const centerMhz = (centerHz / 1_000_000).toFixed(5);
  const rightMhz = ((centerHz + spanHz / 2) / 1_000_000).toFixed(3);

  return (
    <div className="border border-[#00bfff]/55 bg-black">
      <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#00bfff]/55 bg-black px-3 py-1.5 font-mono text-[11px]">
        <span className="font-bold tracking-wider text-white">
          RF SPECTRUM &amp; WATERFALL · {(spanHz / 1000).toFixed(0)} kHz SPAN
        </span>
        <span className="text-[#8c8e8c]">
          {disabled
            ? 'READ-ONLY VIEW'
            : simulated
              ? 'TAP SPECTRUM TO TUNE (SIM)'
              : 'TAP SPECTRUM TO TUNE'}
        </span>
      </div>
      <div className="relative h-44 w-full sm:h-52">
        <canvas
          ref={canvasRef}
          onClick={handleClick}
          className={`h-full w-full block ${disabled ? 'cursor-default' : 'cursor-crosshair'}`}
        />
      </div>
      <div className="flex items-center justify-between border-t border-[#00bfff]/55 bg-black px-3 py-1 font-mono text-[10px] tabular-nums text-[#8c8e8c]">
        <span>{leftMhz} MHz</span>
        <span className="font-bold text-[#ffa400]">{centerMhz} MHz ({demod})</span>
        <span>{rightMhz} MHz</span>
      </div>
    </div>
  );
};

interface SstvAudioCombCanvasProps {
  comb: SstvAudioCombPayload | null;
  rails: boolean;
  sessionState: SstvSessionState;
  hardwareMode?: boolean;
}

const GUIDE_RAILS = [
  { hz: 1200, label: '1200 SYNC', color: '#ffa400' },
  { hz: 1500, label: '1500 BLK', color: '#8c8e8c' },
  { hz: 1900, label: '1900 VIS', color: '#2ccfff' },
  { hz: 2300, label: '2300 WHT', color: '#6bff42' },
] as const;

export const SstvAudioCombCanvas: React.FC<SstvAudioCombCanvasProps> = ({
  comb,
  rails,
  sessionState,
  hardwareMode = false,
}) => {
  const canvasRef = useRef<HTMLCanvasElement | null>(null);

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const cssW = canvas.clientWidth || 560;
    const cssH = canvas.clientHeight || 150;
    const w = Math.max(120, Math.floor(cssW * dpr));
    const h = Math.max(80, Math.floor(cssH * dpr));
    if (canvas.width !== w || canvas.height !== h) {
      canvas.width = w;
      canvas.height = h;
    }
    const ctx = canvas.getContext('2d');
    if (!ctx) return;

    ctx.fillStyle = '#000000';
    ctx.fillRect(0, 0, w, h);

    const lowHz = comb?.low_hz ?? 700;
    const highHz = comb?.high_hz ?? 2700;
    const span = Math.max(100, highHz - lowHz);

    if (comb && comb.data.length > 0) {
      const numRows = comb.data.length;
      const numBins = comb.bins || comb.data[0].length || 86;
      const rowH = h / numRows;
      const binW = w / numBins;
      for (let r = 0; r < numRows; r++) {
        const line = comb.data[r];
        const y0 = Math.floor(r * rowH);
        const rh = Math.ceil(rowH) + 1;
        for (let b = 0; b < numBins; b++) {
          const [rr, gg, bb] = sstvPaletteRgb(line[b] ?? 0);
          ctx.fillStyle = `rgb(${rr},${gg},${bb})`;
          ctx.fillRect(Math.floor(b * binW), y0, Math.ceil(binW) + 1, rh);
        }
      }
    } else {
      ctx.fillStyle = '#8c8e8c';
      ctx.font = `${Math.round(12 * dpr)}px ui-monospace, SFMono-Regular, Menlo, monospace`;
      ctx.textAlign = 'center';
      ctx.fillText(
        hardwareMode
          ? 'AUDIO COMB API PENDING ON FIRMWARE (700-2700 Hz)'
          : 'WAITING FOR AUDIO COMB DATA',
        w / 2,
        h / 2,
      );
    }

    if (rails) {
      ctx.save();
      ctx.setLineDash([4 * dpr, 4 * dpr]);
      ctx.lineWidth = Math.max(1, dpr);
      for (const rail of GUIDE_RAILS) {
        const x = ((rail.hz - lowHz) / span) * w;
        ctx.strokeStyle = rail.color;
        ctx.beginPath();
        ctx.moveTo(x, 0);
        ctx.lineTo(x, h);
        ctx.stroke();
      }
      ctx.restore();
    }

    // Solid white measured sync tone line (sstv_dashboard.cpp:872)
    if (comb && comb.sync_tone_hz > lowHz && comb.sync_tone_hz < highHz) {
      const sx = ((comb.sync_tone_hz - lowHz) / span) * w;
      ctx.strokeStyle = '#ffffff';
      ctx.lineWidth = Math.max(1.5, 1.8 * dpr);
      ctx.beginPath();
      ctx.moveTo(sx, 0);
      ctx.lineTo(sx, h);
      ctx.stroke();
    }
  }, [comb, rails, hardwareMode]);

  const borderClass =
    sessionState === 'receiving' || sessionState === 'provisional_lock'
      ? 'border-[#6bff42]'
      : sessionState === 'vis_acquisition' || sessionState === 'sync_analysis'
        ? 'border-[#2ccfff]'
        : sessionState === 'loss_recovery'
          ? 'border-[#ffa400]'
          : 'border-[#2b4d78]';

  return (
    <div className={`border-2 bg-black ${borderClass}`}>
      <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#00bfff]/55 bg-black px-3 py-1.5 font-mono text-[11px]">
        <span className="font-bold tracking-wider text-white">
          AUDIO SYNC COMB · 700 - 2700 Hz
        </span>
        <span className="tabular-nums text-[#8c8e8c]">
          {comb && comb.sync_tone_hz > 0
            ? `MEASURED SYNC: ${comb.sync_tone_hz.toFixed(0)} Hz`
            : 'SYNC TARGET: 1200 Hz'}
        </span>
      </div>
      <div className="relative h-36 w-full sm:h-40">
        <canvas ref={canvasRef} className="block h-full w-full" />
      </div>
      <div className="flex flex-wrap items-center justify-between gap-2 border-t border-[#00bfff]/55 bg-black px-3 py-1 font-mono text-[10px] tabular-nums">
        <span className="text-[#8c8e8c]">700 Hz</span>
        <div className="flex flex-wrap items-center gap-3">
          {GUIDE_RAILS.map((r) => (
            <span key={r.hz} style={{ color: rails ? r.color : '#555c66' }}>
              {r.label}
            </span>
          ))}
        </div>
        <span className="text-[#8c8e8c]">2700 Hz</span>
      </div>
    </div>
  );
};
