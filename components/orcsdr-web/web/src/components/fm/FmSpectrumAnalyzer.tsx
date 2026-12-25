import React, { useEffect, useRef, useState } from 'react';
import {
  Activity,
  BarChart3,
  Layers,
  Mountain,
  Pause,
  Play,
  RotateCcw,
  ZoomIn,
} from 'lucide-react';
import {
  WATERFALL_PALETTES,
  WATERFALL_SPEEDS,
  getWaterfallPaletteLut,
  waterfallRgb,
  waterfallScrollMs,
  waterfallScrollPxPerSec,
  type WaterfallPaletteId,
  type WaterfallSpeedId,
} from '../../utils/waterfallPalettes';
import {
  WaterfallScrollAccumulator,
  dtDecayFactor,
  expSmoothingAlpha,
} from '../../utils/spectrumFrameClock';
import {
  SPECTRUM_VIEW_MODES,
  detectSpectrumPeaks,
  normToApproxDbfs,
  type DetectedSpectrumPeak,
  type SpectrumStationHint,
  type SpectrumViewMode,
} from '../../utils/fmSpectrumUtils';
import {
  DAB_ENSEMBLE_BANDWIDTH_HZ,
  NRSC5_PRIMARY_INNER_HZ,
  NRSC5_PRIMARY_OUTER_HZ,
} from '../../utils/fmDigitalBroadcast';

interface FmSpectrumAnalyzerProps {
  binsRef: React.RefObject<Float32Array>;
  frequencyHz: number;
  spanHz: number;
  filterBandwidthHz: number;
  minTuneHz: number;
  maxTuneHz: number;
  graphicsEnabled: boolean;
  palette: WaterfallPaletteId;
  speed: WaterfallSpeedId;
  contrastLevel: number;
  viewMode: SpectrumViewMode;
  showPeakHold: boolean;
  showAverageTrace: boolean;
  showCarrierLabels: boolean;
  digitalOverlay: 'none' | 'hd_iboc' | 'dab_ofdm';
  stationHints: SpectrumStationHint[];
  disabled?: boolean;
  onTuneHz: (hz: number) => void;
  onChangeViewMode: (mode: SpectrumViewMode) => void;
  onChangePalette: (palette: WaterfallPaletteId) => void;
  onChangeSpeed: (speed: WaterfallSpeedId) => void;
  onTogglePeakHold: () => void;
  onToggleAverageTrace: () => void;
  onToggleCarrierLabels: () => void;
}

const VIEW_ICONS: Record<SpectrumViewMode, React.ComponentType<{ className?: string }>> = {
  split: Activity,
  persistence: Layers,
  terrain: Mountain,
  bars: BarChart3,
  dual: ZoomIn,
};

const DBFS_TICKS = [-10, -30, -50, -70, -90];
const DPO_COLS = 144;
const DPO_ROWS = 72;
const RIDGE_SLICES = 22;

function formatAxisMhz(hz: number): string {
  if (!Number.isFinite(hz) || hz <= 0) return '—';
  return `${(hz / 1_000_000).toFixed(2)}`;
}

function formatCrosshairMhz(hz: number): string {
  if (!Number.isFinite(hz) || hz <= 0) return '—';
  return `${(hz / 1_000_000).toFixed(3)} MHz`;
}

