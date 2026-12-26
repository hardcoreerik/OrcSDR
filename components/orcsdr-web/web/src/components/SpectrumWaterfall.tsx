import React, { useEffect, useRef, useState } from 'react';
import {
  WATERFALL_PALETTES,
  WATERFALL_SPEEDS,
  getWaterfallPaletteLut,
  waterfallScrollPxPerSec,
  type WaterfallPaletteId,
  type WaterfallSpeedId,
} from '../utils/waterfallPalettes';
import {
  WaterfallScrollAccumulator,
  dtDecayFactor,
  expSmoothingAlpha,
} from '../utils/spectrumFrameClock';

interface SpectrumWaterfallProps {
  binsRef: React.RefObject<Float32Array>;
  frequencyHz: number;
  spanHz: number;
  filterBandwidthHz: number;
  minTuneHz?: number;
  maxTuneHz?: number;
  defaultPalette?: WaterfallPaletteId;
  graphicsEnabled?: boolean;
  compact?: boolean;
  onTuneHz?: (hz: number) => void;
  showControls?: boolean;
  accentScheme?: 'fm' | 'am';
  title?: string;
  paletteOverride?: WaterfallPaletteId;
  speedOverride?: WaterfallSpeedId;
  contrastLevel?: number;
  showFilterEdges?: boolean;
  digitalOverlay?: 'none' | 'hd_iboc' | 'dab_ofdm';
}

function formatAxisFreq(hz: number): string {
  if (!Number.isFinite(hz) || hz <= 0) return '—';
  if (hz >= 1_000_000) return `${(hz / 1_000_000).toFixed(2)} MHz`;
  return `${(hz / 1_000).toFixed(0)} kHz`;
}

function formatCrosshairFreq(hz: number): string {
  if (hz >= 1_000_000) return `${(hz / 1_000_000).toFixed(3)} MHz`;
  return `${(hz / 1_000).toFixed(1)} kHz`;
}

