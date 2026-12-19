import React, { useEffect, useRef } from 'react';
import { waterfallColorRgb } from '../../utils/loraRadio';
import { expSmoothingAlpha } from '../../utils/spectrumFrameClock';

interface LoraSpectrumWaterfallProps {
  binsRef: React.MutableRefObject<Float32Array>;
  frequencyHz: number;
  spanHz: number;
  bandwidthHz: number;
  paletteIndex: number;
  speedIndex: number;
  monitoring: boolean;
  spectrumOnly?: boolean;
  heightClassName?: string;
}

function formatMhzLabel(hz: number): string {
  return (hz / 1_000_000).toFixed(3);
}

export const LoraSpectrumWaterfall: React.FC<LoraSpectrumWaterfallProps> = ({
  binsRef,
  frequencyHz,
  spanHz,
  bandwidthHz,
  paletteIndex,
  speedIndex,
  monitoring,
  spectrumOnly = false,
  heightClassName = 'h-[260px] sm:h-[310px] lg:h-[340px]',
}) => {
  const containerRef = useRef<HTMLDivElement | null>(null);
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const wfCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const smoothedRef = useRef<Float32Array>(new Float32Array(64));

  // Keep latest props accessible inside rAF loop without restarting canvas
  const propsRef = useRef({
    frequencyHz,
    spanHz,
    bandwidthHz,
    paletteIndex,
    speedIndex,
    monitoring,
    spectrumOnly,
  });
  propsRef.current = {
    frequencyHz,
    spanHz,
    bandwidthHz,
    paletteIndex,
    speedIndex,
    monitoring,
    spectrumOnly,
  };

  useEffect(() => {
    const container = containerRef.current;
    const canvas = canvasRef.current;
    if (!container || !canvas) return;

    const wfCanvas = document.createElement('canvas');
    wfCanvasRef.current = wfCanvas;

    const syncSize = () => {
      const rect = container.getBoundingClientRect();
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const w = Math.max(240, Math.floor(rect.width));
      const h = Math.max(120, Math.floor(rect.height));

      if (canvas.width !== Math.floor(w * dpr) || canvas.height !== Math.floor(h * dpr)) {
        canvas.width = Math.floor(w * dpr);
        canvas.height = Math.floor(h * dpr);
      }

      const wfH = Math.max(40, Math.floor(h * 0.56));
      if (wfCanvas.width !== w || wfCanvas.height !== wfH) {
        const prev = document.createElement('canvas');
        prev.width = wfCanvas.width || w;
        prev.height = wfCanvas.height || wfH;
        const prevCtx = prev.getContext('2d');
        if (prevCtx && wfCanvas.width > 0 && wfCanvas.height > 0) {
          prevCtx.drawImage(wfCanvas, 0, 0);
        }
        wfCanvas.width = w;
        wfCanvas.height = wfH;
        const wfCtx = wfCanvas.getContext('2d');
        if (wfCtx) {
          wfCtx.fillStyle = '#04080f';
          wfCtx.fillRect(0, 0, w, wfH);
          if (prev.width > 0 && prev.height > 0) {
            wfCtx.drawImage(prev, 0, 0, w, wfH);
          }
        }
      }
    };

    syncSize();
    const ro = new ResizeObserver(syncSize);
    ro.observe(container);

    let rafId = 0;
    let lastDrawMs = 0;

    const draw = (nowMs: number) => {
      rafId = window.requestAnimationFrame(draw);
      if (document.hidden) {
        lastDrawMs = nowMs;
        return;
      }
      const dtMs = lastDrawMs > 0 ? Math.min(50, Math.max(1, nowMs - lastDrawMs)) : 16.6667;
      lastDrawMs = nowMs;

      const ctx = canvas.getContext('2d');
      if (!ctx) return;

      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const w = Math.floor(canvas.width / dpr);
      const h = Math.floor(canvas.height / dpr);
      const {
        frequencyHz: freq,
        spanHz: span,
        bandwidthHz: bw,
        paletteIndex: palIdx,
        speedIndex: spdIdx,
        monitoring: isMon,
        spectrumOnly: specOnly,
      } = propsRef.current;

      ctx.save();
      ctx.scale(dpr, dpr);

      // Background
      ctx.fillStyle = '#040911';
      ctx.fillRect(0, 0, w, h);

      const bins = binsRef.current;
      const smooth = smoothedRef.current;
      const alpha = expSmoothingAlpha(dtMs, 28);
      for (let i = 0; i < 64; i++) {
        const target = isMon ? (bins[i] ?? 0.08) : 0.05;
        smooth[i] += (target - smooth[i]) * alpha;
      }

      const scaleH = 18;
      const specTop = scaleH + 2;
      const specH = specOnly ? h - specTop - 4 : Math.max(58, Math.floor((h - specTop) * 0.4));
      const wfTop = specTop + specH + 4;
      const wfH = h - wfTop - 2;

      // Top frequency scale (left / center / right MHz matching lora_dashboard.cpp:976-983)
      const safeSpan = Math.max(100000, span);
      const leftHz = freq - safeSpan / 2;
      const rightHz = freq + safeSpan / 2;
      ctx.font = '11px "JetBrains Mono", ui-monospace, monospace';
      ctx.fillStyle = '#8fa6b8';
      ctx.textBaseline = 'top';
      ctx.textAlign = 'left';
      ctx.fillText(`${formatMhzLabel(leftHz)} MHz`, 6, 3);
      ctx.textAlign = 'center';
      ctx.fillStyle = '#e8eef4';
      ctx.fillText(`${formatMhzLabel(freq)} MHz`, w / 2, 3);
      ctx.textAlign = 'right';
      ctx.fillStyle = '#8fa6b8';
      ctx.fillText(`${formatMhzLabel(rightHz)} MHz`, w - 6, 3);

      // Spectrum panel box + 5x4 grid (lora_dashboard.cpp:986-991)
      ctx.fillStyle = '#050c16';
      ctx.fillRect(0, specTop, w, specH);

      ctx.strokeStyle = 'rgba(41, 199, 255, 0.14)';
      ctx.lineWidth = 1;
      for (let g = 1; g < 5; g++) {
        const gx = Math.round((w * g) / 5) + 0.5;
        ctx.beginPath();
        ctx.moveTo(gx, specTop);
        ctx.lineTo(gx, specTop + specH);
        ctx.stroke();
      }
      for (let g = 1; g < 4; g++) {
        const gy = Math.round(specTop + (specH * g) / 4) + 0.5;
        ctx.beginPath();
        ctx.moveTo(0, gy);
        ctx.lineTo(w, gy);
        ctx.stroke();
      }

      // Compute LoRa ±BW/2 channel edges (lora_dashboard.cpp:119-129)
      const halfBwFrac = Math.min(0.48, (bw / 2) / safeSpan);
      const centerX = Math.round(w / 2) + 0.5;
      const leftEdgeX = Math.round(w * (0.5 - halfBwFrac)) + 0.5;
      const rightEdgeX = Math.round(w * (0.5 + halfBwFrac)) + 0.5;

      // Subtle shaded LoRa channel passband
      ctx.fillStyle = 'rgba(107, 255, 0, 0.05)';
      ctx.fillRect(leftEdgeX, specTop, rightEdgeX - leftEdgeX, specH);

      // Draw spectrum filled area + bright green trace
      ctx.beginPath();
      for (let i = 0; i < 64; i++) {
        const x = (i / 63) * (w - 2) + 1;
        const val = Math.max(0, Math.min(1, smooth[i]));
        const y = specTop + specH - 3 - val * (specH - 8);
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = '#6bff00';
      ctx.lineWidth = 1.6;
      ctx.stroke();

      ctx.lineTo(w - 1, specTop + specH);
      ctx.lineTo(1, specTop + specH);
      ctx.closePath();
      const grad = ctx.createLinearGradient(0, specTop, 0, specTop + specH);
      grad.addColorStop(0, 'rgba(107, 255, 0, 0.28)');
      grad.addColorStop(1, 'rgba(107, 255, 0, 0.02)');
      ctx.fillStyle = grad;
      ctx.fill();

      // LoRa channel edge markers (yellow) and center line (green) in spectrum
      ctx.save();
      ctx.setLineDash([4, 3]);
      ctx.strokeStyle = 'rgba(255, 198, 56, 0.85)';
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(leftEdgeX, specTop);
      ctx.lineTo(leftEdgeX, specTop + specH);
      ctx.moveTo(rightEdgeX, specTop);
      ctx.lineTo(rightEdgeX, specTop + specH);
      ctx.stroke();
      ctx.restore();

      ctx.strokeStyle = 'rgba(107, 255, 0, 0.65)';
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(centerX, specTop);
      ctx.lineTo(centerX, specTop + specH);
      ctx.stroke();

      // Waterfall section
      if (!specOnly && wfH > 20 && wfCanvas.width > 0 && wfCanvas.height > 0) {
        const wfCtx = wfCanvas.getContext('2d');
        if (wfCtx) {
          const rowsPerStep = 1 + Math.max(0, Math.min(2, spdIdx));
          // Scroll existing waterfall downward
          wfCtx.drawImage(
            wfCanvas,
            0,
            0,
            wfCanvas.width,
            wfCanvas.height - rowsPerStep,
            0,
            rowsPerStep,
            wfCanvas.width,
            wfCanvas.height - rowsPerStep,
          );

          // Render new top row(s) using exact waterfall_style.cpp palette
          const rowImg = wfCtx.createImageData(wfCanvas.width, rowsPerStep);
          const data = rowImg.data;
          for (let px = 0; px < wfCanvas.width; px++) {
            const binPos = (px / Math.max(1, wfCanvas.width - 1)) * 63;
            const b0 = Math.floor(binPos);
            const b1 = Math.min(63, b0 + 1);
            const frac = binPos - b0;
            const v = smooth[b0] * (1 - frac) + smooth[b1] * frac;
            const [r, g, b] = waterfallColorRgb(palIdx, v);
            for (let row = 0; row < rowsPerStep; row++) {
              const offset = (row * wfCanvas.width + px) * 4;
              data[offset] = r;
              data[offset + 1] = g;
              data[offset + 2] = b;
              data[offset + 3] = 255;
            }
          }
          wfCtx.putImageData(rowImg, 0, 0);

          ctx.drawImage(wfCanvas, 0, wfTop, w, wfH);

          // Extend LoRa channel markers over waterfall (lora_dashboard.cpp:1029)
          ctx.save();
          ctx.setLineDash([4, 4]);
          ctx.strokeStyle = 'rgba(255, 198, 56, 0.55)';
          ctx.lineWidth = 1;
          ctx.beginPath();
          ctx.moveTo(leftEdgeX, wfTop);
          ctx.lineTo(leftEdgeX, wfTop + wfH);
          ctx.moveTo(rightEdgeX, wfTop);
          ctx.lineTo(rightEdgeX, wfTop + wfH);
          ctx.stroke();
          ctx.restore();

          ctx.strokeStyle = 'rgba(107, 255, 0, 0.45)';
          ctx.lineWidth = 1;
          ctx.beginPath();
          ctx.moveTo(centerX, wfTop);
          ctx.lineTo(centerX, wfTop + wfH);
          ctx.stroke();

          // Divider bar between spectrum and waterfall
          ctx.strokeStyle = 'rgba(41, 199, 255, 0.35)';
          ctx.beginPath();
          ctx.moveTo(0, wfTop - 1.5);
          ctx.lineTo(w, wfTop - 1.5);
          ctx.stroke();
        }
      }

      ctx.restore();
    };

    rafId = window.requestAnimationFrame(draw);
    return () => {
      window.cancelAnimationFrame(rafId);
      ro.disconnect();
    };
  }, [binsRef]);

  return (
    <div
      ref={containerRef}
      className={`relative w-full overflow-hidden rounded-sm border border-[#00bfff]/55 bg-[#040911] ${heightClassName}`}
    >
      <canvas
        ref={canvasRef}
        className="block h-full w-full"
        aria-label="Live LoRa 250 kHz channel spectrum and scrolling waterfall"
      />
    </div>
  );
};