// Catmull-Rom interpolation across the 64-bin normalized FFT buffer
function sampleSpline(arr: Float32Array, tNorm: number): number {
  const n = arr.length;
  const f = Math.max(0, Math.min(n - 1, tNorm * (n - 1)));
  const i1 = Math.floor(f);
  const frac = f - i1;
  const i0 = Math.max(0, i1 - 1);
  const i2 = Math.min(n - 1, i1 + 1);
  const i3 = Math.min(n - 1, i1 + 2);
  const p0 = arr[i0];
  const p1 = arr[i1];
  const p2 = arr[i2];
  const p3 = arr[i3];
  const t2 = frac * frac;
  const t3 = t2 * frac;
  const val =
    0.5 *
    (2 * p1 +
      (-p0 + p2) * frac +
      (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 +
      (-p0 + 3 * p1 - 3 * p2 + p3) * t3);
  return Math.max(0, Math.min(1, val));
}

// Phosphor density color curve (deep void -> midnight blue -> electric cyan -> emerald -> hot amber -> white)
function phosphorRgb(density: number): [number, number, number] {
  const v = Math.max(0, Math.min(1, density));
  if (v < 0.03) return [0, 0, 0];
  if (v < 0.2) {
    const t = (v - 0.03) / 0.17;
    return [Math.round(4 + t * 8), Math.round(14 + t * 44), Math.round(32 + t * 92)];
  }
  if (v < 0.48) {
    const t = (v - 0.2) / 0.28;
    return [Math.round(12 + t * 18), Math.round(58 + t * 145), Math.round(124 + t * 116)];
  }
  if (v < 0.76) {
    const t = (v - 0.48) / 0.28;
    return [Math.round(30 + t * 100), Math.round(203 + t * 52), Math.round(240 - t * 180)];
  }
  const t = (v - 0.76) / 0.24;
  return [Math.round(130 + t * 125), Math.round(255 - t * 15), Math.round(60 + t * 180)];
}

export const FmSpectrumAnalyzer: React.FC<FmSpectrumAnalyzerProps> = ({
  binsRef,
  frequencyHz,
  spanHz,
  filterBandwidthHz,
  minTuneHz,
  maxTuneHz,
  graphicsEnabled,
  palette,
  speed,
  contrastLevel,
  viewMode,
  showPeakHold,
  showAverageTrace,
  showCarrierLabels,
  digitalOverlay,
  stationHints,
  disabled = false,
  onTuneHz,
  onChangeViewMode,
  onChangePalette,
  onChangeSpeed,
  onTogglePeakHold,
  onToggleAverageTrace,
  onToggleCarrierLabels,
}) => {
  const [frozen, setFrozen] = useState(false);
  const [hoverInfo, setHoverInfo] = useState<{
    ratio: number;
    hz: number;
    deltaKhz: number;
    dbfs: number;
  } | null>(null);
  const [detectedPeaks, setDetectedPeaks] = useState<DetectedSpectrumPeak[]>([]);

  const primaryWrapRef = useRef<HTMLDivElement>(null);
  const primaryCanvasRef = useRef<HTMLCanvasElement>(null);
  const secondaryWrapRef = useRef<HTMLDivElement>(null);
  const secondaryCanvasRef = useRef<HTMLCanvasElement>(null);

  const smoothBinsRef = useRef<Float32Array>(new Float32Array(64));
  const avgBinsRef = useRef<Float32Array>(new Float32Array(64));
  const peakHoldRef = useRef<Float32Array>(new Float32Array(64));
  const barCapsRef = useRef<Float32Array>(new Float32Array(64));
  const ridgeHistoryRef = useRef<Float32Array[]>(
    Array.from({ length: RIDGE_SLICES }, () => new Float32Array(64)),
  );
  const lastRidgePushRef = useRef<number>(0);

  const dpoGridRef = useRef<Float32Array>(new Float32Array(DPO_COLS * DPO_ROWS));
  const dpoOffscreenRef = useRef<HTMLCanvasElement | null>(null);
  const dpoImageRef = useRef<ImageData | null>(null);
  const fallBufCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const fallStripImageRef = useRef<ImageData | null>(null);
  const fallWriteRowRef = useRef<number>(0);
  const fallScrollAccRef = useRef<WaterfallScrollAccumulator>(new WaterfallScrollAccumulator());
  const lastFrameTimeRef = useRef<number>(0);
  const lastFrozenSigRef = useRef<string>('');
  const drawNowRef = useRef<(() => void) | null>(null);

  const propsRef = useRef({
    frequencyHz,
    spanHz,
    filterBandwidthHz,
    graphicsEnabled,
    palette,
    speed,
    contrastLevel,
    viewMode,
    showPeakHold,
    showAverageTrace,
    showCarrierLabels,
    digitalOverlay,
    stationHints,
    frozen,
    hoverRatio: null as number | null,
    peaks: [] as DetectedSpectrumPeak[],
  });

  useEffect(() => {
    propsRef.current = {
      ...propsRef.current,
      frequencyHz,
      spanHz,
      filterBandwidthHz,
      graphicsEnabled,
      palette,
      speed,
      contrastLevel,
      viewMode,
      showPeakHold,
      showAverageTrace,
      showCarrierLabels,
      digitalOverlay,
      stationHints,
      frozen,
      hoverRatio: hoverInfo?.ratio ?? null,
    };
    drawNowRef.current?.();
  }, [
    frequencyHz,
    spanHz,
    filterBandwidthHz,
    graphicsEnabled,
    palette,
    speed,
    contrastLevel,
    viewMode,
    showPeakHold,
    showAverageTrace,
    showCarrierLabels,
    digitalOverlay,
    stationHints,
    frozen,
    hoverInfo,
  ]);

  // Clear peak hold & phosphor trails on center frequency or span change
  useEffect(() => {
    peakHoldRef.current.fill(0);
    barCapsRef.current.fill(0);
    dpoGridRef.current.fill(0);
  }, [frequencyHz, spanHz, viewMode]);

  const handleResetPeaks = () => {
    peakHoldRef.current.fill(0);
    barCapsRef.current.fill(0);
    dpoGridRef.current.fill(0);
    avgBinsRef.current.set(smoothBinsRef.current);
  };

  // Throttled carrier peak detection (~2.5 Hz) for clickable carrier chips + canvas flags
  useEffect(() => {
    const updatePeaks = () => {
      if (propsRef.current.frozen || !propsRef.current.graphicsEnabled) return;
      const peaks = detectSpectrumPeaks({
        bins: smoothBinsRef.current,
        centerHz: propsRef.current.frequencyHz,
        spanHz: propsRef.current.spanHz,
        minProminence: propsRef.current.digitalOverlay === 'dab_ofdm' ? 0.22 : 0.16,
        minSeparationBins: 4,
        maxPeaks: 6,
        stationHints: propsRef.current.stationHints,
      });
      propsRef.current.peaks = peaks;
      setDetectedPeaks(peaks);
    };
    updatePeaks();
    const id = window.setInterval(updatePeaks, 420);
    return () => window.clearInterval(id);
  }, []);

  // True 60 FPS VSync rendering loop (paused automatically when tab is hidden)
  useEffect(() => {
    // Cache host pixel dimensions via ResizeObserver so rAF never reads clientWidth/clientHeight (zero layout thrash)
    const sizeCache = {
      primaryW: 0,
      primaryH: 0,
      secondaryW: 0,
      secondaryH: 0,
    };

    const syncHostSizes = () => {
      const dpr = Math.min(1.5, window.devicePixelRatio || 1);
      const pHost = primaryWrapRef.current;
      if (pHost) {
        sizeCache.primaryW = Math.floor(pHost.clientWidth * dpr);
        sizeCache.primaryH = Math.floor(pHost.clientHeight * dpr);
      }
      const sHost = secondaryWrapRef.current;
      if (sHost) {
        sizeCache.secondaryW = Math.floor(sHost.clientWidth * dpr);
        sizeCache.secondaryH = Math.floor(sHost.clientHeight * dpr);
      }
    };

    syncHostSizes();
    const ro = new ResizeObserver(syncHostSizes);
    if (primaryWrapRef.current) ro.observe(primaryWrapRef.current);
    if (secondaryWrapRef.current) ro.observe(secondaryWrapRef.current);

    let cachedPrimaryGrad: CanvasGradient | null = null;
    let cachedPrimaryGradH = 0;

    const resizeCanvasToCached = (canvas: HTMLCanvasElement, w: number, h: number): boolean => {
      if (w < 8 || h < 8) return false;
      if (canvas.width !== w || canvas.height !== h) {
        canvas.width = w;
        canvas.height = h;
        return true;
      }
      return false;
    };

    const drawDigitalOverlays = (
      ctx: CanvasRenderingContext2D,
      w: number,
      h: number,
      padLeft: number,
      padTop: number,
      padBottom: number,
      safeSpan: number,
      bwHz: number,
      overlay: 'none' | 'hd_iboc' | 'dab_ofdm',
      dpr: number,
    ) => {
      const plotW = w - padLeft;
      const plotH = h - padTop - padBottom;
      const centerX = padLeft + plotW / 2;

      // Analog / IF Passband curtain
      if (bwHz > 0 && overlay !== 'dab_ofdm') {
        const halfPx = Math.max(4, Math.min(plotW / 2 - 2, (bwHz * plotW) / (2 * safeSpan)));
        ctx.fillStyle = 'rgba(0, 188, 255, 0.08)';
        ctx.fillRect(centerX - halfPx, padTop, halfPx * 2, plotH);
        ctx.strokeStyle = 'rgba(41, 199, 255, 0.55)';
        ctx.lineWidth = Math.max(1, dpr * 0.9);
        ctx.beginPath();
        ctx.moveTo(centerX - halfPx, padTop);
        ctx.lineTo(centerX - halfPx, padTop + plotH);
        ctx.moveTo(centerX + halfPx, padTop);
        ctx.lineTo(centerX + halfPx, padTop + plotH);
        ctx.stroke();
      }

      // NRSC-5 HD Radio IBOC primary sidebands (±129.4..198.4 kHz)
      if (overlay === 'hd_iboc') {
        const innerPx = (NRSC5_PRIMARY_INNER_HZ * plotW) / safeSpan;
        const outerPx = (NRSC5_PRIMARY_OUTER_HZ * plotW) / safeSpan;
        const bandW = Math.max(2, outerPx - innerPx);
        ctx.fillStyle = 'rgba(255, 154, 46, 0.14)';
        ctx.fillRect(centerX - outerPx, padTop, bandW, plotH);
        ctx.fillRect(centerX + innerPx, padTop, bandW, plotH);

        ctx.strokeStyle = 'rgba(255, 154, 46, 0.72)';
        ctx.lineWidth = Math.max(1, dpr * 0.9);
        ctx.setLineDash([4 * dpr, 3 * dpr]);
        ctx.beginPath();
        ctx.moveTo(centerX - outerPx, padTop);
        ctx.lineTo(centerX - outerPx, padTop + plotH);
        ctx.moveTo(centerX - innerPx, padTop);
        ctx.lineTo(centerX - innerPx, padTop + plotH);
        ctx.moveTo(centerX + innerPx, padTop);
        ctx.lineTo(centerX + innerPx, padTop + plotH);
        ctx.moveTo(centerX + outerPx, padTop);
        ctx.lineTo(centerX + outerPx, padTop + plotH);
        ctx.stroke();
        ctx.setLineDash([]);

        if (bandW >= 18 * dpr) {
          ctx.fillStyle = '#ffbe6b';
          ctx.font = `600 ${Math.round(9 * dpr)}px monospace`;
          ctx.textAlign = 'center';
          ctx.fillText('HD-L', centerX - (innerPx + outerPx) / 2, padTop + 12 * dpr);
          ctx.fillText('HD-U', centerX + (innerPx + outerPx) / 2, padTop + 12 * dpr);
        }
      } else if (overlay === 'dab_ofdm') {
        const halfDabPx = Math.min(plotW / 2 - 2, ((DAB_ENSEMBLE_BANDWIDTH_HZ / 2) * plotW) / safeSpan);
        ctx.fillStyle = 'rgba(41, 199, 255, 0.10)';
        ctx.fillRect(centerX - halfDabPx, padTop, halfDabPx * 2, plotH);
        ctx.strokeStyle = 'rgba(41, 199, 255, 0.8)';
        ctx.lineWidth = Math.max(1.2, dpr);
        ctx.setLineDash([5 * dpr, 3 * dpr]);
        ctx.beginPath();
        ctx.moveTo(centerX - halfDabPx, padTop);
        ctx.lineTo(centerX - halfDabPx, padTop + plotH);
        ctx.moveTo(centerX + halfDabPx, padTop);
        ctx.lineTo(centerX + halfDabPx, padTop + plotH);
        ctx.stroke();
        ctx.setLineDash([]);

        ctx.fillStyle = '#29c7ff';
        ctx.font = `600 ${Math.round(9.5 * dpr)}px monospace`;
        ctx.textAlign = 'center';
        ctx.fillText('DAB+ 1.536 MHz OFDM', centerX, padTop + 13 * dpr);
      }
    };

    const drawGridAndScale = (
      ctx: CanvasRenderingContext2D,
      w: number,
      h: number,
      padLeft: number,
      padTop: number,
      padBottom: number,
      dpr: number,
    ) => {
      const plotW = w - padLeft;
      const plotH = h - padTop - padBottom;
      ctx.strokeStyle = 'rgba(0, 188, 255, 0.13)';
      ctx.lineWidth = 1;
      ctx.beginPath();
      for (let i = 1; i < 6; i++) {
        const gx = padLeft + (i * plotW) / 6;
        ctx.moveTo(gx, padTop);
        ctx.lineTo(gx, padTop + plotH);
      }
      ctx.stroke();

      // Horizontal dBFS guide lines + labels
      ctx.font = `${Math.round(9 * dpr)}px monospace`;
      ctx.textAlign = 'right';
      ctx.textBaseline = 'middle';
      DBFS_TICKS.forEach((db, idx) => {
        const y = padTop + (idx / (DBFS_TICKS.length - 1)) * plotH;
        ctx.strokeStyle = idx === DBFS_TICKS.length - 1 ? 'rgba(0, 188, 255, 0.25)' : 'rgba(0, 188, 255, 0.12)';
        ctx.setLineDash(idx === 0 || idx === DBFS_TICKS.length - 1 ? [] : [2 * dpr, 4 * dpr]);
        ctx.beginPath();
        ctx.moveTo(padLeft, y);
        ctx.lineTo(w, y);
        ctx.stroke();
        ctx.setLineDash([]);
        ctx.fillStyle = '#6e8a9f';
        ctx.fillText(`${db}`, padLeft - 5 * dpr, y);
      });
      ctx.textBaseline = 'alphabetic';
    };

    const drawCarrierFlags = (
      ctx: CanvasRenderingContext2D,
      w: number,
      h: number,
      padLeft: number,
      padTop: number,
      padBottom: number,
      peaks: DetectedSpectrumPeak[],
      dpr: number,
    ) => {
      const plotW = w - padLeft;
      const plotH = h - padTop - padBottom;
      const usedX: number[] = [];
      ctx.font = `600 ${Math.round(9.5 * dpr)}px monospace`;
      ctx.textAlign = 'center';

      for (const pk of peaks) {
        const x = padLeft + pk.ratio * plotW;
        if (usedX.some((ux) => Math.abs(ux - x) < 74 * dpr)) continue;
        usedX.push(x);
        const y = padTop + (1 - pk.normLevel) * plotH;
        const label = pk.stationLabel
          ? `${(pk.frequencyHz / 1_000_000).toFixed(1)} ${pk.stationLabel}${pk.stationTag ? ` [${pk.stationTag}]` : ''}`
          : `${(pk.frequencyHz / 1_000_000).toFixed(2)}`;
        const tw = ctx.measureText(label).width + 10 * dpr;
        const clampedX = Math.max(padLeft + tw / 2 + 2, Math.min(w - tw / 2 - 2, x));
        const boxY = Math.max(padTop + 4 * dpr, y - 22 * dpr);

        ctx.strokeStyle = pk.stationTag === 'HD' ? 'rgba(255, 154, 46, 0.7)' : 'rgba(107, 255, 0, 0.6)';
        ctx.lineWidth = dpr;
        ctx.beginPath();
        ctx.moveTo(x, y - 3 * dpr);
        ctx.lineTo(x, boxY + 14 * dpr);
        ctx.stroke();

        ctx.fillStyle = 'rgba(0, 0, 0, 0.92)';
        ctx.fillRect(clampedX - tw / 2, boxY, tw, 15 * dpr);
        ctx.strokeStyle = pk.stationTag === 'HD' ? 'rgba(255, 154, 46, 0.8)' : 'rgba(0, 191, 255, 0.65)';
        ctx.strokeRect(clampedX - tw / 2, boxY, tw, 15 * dpr);

        ctx.fillStyle = pk.stationTag === 'HD' ? '#ffbe6b' : '#d9f9c7';
        ctx.fillText(label, clampedX, boxY + 10.5 * dpr);
      }
    };

    const drawFrame = (now: number) => {
      const cfg = propsRef.current;
      const frozenSig = `${cfg.viewMode}|${cfg.hoverRatio}|${cfg.palette}|${cfg.showPeakHold}|${cfg.showAverageTrace}|${cfg.showCarrierLabels}|${cfg.frequencyHz}|${cfg.spanHz}|${cfg.digitalOverlay}|${cfg.graphicsEnabled}`;
      if (cfg.frozen && frozenSig === lastFrozenSigRef.current) {
        return;
      }
      if (cfg.frozen) {
        lastFrozenSigRef.current = frozenSig;
      } else {
        lastFrozenSigRef.current = '';
      }

      const raw = binsRef.current;
      const smooth = smoothBinsRef.current;
      const avg = avgBinsRef.current;
      const peak = peakHoldRef.current;
      const caps = barCapsRef.current;
      const dpr = Math.min(1.5, window.devicePixelRatio || 1);

      const prevTime = lastFrameTimeRef.current;
      const dtMs = prevTime > 0 ? Math.min(50, Math.max(1, now - prevTime)) : 16.6667;
      lastFrameTimeRef.current = now;

      const ridgeMs = Math.max(55, waterfallScrollMs(cfg.speed));

      if (cfg.graphicsEnabled && !cfg.frozen && raw) {
        const smoothAlpha = expSmoothingAlpha(dtMs, 26);
        const avgAlpha = expSmoothingAlpha(dtMs, 900);
        const peakDecay = dtDecayFactor(0.9965, dtMs);
        const capDrop = 0.2 * (dtMs / 1000);

        for (let i = 0; i < 64; i++) {
          const v = raw[i] ?? 0;
          smooth[i] += (v - smooth[i]) * smoothAlpha;
          avg[i] = avg[i] === 0 ? smooth[i] : avg[i] + (smooth[i] - avg[i]) * avgAlpha;
          peak[i] = Math.max(peak[i] * peakDecay, smooth[i]);
          caps[i] = Math.max(caps[i] - capDrop, smooth[i]);
        }

        // Update Phosphor DPO density buffer only when Phosphor view is active (dt-normalized)
        if (cfg.viewMode === 'persistence') {
          const dpo = dpoGridRef.current;
          const dpoDecay = dtDecayFactor(0.968, dtMs);
          const energyScale = Math.min(1.8, dtMs / 16.6667) * 0.16;
          for (let k = 0; k < dpo.length; k++) {
            dpo[k] *= dpoDecay;
          }
          for (let col = 0; col < DPO_COLS; col++) {
            const val = sampleSpline(smooth, col / (DPO_COLS - 1));
            const rowCenter = (1 - val) * (DPO_ROWS - 1);
            const r0 = Math.floor(rowCenter);
            for (let dr = -2; dr <= 2; dr++) {
              const rr = r0 + dr;
              if (rr < 0 || rr >= DPO_ROWS) continue;
              const dist = Math.abs(rr - rowCenter);
              const energy = Math.max(0, 1 - dist * 0.48) * energyScale;
              const idx = rr * DPO_COLS + col;
              dpo[idx] = Math.min(1, dpo[idx] + energy);
            }
          }
        }

        // Keep slice[0] live every frame and shift history smoothly at controlled speed
        const slices = ridgeHistoryRef.current;
        if (lastRidgePushRef.current === 0) {
          lastRidgePushRef.current = now;
        }
        if (now - lastRidgePushRef.current >= ridgeMs) {
          lastRidgePushRef.current = now;
          const recycled = slices.pop()!;
          recycled.set(smooth);
          slices.unshift(recycled);
        } else {
          slices[0].set(smooth);
        }
      }

      const safeSpan = cfg.spanHz > 0 ? cfg.spanHz : 960_000;
      const primaryCanvas = primaryCanvasRef.current;
      const primaryHost = primaryWrapRef.current;

      if (primaryCanvas && primaryHost) {
        if (sizeCache.primaryW < 8) syncHostSizes();
        resizeCanvasToCached(primaryCanvas, sizeCache.primaryW, sizeCache.primaryH);
        const ctx = primaryCanvas.getContext('2d', { alpha: false });
        if (ctx) {
          const w = primaryCanvas.width;
          const h = primaryCanvas.height;
          ctx.fillStyle = '#000000';
          ctx.fillRect(0, 0, w, h);

          if (!cfg.graphicsEnabled) {
            ctx.fillStyle = '#8fa6b8';
            ctx.font = `600 ${Math.round(13 * dpr)}px monospace`;
            ctx.textAlign = 'center';
            ctx.fillText('SPECTRUM GRAPHICS PAUSED (Enable in Settings)', w / 2, h / 2);
          } else if (cfg.viewMode === 'terrain') {
            // ================= MODE 3: 2.5D 3D RF RIDGE CASCADE =================
            const padX = Math.round(22 * dpr);
            const topY = Math.round(24 * dpr);
            const bottomY = h - Math.round(24 * dpr);
            const depthSpanY = (bottomY - topY) * 0.62;
            const maxPeakH = (bottomY - topY) * 0.48;
            const slices = ridgeHistoryRef.current;

            // Perspective frequency corridor rails on floor
            const getSliceGeom = (sliceIdx: number) => {
              const tDepth = sliceIdx / Math.max(1, RIDGE_SLICES - 1); // 0 = front, 1 = back
              const widthScale = 1 - tDepth * 0.24;
              const sliceW = (w - padX * 2) * widthScale;
              const leftX = (w - sliceW) / 2;
              const baseY = bottomY - tDepth * depthSpanY;
              return { tDepth, sliceW, leftX, baseY };
            };

            const front = getSliceGeom(0);
            const back = getSliceGeom(RIDGE_SLICES - 1);

            // Floor grid rails
            ctx.strokeStyle = 'rgba(0, 188, 255, 0.14)';
            ctx.lineWidth = dpr;
            for (let g = 0; g <= 4; g++) {
              const r = g / 4;
              ctx.beginPath();
              ctx.moveTo(front.leftX + r * front.sliceW, front.baseY);
              ctx.lineTo(back.leftX + r * back.sliceW, back.baseY);
              ctx.stroke();
            }

            // Center tuned spine + IBOC / DAB floor corridor
            if (cfg.digitalOverlay === 'hd_iboc') {
              const inR = NRSC5_PRIMARY_INNER_HZ / safeSpan;
              const outR = NRSC5_PRIMARY_OUTER_HZ / safeSpan;
              ctx.fillStyle = 'rgba(255, 154, 46, 0.09)';
              for (const sign of [-1, 1]) {
                const r1 = 0.5 + sign * inR;
                const r2 = 0.5 + sign * outR;
                ctx.beginPath();
                ctx.moveTo(front.leftX + r1 * front.sliceW, front.baseY);
                ctx.lineTo(front.leftX + r2 * front.sliceW, front.baseY);
                ctx.lineTo(back.leftX + r2 * back.sliceW, back.baseY);
                ctx.lineTo(back.leftX + r1 * back.sliceW, back.baseY);
                ctx.closePath();
                ctx.fill();
              }
            } else if (cfg.digitalOverlay === 'dab_ofdm') {
              const halfR = Math.min(0.49, DAB_ENSEMBLE_BANDWIDTH_HZ / 2 / safeSpan);
              ctx.fillStyle = 'rgba(41, 199, 255, 0.09)';
              ctx.beginPath();
              ctx.moveTo(front.leftX + (0.5 - halfR) * front.sliceW, front.baseY);
              ctx.lineTo(front.leftX + (0.5 + halfR) * front.sliceW, front.baseY);
              ctx.lineTo(back.leftX + (0.5 + halfR) * back.sliceW, back.baseY);
              ctx.lineTo(back.leftX + (0.5 - halfR) * back.sliceW, back.baseY);
              ctx.closePath();
              ctx.fill();
            }

            // Smooth fractional depth offset (0..1) so 3D ridges glide continuously at 60 FPS
            const ridgeFrac = cfg.frozen
              ? 0
              : Math.max(0, Math.min(1, (now - lastRidgePushRef.current) / ridgeMs));

            // Render back-to-front so foreground mountains cleanly occlude rear slices
            const samples = 64;
            for (let s = RIDGE_SLICES - 1; s >= 0; s--) {
              const slice = slices[s];
              const depthIdx = s === 0 ? 0 : Math.min(RIDGE_SLICES - 1, s - 1 + ridgeFrac);
              const { tDepth, sliceW, leftX, baseY } = getSliceGeom(depthIdx);
              const ampScale = 1 - tDepth * 0.42;

              // Find peak energy in slice for tint
              let maxV = 0;
              ctx.beginPath();
              ctx.moveTo(leftX, baseY + 6 * dpr);
              for (let j = 0; j <= samples; j++) {
                const u = j / samples;
                const v = sampleSpline(slice, u);
                if (v > maxV) maxV = v;
                const px = leftX + u * sliceW;
                const py = baseY - v * maxPeakH * ampScale;
                ctx.lineTo(px, py);
              }
              ctx.lineTo(leftX + sliceW, baseY + 6 * dpr);
              ctx.closePath();

              // Occlusion fill (pure OLED black ridge body)
              const shade = Math.round((1 - tDepth) * 6);
              ctx.fillStyle = `rgba(${shade}, ${shade + 4}, ${shade + 8}, 0.96)`;
              ctx.fill();

              // Luminous palette stroke
              ctx.beginPath();
              for (let j = 0; j <= samples; j++) {
                const u = j / samples;
                const v = sampleSpline(slice, u);
                const px = leftX + u * sliceW;
                const py = baseY - v * maxPeakH * ampScale;
                if (j === 0) ctx.moveTo(px, py);
                else ctx.lineTo(px, py);
              }
              if (s === 0) {
                ctx.strokeStyle = '#6bff00';
                ctx.lineWidth = Math.max(2, 1.9 * dpr);
              } else {
                const [r, g, b] = waterfallRgb(cfg.palette, Math.min(1, 0.25 + maxV * 0.72));
                const alpha = Math.max(0.16, 0.85 * (1 - tDepth * 0.78));
                ctx.strokeStyle = `rgba(${r}, ${g}, ${b}, ${alpha.toFixed(2)})`;
                ctx.lineWidth = Math.max(1, (1.4 - tDepth * 0.6) * dpr);
              }
              ctx.stroke();
            }

            // Front center marker
            ctx.strokeStyle = 'rgba(107, 255, 0, 0.75)';
            ctx.lineWidth = 1.2 * dpr;
            ctx.beginPath();
            ctx.moveTo(w / 2, topY);
            ctx.lineTo(w / 2, bottomY);
            ctx.stroke();

            if (cfg.hoverRatio !== null) {
              const hx = front.leftX + cfg.hoverRatio * front.sliceW;
              ctx.strokeStyle = 'rgba(255, 255, 255, 0.45)';
              ctx.setLineDash([4 * dpr, 4 * dpr]);
              ctx.beginPath();
              ctx.moveTo(hx, topY);
              ctx.lineTo(hx, bottomY);
              ctx.stroke();
              ctx.setLineDash([]);
            }
          } else if (cfg.viewMode === 'persistence') {
            // ================= MODE 2: PHOSPHOR DENSITY (DPO) =================
            const padLeft = Math.round(34 * dpr);
            const padTop = Math.round(14 * dpr);
            const padBottom = Math.round(22 * dpr);
            const plotW = w - padLeft;
            const plotH = h - padTop - padBottom;

            drawGridAndScale(ctx, w, h, padLeft, padTop, padBottom, dpr);
            drawDigitalOverlays(
              ctx,
              w,
              h,
              padLeft,
              padTop,
              padBottom,
              safeSpan,
              cfg.filterBandwidthHz,
              cfg.digitalOverlay,
              dpr,
            );

            // Render phosphor grid onto cached offscreen canvas then scale smoothly
            if (!dpoOffscreenRef.current) {
              const oc = document.createElement('canvas');
              oc.width = DPO_COLS;
              oc.height = DPO_ROWS;
              dpoOffscreenRef.current = oc;
            }
            const oc = dpoOffscreenRef.current;
            const octx = oc.getContext('2d');
            if (octx) {
              if (!dpoImageRef.current) {
                dpoImageRef.current = octx.createImageData(DPO_COLS, DPO_ROWS);
              }
              const img = dpoImageRef.current;
              const dpo = dpoGridRef.current;
              const gainMul = 0.8 + cfg.contrastLevel * 0.16;
              for (let i = 0; i < dpo.length; i++) {
                const v = Math.min(1, dpo[i] * gainMul);
                const o = i * 4;
                if (v < 0.025) {
                  img.data[o + 3] = 0;
                } else {
                  const [r, g, b] = phosphorRgb(v);
                  img.data[o] = r;
                  img.data[o + 1] = g;
                  img.data[o + 2] = b;
                  img.data[o + 3] = Math.min(255, Math.round(45 + v * 210));
                }
              }
              octx.putImageData(img, 0, 0);
              ctx.imageSmoothingEnabled = true;
              ctx.drawImage(oc, padLeft, padTop, plotW, plotH);
            }

            // Overlay Peak Hold & live hairline
            if (cfg.showPeakHold) {
              ctx.beginPath();
              for (let j = 0; j <= 180; j++) {
                const u = j / 180;
                const x = padLeft + u * plotW;
                const y = padTop + (1 - sampleSpline(peak, u)) * plotH;
                if (j === 0) ctx.moveTo(x, y);
                else ctx.lineTo(x, y);
              }
              ctx.strokeStyle = 'rgba(255, 178, 72, 0.72)';
              ctx.lineWidth = 1.2 * dpr;
              ctx.stroke();
            }

            // Crisp live center trace
            ctx.beginPath();
            for (let j = 0; j <= 180; j++) {
              const u = j / 180;
              const x = padLeft + u * plotW;
              const y = padTop + (1 - sampleSpline(smooth, u)) * plotH;
              if (j === 0) ctx.moveTo(x, y);
              else ctx.lineTo(x, y);
            }
            ctx.strokeStyle = 'rgba(220, 255, 240, 0.9)';
            ctx.lineWidth = 1.4 * dpr;
            ctx.stroke();

            // Center marker & labels
            ctx.strokeStyle = 'rgba(107, 255, 0, 0.75)';
            ctx.lineWidth = 1.3 * dpr;
            ctx.beginPath();
            ctx.moveTo(padLeft + plotW / 2, padTop);
            ctx.lineTo(padLeft + plotW / 2, padTop + plotH);
            ctx.stroke();

            if (cfg.showCarrierLabels && cfg.peaks.length > 0 && cfg.digitalOverlay !== 'dab_ofdm') {
              drawCarrierFlags(ctx, w, h, padLeft, padTop, padBottom, cfg.peaks, dpr);
            }

            if (cfg.hoverRatio !== null) {
              const hx = padLeft + cfg.hoverRatio * plotW;
              ctx.strokeStyle = 'rgba(255, 255, 255, 0.45)';
              ctx.setLineDash([4 * dpr, 4 * dpr]);
              ctx.beginPath();
              ctx.moveTo(hx, padTop);
              ctx.lineTo(hx, padTop + plotH);
              ctx.stroke();
              ctx.setLineDash([]);
            }
          } else if (cfg.viewMode === 'bars') {
            // ================= MODE 4: BROADCAST SEGMENTED LED BARGRAPH =================
            const padLeft = Math.round(34 * dpr);
            const padTop = Math.round(14 * dpr);
            const padBottom = Math.round(22 * dpr);
            const plotW = w - padLeft;
            const plotH = h - padTop - padBottom;

            drawGridAndScale(ctx, w, h, padLeft, padTop, padBottom, dpr);
            drawDigitalOverlays(
              ctx,
              w,
              h,
              padLeft,
              padTop,
              padBottom,
              safeSpan,
              cfg.filterBandwidthHz,
              cfg.digitalOverlay,
              dpr,
            );

            const cols = 64;
            const colStep = plotW / cols;
            const barW = Math.max(2 * dpr, colStep - 2 * dpr);
            const segCount = 24;
            const segH = Math.max(2 * dpr, (plotH - segCount * dpr) / segCount);

            for (let i = 0; i < cols; i++) {
              const x = padLeft + i * colStep + (colStep - barW) / 2;
              const litSegs = Math.round(smooth[i] * segCount);
              for (let s = 0; s < segCount; s++) {
                const segTop = padTop + plotH - (s + 1) * (segH + dpr);
                if (s < litSegs) {
                  const pct = s / segCount;
                  ctx.fillStyle =
                    pct > 0.84
                      ? '#ff4d4d'
                      : pct > 0.66
                        ? '#ffbe3b'
                        : pct > 0.42
                          ? '#29c7ff'
                          : '#6bff00';
                } else {
                  ctx.fillStyle = 'rgba(18, 34, 49, 0.45)';
                }
                ctx.fillRect(x, segTop, barW, segH);
              }
              // Falling Peak Cap
              if (cfg.showPeakHold) {
                const capSeg = Math.min(segCount - 1, Math.max(0, Math.round(caps[i] * segCount)));
                const capY = padTop + plotH - (capSeg + 1) * (segH + dpr);
                ctx.fillStyle = '#ffe58f';
                ctx.fillRect(x, capY, barW, Math.max(2 * dpr, segH * 0.7));
              }
            }

            ctx.strokeStyle = 'rgba(107, 255, 0, 0.72)';
            ctx.lineWidth = 1.2 * dpr;
            ctx.beginPath();
            ctx.moveTo(padLeft + plotW / 2, padTop);
            ctx.lineTo(padLeft + plotW / 2, padTop + plotH);
            ctx.stroke();

            if (cfg.showCarrierLabels && cfg.peaks.length > 0 && cfg.digitalOverlay !== 'dab_ofdm') {
              drawCarrierFlags(ctx, w, h, padLeft, padTop, padBottom, cfg.peaks, dpr);
            }

            if (cfg.hoverRatio !== null) {
              const hx = padLeft + cfg.hoverRatio * plotW;
              ctx.strokeStyle = 'rgba(255, 255, 255, 0.45)';
              ctx.setLineDash([4 * dpr, 4 * dpr]);
              ctx.beginPath();
              ctx.moveTo(hx, padTop);
              ctx.lineTo(hx, padTop + plotH);
              ctx.stroke();
              ctx.setLineDash([]);
            }
          } else {
            // ================= MODE 1 (SPLIT) & MODE 5 TOP (WIDEBAND PANORAMA) =================
            const padLeft = Math.round(34 * dpr);
            const padTop = Math.round(14 * dpr);
            const padBottom = Math.round(22 * dpr);
            const plotW = w - padLeft;
            const plotH = h - padTop - padBottom;
            const centerX = padLeft + plotW / 2;

            drawGridAndScale(ctx, w, h, padLeft, padTop, padBottom, dpr);
            drawDigitalOverlays(
              ctx,
              w,
              h,
              padLeft,
              padTop,
              padBottom,
              safeSpan,
              cfg.filterBandwidthHz,
              cfg.digitalOverlay,
              dpr,
            );

            // Highlight zoomed channel window when in Dual-Zoom mode
            if (cfg.viewMode === 'dual') {
              const zoomSpan = cfg.digitalOverlay === 'dab_ofdm' ? 2_000_000 : 600_000;
              const zoomHalfPx = Math.min(plotW / 2 - 2, ((zoomSpan / 2) * plotW) / safeSpan);
              ctx.strokeStyle = 'rgba(107, 255, 0, 0.5)';
              ctx.lineWidth = 1.2 * dpr;
              ctx.strokeRect(centerX - zoomHalfPx, padTop + 1, zoomHalfPx * 2, plotH - 2);
            }

            // Rolling Average trace (soft cyan)
            if (cfg.showAverageTrace) {
              ctx.beginPath();
              for (let j = 0; j <= 200; j++) {
                const u = j / 200;
                const x = padLeft + u * plotW;
                const y = padTop + (1 - sampleSpline(avg, u)) * plotH;
                if (j === 0) ctx.moveTo(x, y);
                else ctx.lineTo(x, y);
              }
              ctx.strokeStyle = 'rgba(41, 199, 255, 0.52)';
              ctx.lineWidth = 1.3 * dpr;
              ctx.stroke();
            }

            // Peak Hold trace (warm amber)
            if (cfg.showPeakHold) {
              ctx.beginPath();
              for (let j = 0; j <= 200; j++) {
                const u = j / 200;
                const x = padLeft + u * plotW;
                const y = padTop + (1 - sampleSpline(peak, u)) * plotH;
                if (j === 0) ctx.moveTo(x, y);
                else ctx.lineTo(x, y);
              }
              ctx.strokeStyle = 'rgba(255, 166, 56, 0.65)';
              ctx.lineWidth = 1.3 * dpr;
              ctx.setLineDash([4 * dpr, 3 * dpr]);
              ctx.stroke();
              ctx.setLineDash([]);
            }

            // Smooth Catmull-Rom live spline + multi-stop gradient fill
            ctx.beginPath();
            for (let j = 0; j <= 220; j++) {
              const u = j / 220;
              const x = padLeft + u * plotW;
              const y = padTop + (1 - sampleSpline(smooth, u)) * plotH;
              if (j === 0) ctx.moveTo(x, y);
              else ctx.lineTo(x, y);
            }
            ctx.strokeStyle = '#6bff00';
            ctx.lineWidth = 2 * dpr;
            ctx.stroke();

            if (!cachedPrimaryGrad || cachedPrimaryGradH !== h) {
              const g = ctx.createLinearGradient(0, padTop, 0, padTop + plotH);
              g.addColorStop(0, 'rgba(107, 255, 0, 0.28)');
              g.addColorStop(0.55, 'rgba(0, 188, 255, 0.12)');
              g.addColorStop(1, 'rgba(0, 188, 255, 0.0)');
              cachedPrimaryGrad = g;
              cachedPrimaryGradH = h;
            }
            ctx.lineTo(w, padTop + plotH);
            ctx.lineTo(padLeft, padTop + plotH);
            ctx.closePath();
            ctx.fillStyle = cachedPrimaryGrad;
            ctx.fill();

            // Center tuned marker
            ctx.strokeStyle = 'rgba(107, 255, 0, 0.78)';
            ctx.lineWidth = 1.4 * dpr;
            ctx.beginPath();
            ctx.moveTo(centerX, padTop);
            ctx.lineTo(centerX, padTop + plotH);
            ctx.stroke();

            if (cfg.showCarrierLabels && cfg.peaks.length > 0 && cfg.digitalOverlay !== 'dab_ofdm') {
              drawCarrierFlags(ctx, w, h, padLeft, padTop, padBottom, cfg.peaks, dpr);
            }

            if (cfg.hoverRatio !== null) {
              const hx = padLeft + cfg.hoverRatio * plotW;
              ctx.strokeStyle = 'rgba(255, 255, 255, 0.45)';
              ctx.setLineDash([4 * dpr, 4 * dpr]);
              ctx.beginPath();
              ctx.moveTo(hx, padTop);
              ctx.lineTo(hx, padTop + plotH);
              ctx.stroke();
              ctx.setLineDash([]);
            }
          }
        }
      }

      // ================= SECONDARY CANVAS (WATERFALL or CHANNEL ZOOM MICROSCOPE) =================
      const secondaryCanvas = secondaryCanvasRef.current;
      const secondaryHost = secondaryWrapRef.current;
      if (secondaryCanvas && secondaryHost) {
        if (sizeCache.secondaryW < 8) syncHostSizes();
        resizeCanvasToCached(secondaryCanvas, sizeCache.secondaryW, sizeCache.secondaryH);
        const ctx = secondaryCanvas.getContext('2d', { alpha: false });
        if (ctx) {
          const w = secondaryCanvas.width;
          const h = secondaryCanvas.height;

          if (cfg.viewMode === 'dual') {
            // High-Resolution Channel Demodulator Microscope (±300 kHz FM/HD or ±1.0 MHz DAB+)
            ctx.fillStyle = '#000000';
            ctx.fillRect(0, 0, w, h);

            const padLeft = Math.round(34 * dpr);
            const padTop = Math.round(18 * dpr);
            const padBottom = Math.round(22 * dpr);
            const plotW = w - padLeft;
            const plotH = h - padTop - padBottom;
            const centerX = padLeft + plotW / 2;
            const zoomSpan = cfg.digitalOverlay === 'dab_ofdm' ? 2_000_000 : 600_000;

            drawGridAndScale(ctx, w, h, padLeft, padTop, padBottom, dpr);

            if (cfg.digitalOverlay === 'dab_ofdm') {
              // DAB+ 1.536 MHz OFDM brick-wall passband & guard zones
              const halfDabPx = ((DAB_ENSEMBLE_BANDWIDTH_HZ / 2) * plotW) / zoomSpan;
              ctx.fillStyle = 'rgba(41, 199, 255, 0.13)';
              ctx.fillRect(centerX - halfDabPx, padTop, halfDabPx * 2, plotH);
              ctx.strokeStyle = 'rgba(41, 199, 255, 0.85)';
              ctx.lineWidth = 1.4 * dpr;
              ctx.setLineDash([4 * dpr, 3 * dpr]);
              ctx.beginPath();
              ctx.moveTo(centerX - halfDabPx, padTop);
              ctx.lineTo(centerX - halfDabPx, padTop + plotH);
              ctx.moveTo(centerX + halfDabPx, padTop);
              ctx.lineTo(centerX + halfDabPx, padTop + plotH);
              ctx.stroke();
              ctx.setLineDash([]);
            } else {
              // FM ±75 kHz deviation core + ±129.4–198.4 kHz NRSC-5 IBOC primary sidebands
              const fmDevPx = (75_000 * plotW) / zoomSpan;
              ctx.fillStyle = 'rgba(107, 255, 0, 0.08)';
              ctx.fillRect(centerX - fmDevPx, padTop, fmDevPx * 2, plotH);
              ctx.strokeStyle = 'rgba(107, 255, 0, 0.45)';
              ctx.lineWidth = dpr;
              ctx.beginPath();
              ctx.moveTo(centerX - fmDevPx, padTop);
              ctx.lineTo(centerX - fmDevPx, padTop + plotH);
              ctx.moveTo(centerX + fmDevPx, padTop);
              ctx.lineTo(centerX + fmDevPx, padTop + plotH);
              ctx.stroke();

              const innerPx = (NRSC5_PRIMARY_INNER_HZ * plotW) / zoomSpan;
              const outerPx = (NRSC5_PRIMARY_OUTER_HZ * plotW) / zoomSpan;
              const bwPx = Math.max(2, outerPx - innerPx);
              ctx.fillStyle =
                cfg.digitalOverlay === 'hd_iboc'
                  ? 'rgba(255, 154, 46, 0.18)'
                  : 'rgba(255, 154, 46, 0.06)';
              ctx.fillRect(centerX - outerPx, padTop, bwPx, plotH);
              ctx.fillRect(centerX + innerPx, padTop, bwPx, plotH);
              ctx.strokeStyle =
                cfg.digitalOverlay === 'hd_iboc'
                  ? 'rgba(255, 154, 46, 0.85)'
                  : 'rgba(255, 154, 46, 0.35)';
              ctx.setLineDash([4 * dpr, 3 * dpr]);
              ctx.beginPath();
              ctx.moveTo(centerX - outerPx, padTop);
              ctx.lineTo(centerX - outerPx, padTop + plotH);
              ctx.moveTo(centerX - innerPx, padTop);
              ctx.lineTo(centerX - innerPx, padTop + plotH);
              ctx.moveTo(centerX + innerPx, padTop);
              ctx.lineTo(centerX + innerPx, padTop + plotH);
              ctx.moveTo(centerX + outerPx, padTop);
              ctx.lineTo(centerX + outerPx, padTop + plotH);
              ctx.stroke();
              ctx.setLineDash([]);

              ctx.font = `600 ${Math.round(9 * dpr)}px monospace`;
              ctx.textAlign = 'center';
              ctx.fillStyle = '#6bff00';
              ctx.fillText('FM ±75 kHz', centerX, padTop + 11 * dpr);
              ctx.fillStyle = cfg.digitalOverlay === 'hd_iboc' ? '#ffbe6b' : '#7c96aa';
              ctx.fillText('IBOC Lower', centerX - (innerPx + outerPx) / 2, padTop + 11 * dpr);
              ctx.fillText('IBOC Upper', centerX + (innerPx + outerPx) / 2, padTop + 11 * dpr);
            }

            // Sample zoomed region from the live spline
            if (cfg.graphicsEnabled) {
              ctx.beginPath();
              for (let j = 0; j <= 180; j++) {
                const u = j / 180;
                const offsetHz = (u - 0.5) * zoomSpan;
                const fullRatio = 0.5 + offsetHz / safeSpan;
                const val =
                  fullRatio >= 0 && fullRatio <= 1 ? sampleSpline(smooth, fullRatio) : 0.06;
                const x = padLeft + u * plotW;
                const y = padTop + (1 - val) * plotH;
                if (j === 0) ctx.moveTo(x, y);
                else ctx.lineTo(x, y);
              }
              ctx.strokeStyle = cfg.digitalOverlay === 'dab_ofdm' ? '#29c7ff' : '#6bff00';
              ctx.lineWidth = 2.2 * dpr;
              ctx.stroke();

              const zGrad = ctx.createLinearGradient(0, padTop, 0, padTop + plotH);
              zGrad.addColorStop(
                0,
                cfg.digitalOverlay === 'dab_ofdm'
                  ? 'rgba(41, 199, 255, 0.28)'
                  : 'rgba(107, 255, 0, 0.26)',
              );
              zGrad.addColorStop(1, 'rgba(0, 188, 255, 0)');
              ctx.lineTo(w, padTop + plotH);
              ctx.lineTo(padLeft, padTop + plotH);
              ctx.closePath();
              ctx.fillStyle = zGrad;
              ctx.fill();
            }

            // Offset ticks along bottom (-300k .. 0 .. +300k OR -1.0M .. 0 .. +1.0M)
            ctx.fillStyle = '#8fa6b8';
            ctx.font = `${Math.round(9.5 * dpr)}px monospace`;
            const ticks =
              cfg.digitalOverlay === 'dab_ofdm'
                ? ['-1.0 MHz', '-500 kHz', '0 kHz (Center)', '+500 kHz', '+1.0 MHz']
                : ['-300 kHz', '-150 kHz', '0 kHz (Carrier)', '+150 kHz', '+300 kHz'];
            ticks.forEach((lbl, idx) => {
              const tx = padLeft + (idx / (ticks.length - 1)) * plotW;
              ctx.textAlign =
                idx === 0 ? 'left' : idx === ticks.length - 1 ? 'right' : 'center';
              ctx.fillText(lbl, tx, h - 6 * dpr);
            });
          } else {
            // Zero-Copy O(1) Circular Ring-Buffer Waterfall Canvas (used in Split and Bars modes)
            // Writes only 1-2 scanlines at writeRow and composites in two GPU blits (zero self-blit stalls).
            const padLeftPx = Math.round(34 * dpr);
            const plotWPx = Math.max(8, w - padLeftPx);

            if (!fallBufCanvasRef.current) {
              fallBufCanvasRef.current = document.createElement('canvas');
            }
            const bufCanvas = fallBufCanvasRef.current;
            const bufResized = bufCanvas.width !== plotWPx || bufCanvas.height !== h;
            if (bufResized) {
              bufCanvas.width = plotWPx;
              bufCanvas.height = h;
              const bctx = bufCanvas.getContext('2d', { alpha: false });
              if (bctx) {
                bctx.fillStyle = '#000000';
                bctx.fillRect(0, 0, plotWPx, h);
              }
              fallWriteRowRef.current = 0;
              fallStripImageRef.current = null;
            }

            const bctx = bufCanvas.getContext('2d', { alpha: false });
            if (bctx) {
              if (!fallStripImageRef.current || fallStripImageRef.current.width !== plotWPx) {
                fallStripImageRef.current = bctx.createImageData(plotWPx, 1);
              }

              const rowsToShift =
                cfg.graphicsEnabled && !cfg.frozen
                  ? fallScrollAccRef.current.advance(dtMs, waterfallScrollPxPerSec(cfg.speed) * dpr)
                  : 0;

              if (rowsToShift > 0) {
                // Render single 1px scanline using cached 256-entry RGBA palette LUT
                const strip = fallStripImageRef.current;
                const data = strip.data;
                const lut = getWaterfallPaletteLut(cfg.palette);
                const gainMul = 0.68 + Math.max(1, Math.min(7, cfg.contrastLevel)) * 0.14;
                const invDenom = 1 / Math.max(1, plotWPx - 1);

                for (let x = 0; x < plotWPx; x++) {
                  const rawVal = sampleSpline(smooth, x * invDenom);
                  const v = Math.max(0, Math.min(1, (rawVal - 0.07) * gainMul + 0.04));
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

              // Composite circular ring buffer onto visible canvas: oldest at top (PAST), newest at bottom (NOW)
              ctx.fillStyle = '#000000';
              ctx.fillRect(0, 0, padLeftPx, h);
              const head = fallWriteRowRef.current;
              const topPartH = h - head;
              if (topPartH > 0) {
                ctx.drawImage(bufCanvas, 0, head, plotWPx, topPartH, padLeftPx, 0, plotWPx, topPartH);
              }
              if (head > 0) {
                ctx.drawImage(bufCanvas, 0, 0, plotWPx, head, padLeftPx, topPartH, plotWPx, head);
              }

              ctx.strokeStyle = 'rgba(107, 255, 0, 0.5)';
              ctx.lineWidth = dpr;
              ctx.beginPath();
              ctx.moveTo(padLeftPx + plotWPx / 2, 0);
              ctx.lineTo(padLeftPx + plotWPx / 2, h);
              ctx.stroke();

              // Vertical time cue in left gutter
              ctx.fillStyle = '#5c788e';
              ctx.font = `${Math.round(8.5 * dpr)}px monospace`;
              ctx.textAlign = 'right';
              ctx.fillText('NOW', padLeftPx - 5 * dpr, h - 6 * dpr);
              ctx.fillText('PAST', padLeftPx - 5 * dpr, 12 * dpr);

              if (cfg.hoverRatio !== null) {
                const hx = padLeftPx + cfg.hoverRatio * plotWPx;
                ctx.strokeStyle = 'rgba(255, 255, 255, 0.45)';
                ctx.setLineDash([4 * dpr, 4 * dpr]);
                ctx.beginPath();
                ctx.moveTo(hx, 0);
                ctx.lineTo(hx, h);
                ctx.stroke();
                ctx.setLineDash([]);
              }
            }
          }
        }
      }
    };

    let rafId = 0;
    const loop = (now: number) => {
      if (!document.hidden) {
        drawFrame(now);
      } else {
        lastFrameTimeRef.current = now;
      }
      rafId = window.requestAnimationFrame(loop);
    };

    drawNowRef.current = () => {
      lastFrozenSigRef.current = '';
      syncHostSizes();
      drawFrame(performance.now());
    };
    rafId = window.requestAnimationFrame(loop);
    return () => {
      window.cancelAnimationFrame(rafId);
      ro.disconnect();
      drawNowRef.current = null;
    };
  }, [binsRef]);

  const computePointerReading = (e: React.MouseEvent<HTMLDivElement>) => {
    const rect = e.currentTarget.getBoundingClientRect();
    const padLeftCss = viewMode === 'terrain' ? 22 : 34;
    const padRightCss = viewMode === 'terrain' ? 22 : 0;
    const usableW = Math.max(1, rect.width - padLeftCss - padRightCss);
    const ratio = Math.max(0, Math.min(1, (e.clientX - rect.left - padLeftCss) / usableW));
    const safeSpan = spanHz > 0 ? spanHz : 960_000;
    const rawHz = frequencyHz + (ratio - 0.5) * safeSpan;
    const clampedHz = Math.max(minTuneHz, Math.min(maxTuneHz, Math.round(rawHz / 1000) * 1000));
    const deltaKhz = Math.round((clampedHz - frequencyHz) / 100) / 10;
    const levelNorm = sampleSpline(smoothBinsRef.current, ratio);
    return {
      ratio,
      hz: clampedHz,
      deltaKhz,
      dbfs: normToApproxDbfs(levelNorm),
    };
  };

  const handleMouseMove = (e: React.MouseEvent<HTMLDivElement>) => {
    setHoverInfo(computePointerReading(e));
  };

  const handleMouseLeave = () => {
    setHoverInfo(null);
  };

  const handleClickTune = (e: React.MouseEvent<HTMLDivElement>) => {
    if (disabled) return;
    const { hz } = computePointerReading(e);
    onTuneHz(hz);
  };

  const safeSpan = spanHz > 0 ? spanHz : 960_000;
  const axisTicks = [0, 0.25, 0.5, 0.75, 1].map((pos) =>
    formatAxisMhz(frequencyHz + (pos - 0.5) * safeSpan),
  );
  const showSecondaryPane = viewMode === 'split' || viewMode === 'bars' || viewMode === 'dual';
  const activeViewSpec = SPECTRUM_VIEW_MODES.find((m) => m.id === viewMode) ?? SPECTRUM_VIEW_MODES[0];

  return (
    <div className="space-y-3" data-testid="fm-spectrum-analyzer" data-view-mode={viewMode}>
      {/* Row 1: Spectrum View Mode Switcher + Trace Overlay Controls (single-row at desktop, zero clipping) */}
      <div className="flex flex-wrap items-center justify-between gap-2">
        {/* 5-Mode Spectrum View Selector */}
        <div
          className="flex flex-wrap items-center gap-1 bg-black p-1 rounded-[8px] border border-[#00bfff]/55"
          role="radiogroup"
          aria-label="Spectrum visualization mode"
        >
          {SPECTRUM_VIEW_MODES.map((m) => {
            const Icon = VIEW_ICONS[m.id];
            const active = viewMode === m.id;
            return (
              <button
                key={m.id}
                type="button"
                role="radio"
                aria-checked={active}
                aria-label={m.label}
                onClick={() => onChangeViewMode(m.id)}
                className={`min-h-[34px] px-2.5 inline-flex items-center gap-1.5 rounded-[6px] text-xs orc-display uppercase font-semibold whitespace-nowrap shrink-0 transition-colors ${
                  active
                    ? 'bg-[#0b4416] text-[#00d4ff] border border-[#5eff1a]'
                    : 'text-[#b8cbd9] hover:text-white border border-transparent hover:border-[#00bfff]/40'
                }`}
                title={`${m.label} — ${m.description}`}
              >
                <Icon className={`w-3.5 h-3.5 shrink-0 ${active ? 'text-[#6bff00]' : ''}`} />
                <span>{m.shortLabel}</span>
              </button>
            );
          })}
        </div>

        {/* Trace Toggles + Freeze + Palette/Speed */}
        <div className="flex flex-wrap items-center gap-1.5 text-xs">
          <button
            type="button"
            aria-pressed={showPeakHold}
            onClick={onTogglePeakHold}
            className={`min-h-[34px] px-2.5 rounded-[6px] border text-xs orc-display font-semibold whitespace-nowrap transition-colors ${
              showPeakHold
                ? 'border-[#ff9a2e] bg-[#241504] text-[#ffbe6b]'
                : 'border-[#00bfff]/45 bg-black text-[#8fa6b8] hover:text-white'
            }`}
          >
            Peak
          </button>

          <button
            type="button"
            aria-pressed={showAverageTrace}
            onClick={onToggleAverageTrace}
            className={`min-h-[34px] px-2.5 rounded-[6px] border text-xs orc-display font-semibold whitespace-nowrap transition-colors ${
              showAverageTrace
                ? 'border-[#00bfff] bg-[#062738] text-[#00d4ff]'
                : 'border-[#00bfff]/45 bg-black text-[#8fa6b8] hover:text-white'
            }`}
          >
            Avg
          </button>

          <button
            type="button"
            aria-pressed={showCarrierLabels}
            onClick={onToggleCarrierLabels}
            className={`min-h-[34px] px-2.5 rounded-[6px] border text-xs orc-display font-semibold whitespace-nowrap transition-colors ${
              showCarrierLabels
                ? 'border-[#5eff1a] bg-[#0b4416] text-[#6bff00]'
                : 'border-[#00bfff]/45 bg-black text-[#8fa6b8] hover:text-white'
            }`}
          >
            Labels
          </button>

          <button
            type="button"
            aria-pressed={frozen}
            onClick={() => setFrozen((f) => !f)}
            className={`min-h-[34px] px-2.5 inline-flex items-center gap-1 rounded-[6px] border text-xs orc-display font-semibold whitespace-nowrap transition-colors ${
              frozen
                ? 'border-[#ff3b3b] bg-[#2a0808] text-[#ff8a8a]'
                : 'border-[#00bfff]/50 bg-black text-white hover:border-[#00d4ff]'
            }`}
            title={frozen ? 'Resume live RF stream' : 'Freeze spectrum for inspection'}
          >
            {frozen ? <Play className="w-3 h-3" /> : <Pause className="w-3 h-3" />}
            <span>{frozen ? 'Resume' : 'Freeze'}</span>
          </button>

          <button
            type="button"
            onClick={handleResetPeaks}
            className="min-h-[34px] px-2 inline-flex items-center gap-1 rounded-[6px] border border-[#00bfff]/50 bg-black text-xs text-[#a8c5d9] hover:text-white hover:border-[#00d4ff] whitespace-nowrap"
            title="Reset peak hold and phosphor trail"
          >
            <RotateCcw className="w-3 h-3" />
            <span className="hidden sm:inline">Clear</span>
          </button>

          <select
            aria-label="Waterfall color palette"
            value={palette}
            onChange={(e) => onChangePalette(e.target.value as WaterfallPaletteId)}
            className="min-h-[34px] bg-black border border-[#00bfff]/60 rounded-[6px] px-2 text-xs text-white orc-tabular"
          >
            {WATERFALL_PALETTES.map((p) => (
              <option key={p} value={p}>
                PAL {p}
              </option>
            ))}
          </select>

          <select
            aria-label="Waterfall scroll speed"
            value={speed}
            onChange={(e) => onChangeSpeed(e.target.value as WaterfallSpeedId)}
            className="min-h-[34px] bg-black border border-[#00bfff]/60 rounded-[6px] px-2 text-xs text-white orc-tabular"
          >
            {WATERFALL_SPEEDS.map((s) => (
              <option key={s} value={s}>
                SPD {s}
              </option>
            ))}
          </select>
        </div>
      </div>

      {/* Live Crosshair & Mode Description Bar */}
      <div className="flex flex-wrap items-center justify-between gap-2 text-[11px] orc-tabular text-[#8fa6b8]">
        <span>{activeViewSpec.description}</span>
        <span>
          {hoverInfo ? (
            <span className="text-[#e8eef4]">
              Cursor <strong className="text-[#6bff00]">{formatCrosshairMhz(hoverInfo.hz)}</strong>
              {' · '}Δ {hoverInfo.deltaKhz >= 0 ? '+' : ''}
              {hoverInfo.deltaKhz.toFixed(1)} kHz
              {' · '}
              {hoverInfo.dbfs.toFixed(1)} dBFS
            </span>
          ) : (
            <span>
              {frozen ? 'DISPLAY FROZEN · ' : ''}Click spectrum to tune ·{' '}
              {digitalOverlay === 'dab_ofdm'
                ? 'Cyan mask: 1.536 MHz DAB+ OFDM'
                : digitalOverlay === 'hd_iboc'
                  ? 'Amber brackets: NRSC-5 IBOC ±129–198 kHz'
                  : `Cyan walls: ±${Math.round(filterBandwidthHz / 2000)} kHz IF passband`}
            </span>
          )}
        </span>
      </div>

      {/* Interactive Canvas Stack */}
      <div
        className={`flex flex-col gap-2 select-none ${disabled ? '' : 'cursor-crosshair'}`}
        onMouseMove={handleMouseMove}
        onMouseLeave={handleMouseLeave}
        onClick={handleClickTune}
        role="button"
        tabIndex={disabled ? -1 : 0}
        aria-label="Interactive RF spectrum analyzer; click to tune frequency"
      >
        {/* Primary Spectrum Canvas */}
        <div
          ref={primaryWrapRef}
          className={`relative w-full overflow-hidden rounded-[6px] border border-[#00bfff]/55 bg-black ${
            showSecondaryPane
              ? viewMode === 'dual'
                ? 'h-48 sm:h-52 lg:h-56'
                : 'h-52 sm:h-60 lg:h-64'
              : 'h-72 sm:h-80 lg:h-96'
          }`}
        >
          <canvas ref={primaryCanvasRef} className="absolute inset-0 h-full w-full" />
          <div className="pointer-events-none absolute top-1.5 left-10 text-[10px] orc-tabular tracking-wider text-[#8fa6b8] bg-black/85 px-1.5 py-0.5 rounded">
            {viewMode === 'terrain'
              ? '3D RF RIDGE CASCADE'
              : viewMode === 'persistence'
                ? 'PHOSPHOR DENSITY (DPO)'
                : viewMode === 'bars'
                  ? '64-BAND LED SPECTRUM'
                  : viewMode === 'dual'
                    ? 'WIDEBAND PANORAMA'
                    : 'LIVE FFT SPECTRUM'}
          </div>
          {frozen && (
            <div className="pointer-events-none absolute top-1.5 right-2 text-[10px] orc-tabular font-semibold tracking-wider text-[#ff8a8a] bg-[#2a0808]/95 border border-[#ff3b3b] px-2 py-0.5 rounded">
              HOLD
            </div>
          )}
          {/* Bottom Frequency Axis Ticks */}
          <div className="pointer-events-none absolute bottom-1 left-9 right-2 flex justify-between text-[10px] sm:text-[11px] orc-tabular text-[#8fa6b8]">
            {axisTicks.map((tick, idx) => (
              <span key={idx} className={idx === 1 || idx === 3 ? 'hidden sm:inline' : ''}>
                {tick} MHz
              </span>
            ))}
          </div>
        </div>

        {/* Secondary Canvas: Waterfall (Split / Bars) OR Channel Zoom Microscope (Dual) */}
        {showSecondaryPane && (
          <div
            ref={secondaryWrapRef}
            className={`relative w-full overflow-hidden rounded-[6px] border border-[#00bfff]/55 bg-black ${
              viewMode === 'bars' ? 'h-28 sm:h-32' : 'h-44 sm:h-52 lg:h-56'
            }`}
          >
            <canvas ref={secondaryCanvasRef} className="absolute inset-0 h-full w-full" />
            {viewMode === 'dual' && (
              <div className="pointer-events-none absolute top-1.5 left-10 text-[10px] orc-tabular tracking-wider text-[#00d4ff] bg-black/85 px-1.5 py-0.5 rounded">
                {digitalOverlay === 'dab_ofdm'
                  ? 'CHANNEL MICROSCOPE (±1.0 MHz · DAB+ OFDM)'
                  : 'CHANNEL MICROSCOPE (±300 kHz · FM + NRSC-5 IBOC)'}
              </div>
            )}
          </div>
        )}
      </div>

      {/* Live Detected Signal Peaks Quick-Jump Strip */}
      <div className="flex flex-wrap items-center gap-2 pt-1">
        <span className="text-[11px] orc-display font-semibold tracking-wider text-[#00d4ff] shrink-0">
          DETECTED PEAKS
        </span>
        {detectedPeaks.length > 0 ? (
          <div className="flex flex-wrap items-center gap-1.5">
            {detectedPeaks.map((pk) => {
              const isCenter = Math.abs(pk.deltaKhz) <= 25;
              return (
                <button
                  key={`${pk.binIndex}-${pk.frequencyHz}`}
                  type="button"
                  disabled={disabled}
                  onClick={() => onTuneHz(pk.frequencyHz)}
                  className={`min-h-[30px] px-2.5 rounded-[6px] border text-[11px] orc-tabular whitespace-nowrap transition-colors disabled:opacity-40 ${
                    isCenter
                      ? 'border-[#5eff1a] bg-[#0b4416] text-[#6bff00] font-semibold'
                      : pk.stationTag === 'HD'
                        ? 'border-[#ff9a2e]/75 bg-black text-[#ffbe6b] hover:border-[#ff9a2e]'
                        : 'border-[#00bfff]/50 bg-black text-[#e8eef4] hover:border-[#00d4ff]'
                  }`}
                >
                  {(pk.frequencyHz / 1_000_000).toFixed(pk.frequencyHz >= 170_000_000 ? 3 : 1)}{' '}
                  {pk.stationLabel ? pk.stationLabel : 'MHz'}
                  {pk.stationTag ? ` · ${pk.stationTag}` : ''} ({pk.approxDbfs.toFixed(0)} dB)
                </button>
              );
            })}
          </div>
        ) : (
          <span className="text-[11px] orc-tabular text-[#7c96aa]">
            Scanning span for carriers above noise floor…
          </span>
        )}
      </div>
    </div>
  );
};