export const SpectrumWaterfall: React.FC<SpectrumWaterfallProps> = ({
  binsRef,
  frequencyHz,
  spanHz,
  filterBandwidthHz,
  minTuneHz = 24000,
  maxTuneHz = 1766000000,
  defaultPalette = 'FM',
  graphicsEnabled = true,
  compact = false,
  onTuneHz,
  showControls = true,
  accentScheme = 'fm',
  title = 'RF SPECTRUM & WATERFALL',
  paletteOverride,
  speedOverride,
  contrastLevel = 5,
  showFilterEdges = true,
  digitalOverlay = 'none',
}) => {
  const [palette, setPalette] = useState<WaterfallPaletteId>(defaultPalette);
  const [speed, setSpeed] = useState<WaterfallSpeedId>('NORMAL');
  const [hoverHz, setHoverHz] = useState<number | null>(null);
  const [hoverXRatio, setHoverXRatio] = useState<number | null>(null);

  const effectivePalette = paletteOverride ?? palette;
  const effectiveSpeed = speedOverride ?? speed;

  const specWrapRef = useRef<HTMLDivElement>(null);
  const specCanvasRef = useRef<HTMLCanvasElement>(null);
  const fallWrapRef = useRef<HTMLDivElement>(null);
  const fallCanvasRef = useRef<HTMLCanvasElement>(null);

  const smoothBinsRef = useRef<Float32Array>(new Float32Array(64));
  const peakHoldRef = useRef<Float32Array>(new Float32Array(64));
  const fallBufCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const fallStripImageRef = useRef<ImageData | null>(null);
  const fallWriteRowRef = useRef<number>(0);
  const fallScrollAccRef = useRef<WaterfallScrollAccumulator>(new WaterfallScrollAccumulator());
  const lastFrameTimeRef = useRef<number>(0);

  const propsRef = useRef({
    frequencyHz,
    spanHz,
    filterBandwidthHz,
    palette: effectivePalette,
    speed: effectiveSpeed,
    contrastLevel,
    showFilterEdges,
    graphicsEnabled,
    hoverXRatio,
    accentScheme,
    digitalOverlay,
  });

  useEffect(() => {
    propsRef.current = {
      frequencyHz,
      spanHz,
      filterBandwidthHz,
      palette: effectivePalette,
      speed: effectiveSpeed,
      contrastLevel,
      showFilterEdges,
      graphicsEnabled,
      hoverXRatio,
      accentScheme,
      digitalOverlay,
    };
  }, [
    frequencyHz,
    spanHz,
    filterBandwidthHz,
    effectivePalette,
    effectiveSpeed,
    contrastLevel,
    showFilterEdges,
    graphicsEnabled,
    hoverXRatio,
    accentScheme,
    digitalOverlay,
  ]);

  // Reset peak-hold when tuned frequency or span changes (mirrors fm_dashboard.cpp:805)
  useEffect(() => {
    peakHoldRef.current.fill(0);
  }, [frequencyHz, spanHz]);

  useEffect(() => {
    let rafId = 0;
    const sizeCache = { specW: 0, specH: 0, fallW: 0, fallH: 0 };

    const syncSizes = () => {
      const dpr = Math.min(2, window.devicePixelRatio || 1);
      if (specWrapRef.current) {
        sizeCache.specW = Math.floor(specWrapRef.current.clientWidth * dpr);
        sizeCache.specH = Math.floor(specWrapRef.current.clientHeight * dpr);
      }
      if (fallWrapRef.current) {
        sizeCache.fallW = Math.floor(fallWrapRef.current.clientWidth * dpr);
        sizeCache.fallH = Math.floor(fallWrapRef.current.clientHeight * dpr);
      }
    };

    syncSizes();
    const ro = new ResizeObserver(syncSizes);
    if (specWrapRef.current) ro.observe(specWrapRef.current);
    if (fallWrapRef.current) ro.observe(fallWrapRef.current);

    let cachedSpecGrad: CanvasGradient | null = null;
    let cachedSpecGradH = 0;

    const resizeCanvasToCached = (canvas: HTMLCanvasElement, w: number, h: number): boolean => {
      if (w < 8 || h < 8) return false;
      if (canvas.width !== w || canvas.height !== h) {
        canvas.width = w;
        canvas.height = h;
        return true;
      }
      return false;
    };

    const drawFrame = (now: number) => {
      if (document.hidden) {
        lastFrameTimeRef.current = now;
        rafId = requestAnimationFrame(drawFrame);
        return;
      }

      const prevTime = lastFrameTimeRef.current;
      const dtMs = prevTime > 0 ? Math.min(50, Math.max(1, now - prevTime)) : 16.6667;
      lastFrameTimeRef.current = now;

      const {
        spanHz: curSpan,
        filterBandwidthHz: curBw,
        palette: curPal,
        speed: curSpeed,
        contrastLevel: curContrast,
        showFilterEdges: curEdges,
        graphicsEnabled: enabled,
        hoverXRatio: hoverRatio,
        accentScheme: curScheme,
        digitalOverlay: curDigital,
      } = propsRef.current;

      const raw = binsRef.current;
      const smooth = smoothBinsRef.current;
      const peak = peakHoldRef.current;

      if (enabled && raw) {
        const smoothAlpha = expSmoothingAlpha(dtMs, 26);
        const peakDecay = dtDecayFactor(0.996, dtMs);
        for (let i = 0; i < 64; i++) {
          const v = raw[i] ?? 0;
          smooth[i] += (v - smooth[i]) * smoothAlpha;
          peak[i] = Math.max(peak[i] * peakDecay, smooth[i]);
        }
      }

      // Draw Spectrum Canvas
      const specCanvas = specCanvasRef.current;
      const specHost = specWrapRef.current;
      if (specCanvas && specHost) {
        if (sizeCache.specW < 8) syncSizes();
        resizeCanvasToCached(specCanvas, sizeCache.specW, sizeCache.specH);
        const ctx = specCanvas.getContext('2d', { alpha: false });
        if (ctx) {
          const w = specCanvas.width;
          const h = specCanvas.height;
          ctx.fillStyle = '#000000';
          ctx.fillRect(0, 0, w, h);

          // Subtle RF grid
          ctx.strokeStyle = curScheme === 'am' ? 'rgba(62, 62, 68, 0.45)' : 'rgba(0, 188, 255, 0.14)';
          ctx.lineWidth = 1;
          ctx.beginPath();
          for (let i = 1; i < 4; i++) {
            const gx = (i * w) / 4;
            const gy = (i * h) / 4;
            ctx.moveTo(gx, 0);
            ctx.lineTo(gx, h);
            ctx.moveTo(0, gy);
            ctx.lineTo(w, gy);
          }
          ctx.stroke();

          // DSP Filter Bandwidth passband overlay (AM uses kYellow per am_dashboard.cpp:620-627; FM uses cyan)
          const centerX = w / 2;
          const safeSpan = curSpan > 0 ? curSpan : 960000;
          if (curEdges && curBw > 0) {
            const halfFilterPx = Math.max(
              4,
              Math.min(w / 2 - 2, ((curBw || 180000) * w) / (2 * safeSpan)),
            );
            ctx.fillStyle =
              curScheme === 'am' ? 'rgba(255, 228, 33, 0.08)' : 'rgba(0, 188, 255, 0.08)';
            ctx.fillRect(centerX - halfFilterPx, 0, halfFilterPx * 2, h);

            ctx.strokeStyle =
              curScheme === 'am' ? 'rgba(255, 228, 33, 0.85)' : 'rgba(41, 199, 255, 0.55)';
            ctx.lineWidth = curScheme === 'am' ? 1.5 : 1;
            ctx.beginPath();
            ctx.moveTo(centerX - halfFilterPx, 0);
            ctx.lineTo(centerX - halfFilterPx, h);
            ctx.moveTo(centerX + halfFilterPx, 0);
            ctx.lineTo(centerX + halfFilterPx, h);
            ctx.stroke();
          }

          // Optional Digital Broadcast Overlays (NRSC-5 HD IBOC ±129.4–198.4 kHz or DAB 1.536 MHz OFDM)
          if (curDigital === 'hd_iboc') {
            const innerPx = (129_361 * w) / safeSpan;
            const outerPx = (198_402 * w) / safeSpan;
            const bandW = Math.max(2, outerPx - innerPx);
            ctx.fillStyle = 'rgba(255, 154, 46, 0.13)';
            ctx.fillRect(centerX - outerPx, 0, bandW, h);
            ctx.fillRect(centerX + innerPx, 0, bandW, h);
            ctx.strokeStyle = 'rgba(255, 154, 46, 0.65)';
            ctx.lineWidth = 1;
            ctx.setLineDash([3, 3]);
            ctx.beginPath();
            ctx.moveTo(centerX - outerPx, 0);
            ctx.lineTo(centerX - outerPx, h);
            ctx.moveTo(centerX - innerPx, 0);
            ctx.lineTo(centerX - innerPx, h);
            ctx.moveTo(centerX + innerPx, 0);
            ctx.lineTo(centerX + innerPx, h);
            ctx.moveTo(centerX + outerPx, 0);
            ctx.lineTo(centerX + outerPx, h);
            ctx.stroke();
            ctx.setLineDash([]);
          } else if (curDigital === 'dab_ofdm') {
            const halfDabPx = Math.min(w / 2 - 2, (768_000 * w) / safeSpan);
            ctx.fillStyle = 'rgba(41, 199, 255, 0.10)';
            ctx.fillRect(centerX - halfDabPx, 0, halfDabPx * 2, h);
            ctx.strokeStyle = 'rgba(41, 199, 255, 0.78)';
            ctx.lineWidth = 1.5;
            ctx.setLineDash([5, 3]);
            ctx.beginPath();
            ctx.moveTo(centerX - halfDabPx, 0);
            ctx.lineTo(centerX - halfDabPx, h);
            ctx.moveTo(centerX + halfDabPx, 0);
            ctx.lineTo(centerX + halfDabPx, h);
            ctx.stroke();
            ctx.setLineDash([]);
          }

          if (enabled) {
            // Peak hold trace (amber, matches 0xFD20 in fm_dashboard.cpp:822)
            ctx.beginPath();
            for (let i = 0; i < 64; i++) {
              const x = (i * (w - 2)) / 63 + 1;
              const y = h - 6 - peak[i] * (h - 16);
              if (i === 0) ctx.moveTo(x, y);
              else ctx.lineTo(x, y);
            }
            ctx.strokeStyle = 'rgba(255, 154, 46, 0.58)';
            ctx.lineWidth = 1.5;
            ctx.stroke();

            // Live spectrum trace (OrcSDR green)
            ctx.beginPath();
            for (let i = 0; i < 64; i++) {
              const x = (i * (w - 2)) / 63 + 1;
              const y = h - 6 - smooth[i] * (h - 16);
              if (i === 0) ctx.moveTo(x, y);
              else ctx.lineTo(x, y);
            }
            ctx.strokeStyle = '#6bff00';
            ctx.lineWidth = 2;
            ctx.stroke();

            if (!cachedSpecGrad || cachedSpecGradH !== h) {
              const g = ctx.createLinearGradient(0, 0, 0, h);
              g.addColorStop(0, 'rgba(107, 255, 0, 0.22)');
              g.addColorStop(0.65, 'rgba(0, 188, 255, 0.09)');
              g.addColorStop(1, 'rgba(0, 188, 255, 0)');
              cachedSpecGrad = g;
              cachedSpecGradH = h;
            }
            ctx.lineTo(w - 1, h);
            ctx.lineTo(1, h);
            ctx.closePath();
            ctx.fillStyle = cachedSpecGrad;
            ctx.fill();
          } else {
            ctx.fillStyle = '#8fa6b8';
            ctx.font = `${Math.max(12, Math.floor(h * 0.14))}px "JetBrains Mono", monospace`;
            ctx.textAlign = 'center';
            ctx.fillText('SPECTRUM GRAPHICS PAUSED', w / 2, h / 2);
          }

          // Center tuned marker (am_dashboard.cpp:614 uses kCyan; FM uses green)
          ctx.strokeStyle =
            curScheme === 'am' ? 'rgba(41, 207, 255, 0.85)' : 'rgba(107, 255, 0, 0.72)';
          ctx.lineWidth = 1.5;
          ctx.beginPath();
          ctx.moveTo(centerX, 0);
          ctx.lineTo(centerX, h);
          ctx.stroke();

          // Hover crosshair line
          if (hoverRatio !== null) {
            const hx = hoverRatio * w;
            ctx.strokeStyle = 'rgba(255, 255, 255, 0.45)';
            ctx.setLineDash([4, 4]);
            ctx.beginPath();
            ctx.moveTo(hx, 0);
            ctx.lineTo(hx, h);
            ctx.stroke();
            ctx.setLineDash([]);
          }
        }
      }

      // Draw Zero-Copy O(1) Circular Ring-Buffer 60 FPS Waterfall Canvas
      const fallCanvas = fallCanvasRef.current;
      const fallHost = fallWrapRef.current;
      if (fallCanvas && fallHost) {
        if (sizeCache.fallW < 8) syncSizes();
        resizeCanvasToCached(fallCanvas, sizeCache.fallW, sizeCache.fallH);
        const ctx = fallCanvas.getContext('2d', { alpha: false });
        if (ctx) {
          const w = fallCanvas.width;
          const h = fallCanvas.height;
          const dpr = Math.min(2, window.devicePixelRatio || 1);

          if (!fallBufCanvasRef.current) {
            fallBufCanvasRef.current = document.createElement('canvas');
          }
          const bufCanvas = fallBufCanvasRef.current;
          if (bufCanvas.width !== w || bufCanvas.height !== h) {
            bufCanvas.width = w;
            bufCanvas.height = h;
            const bctx = bufCanvas.getContext('2d', { alpha: false });
            if (bctx) {
              bctx.fillStyle = '#000000';
              bctx.fillRect(0, 0, w, h);
            }
            fallWriteRowRef.current = 0;
            fallStripImageRef.current = null;
          }

          const bctx = bufCanvas.getContext('2d', { alpha: false });
          if (bctx) {
            if (!fallStripImageRef.current || fallStripImageRef.current.width !== w) {
              fallStripImageRef.current = bctx.createImageData(w, 1);
            }

            const rowsToShift = enabled
              ? fallScrollAccRef.current.advance(dtMs, waterfallScrollPxPerSec(curSpeed) * dpr)
              : 0;

            if (rowsToShift > 0) {
              const strip = fallStripImageRef.current;
              const data = strip.data;
              const lut = getWaterfallPaletteLut(curPal);
              const gainMul = 0.65 + Math.max(1, Math.min(7, curContrast)) * 0.14;
              const invDenom = 63 / Math.max(1, w - 1);

              for (let x = 0; x < w; x++) {
                const fBin = x * invDenom;
                const b0 = fBin | 0;
                const b1 = b0 < 63 ? b0 + 1 : 63;
                const frac = fBin - b0;
                const rawVal = smooth[b0] * (1 - frac) + smooth[b1] * frac;
                const v = Math.max(0, Math.min(1, (rawVal - 0.08) * gainMul + 0.04));
                const lutOffset = ((v * 255) | 0) * 4;
                const o = x * 4;
                data[o] = lut[lutOffset];
                data[o + 1] = lut[lutOffset + 1];
                data[o + 2] = lut[lutOffset + 2];
                data[o + 3] = 255;
              }

              let head = fallWriteRowRef.current;
              for (let r = 0; r < rowsToShift; r++) {
                bctx.putImageData(strip, 0, head);
                head = (head + 1) % h;
              }
              fallWriteRowRef.current = head;
            }

            // Composite circular ring buffer: oldest at top, newest at bottom (zero self-blit)
            const head = fallWriteRowRef.current;
            const topPartH = h - head;
            if (topPartH > 0) {
              ctx.drawImage(bufCanvas, 0, head, w, topPartH, 0, 0, w, topPartH);
            }
            if (head > 0) {
              ctx.drawImage(bufCanvas, 0, 0, w, head, 0, topPartH, w, head);
            }

            // Center reticle on waterfall
            ctx.strokeStyle = 'rgba(107, 255, 0, 0.45)';
            ctx.lineWidth = 1;
            ctx.beginPath();
            ctx.moveTo(w / 2, 0);
            ctx.lineTo(w / 2, h);
            ctx.stroke();
          }
        }
      }

      rafId = requestAnimationFrame(drawFrame);
    };

    rafId = requestAnimationFrame(drawFrame);
    return () => {
      cancelAnimationFrame(rafId);
      ro.disconnect();
    };
  }, [binsRef]);

  const computeFreqFromEvent = (e: React.MouseEvent<HTMLDivElement>): { hz: number; ratio: number } => {
    const rect = e.currentTarget.getBoundingClientRect();
    const ratio = Math.max(0, Math.min(1, (e.clientX - rect.left) / Math.max(1, rect.width)));
    const safeSpan = spanHz > 0 ? spanHz : 960000;
    const rawHz = frequencyHz + (ratio - 0.5) * safeSpan;
    const clamped = Math.max(minTuneHz, Math.min(maxTuneHz, Math.round(rawHz / 1000) * 1000));
    return { hz: clamped, ratio };
  };

  const handlePointerMove = (e: React.MouseEvent<HTMLDivElement>) => {
    const { hz, ratio } = computeFreqFromEvent(e);
    setHoverHz(hz);
    setHoverXRatio(ratio);
  };

  const handlePointerLeave = () => {
    setHoverHz(null);
    setHoverXRatio(null);
  };

  const handleClickTune = (e: React.MouseEvent<HTMLDivElement>) => {
    if (!onTuneHz) return;
    const { hz } = computeFreqFromEvent(e);
    onTuneHz(hz);
  };

  const safeSpan = spanHz > 0 ? spanHz : 960000;
  const axisTicks = [0, 0.25, 0.5, 0.75, 1].map((pos) =>
    formatAxisFreq(frequencyHz + (pos - 0.5) * safeSpan),
  );

  return (
    <div className="flex flex-col gap-2">
      {showControls && (
        <div className="flex flex-wrap items-center justify-between gap-2 text-xs text-[#8fa6b8]">
          <div className="flex items-center gap-3">
            <span className="orc-display tracking-wider text-[#29c7ff]">
              {title}
            </span>
            {onTuneHz && (
              <span className="hidden sm:inline text-[#8fa6b8]">
                Click or tap plot to tune
              </span>
            )}
          </div>
          <div className="flex flex-wrap items-center gap-2">
            <label className="flex items-center gap-1.5">
              <span className="text-[#8fa6b8]">Palette</span>
              <select
                value={palette}
                onChange={(e) => setPalette(e.target.value as WaterfallPaletteId)}
                className="bg-black border border-[#00bfff]/60 rounded-[6px] px-2 py-1 text-xs text-white orc-tabular"
              >
                {WATERFALL_PALETTES.map((p) => (
                  <option key={p} value={p}>
                    {p}
                  </option>
                ))}
              </select>
            </label>
            <label className="flex items-center gap-1.5">
              <span className="text-[#8fa6b8]">Speed</span>
              <select
                value={speed}
                onChange={(e) => setSpeed(e.target.value as WaterfallSpeedId)}
                className="bg-black border border-[#00bfff]/60 rounded-[6px] px-2 py-1 text-xs text-white orc-tabular"
              >
                {WATERFALL_SPEEDS.map((s) => (
                  <option key={s} value={s}>
                    {s}
                  </option>
                ))}
              </select>
            </label>
          </div>
        </div>
      )}

      <div
        className={`flex flex-col gap-1.5 select-none ${onTuneHz ? 'cursor-crosshair' : ''}`}
        onMouseMove={handlePointerMove}
        onMouseLeave={handlePointerLeave}
        onClick={handleClickTune}
        role={onTuneHz ? 'button' : undefined}
        tabIndex={onTuneHz ? 0 : undefined}
        aria-label={onTuneHz ? 'RF spectrum and waterfall; click to tune frequency' : 'RF spectrum and waterfall'}
      >
        {/* Spectrum Canvas */}
        <div
          ref={specWrapRef}
          className={`relative w-full overflow-hidden rounded-[6px] border border-[#00bfff]/55 bg-black ${
            compact ? 'h-28 sm:h-32' : 'h-44 sm:h-52 lg:h-60'
          }`}
        >
          <canvas ref={specCanvasRef} className="absolute inset-0 h-full w-full" />
          <div className="pointer-events-none absolute top-1.5 left-1/2 -translate-x-1/2 text-[10px] orc-tabular tracking-widest text-[#6bff00] bg-black/85 px-1.5 py-0.5">
            TUNED
          </div>
          {hoverHz !== null && (
            <div className="pointer-events-none absolute top-1.5 right-2 text-[11px] orc-tabular text-[#e8eef4] bg-black/90 border border-[#00bfff]/65 px-2 py-0.5">
              {formatCrosshairFreq(hoverHz)}
            </div>
          )}
          <div className="pointer-events-none absolute bottom-1 left-2 right-2 flex justify-between text-[10px] sm:text-[11px] orc-tabular text-[#8fa6b8]">
            {axisTicks.map((tick, idx) => (
              <span key={idx} className={idx === 1 || idx === 3 ? 'hidden sm:inline' : ''}>
                {tick}
              </span>
            ))}
          </div>
        </div>

        {/* Waterfall Canvas */}
        <div
          ref={fallWrapRef}
          className={`relative w-full overflow-hidden rounded-[6px] border border-[#00bfff]/55 bg-black ${
            compact ? 'h-24 sm:h-28' : 'h-40 sm:h-48 lg:h-56'
          }`}
        >
          <canvas ref={fallCanvasRef} className="absolute inset-0 h-full w-full" />
        </div>
      </div>
    </div>
  );
};
