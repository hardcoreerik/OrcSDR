import React, { useEffect, useRef, useState } from 'react';
import type {
  Ft8DecoderState,
  Ft8DigitalMode,
  Ft8WaterfallPayload,
} from '../../types/orcsdr';
import {
  FT8_AUDIO_HIGH_HZ,
  FT8_AUDIO_LOW_HZ,
  slotSecondsText,
} from '../../utils/ft8Geo';

interface Ft8WaterfallCanvasProps {
  waterfall: Ft8WaterfallPayload | null;
  mode: Ft8DigitalMode;
  decoderState: Ft8DecoderState;
  clockValid: boolean;
  memFree: number;
  memLargest: number;
  memNeeded: number;
  memHolders: string;
  isPreview: boolean;
  onFreeMemory: () => void;
}

// Exact 256-entry palette ported from apps/orcsdr-tab5/ui/ft8_dashboard.cpp:417-437
// (dark blue -> cyan -> green -> yellow -> red)
const FT8_WF_LUT: Uint8Array = (() => {
  const lut = new Uint8Array(256 * 3);
  for (let i = 0; i < 256; i++) {
    const t = i / 255;
    let r = 0;
    let g = 0;
    let b = 0;
    if (t < 0.25) {
      r = 0;
      g = t * 2.0;
      b = 0.12 + t * 3.0;
    } else if (t < 0.5) {
      r = 0;
      g = 0.5 + (t - 0.25) * 2.0;
      b = 0.87 - (t - 0.25) * 3.4;
    } else if (t < 0.75) {
      r = (t - 0.5) * 4.0;
      g = 1.0;
      b = 0;
    } else {
      r = 1.0;
      g = 1.0 - (t - 0.75) * 4.0;
      b = 0;
    }
    const clamp01 = (x: number) => Math.max(0, Math.min(1, x));
    lut[i * 3] = Math.round(clamp01(r) * 255);
    lut[i * 3 + 1] = Math.round(clamp01(g) * 255);
    lut[i * 3 + 2] = Math.round(clamp01(b) * 255);
  }
  return lut;
})();

const HZ_TICKS = [500, 1000, 1500, 2000, 2500, 3000];

function decodeBase64Bytes(b64: string): Uint8Array {
  const bin = window.atob(b64);
  const out = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) {
    out[i] = bin.charCodeAt(i);
  }
  return out;
}

export const Ft8WaterfallCanvas: React.FC<Ft8WaterfallCanvasProps> = ({
  waterfall,
  mode,
  decoderState,
  clockValid,
  memFree,
  memLargest,
  memNeeded,
  memHolders,
  isPreview,
  onFreeMemory,
}) => {
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const [hoverHz, setHoverHz] = useState<number | null>(null);

  const showNoMemory = decoderState === 'no_memory';
  const showUnbound = decoderState === 'unbound';
  const showClockRequired = !showNoMemory && !showUnbound && !clockValid;
  const showWaterfall = !showNoMemory && !showUnbound && !showClockRequired;

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    if (!ctx) return;

    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const rect = canvas.getBoundingClientRect();
    const cssW = Math.max(240, Math.floor(rect.width));
    const cssH = Math.max(180, Math.floor(rect.height));

    if (canvas.width !== Math.floor(cssW * dpr) || canvas.height !== Math.floor(cssH * dpr)) {
      canvas.width = Math.floor(cssW * dpr);
      canvas.height = Math.floor(cssH * dpr);
    }

    ctx.save();
    ctx.scale(dpr, dpr);

    // Background matches Tab5 0x0021 deep navy-black
    ctx.fillStyle = '#030811';
    ctx.fillRect(0, 0, cssW, cssH);

    if (showWaterfall && waterfall && waterfall.rows > 0 && waterfall.bins > 0 && waterfall.data_b64) {
      const bytes = decodeBase64Bytes(waterfall.data_b64);
      const { rows, bins } = waterfall;
      const off = document.createElement('canvas');
      off.width = bins;
      off.height = rows;
      const octx = off.getContext('2d');
      if (octx) {
        const img = octx.createImageData(bins, rows);
        const dst = img.data;
        const total = Math.min(rows * bins, bytes.length);
        for (let i = 0; i < total; i++) {
          const v = bytes[i];
          const li = v * 3;
          const di = i * 4;
          dst[di] = FT8_WF_LUT[li];
          dst[di + 1] = FT8_WF_LUT[li + 1];
          dst[di + 2] = FT8_WF_LUT[li + 2];
          dst[di + 3] = 255;
        }
        octx.putImageData(img, 0, 0);
        ctx.imageSmoothingEnabled = false;
        ctx.drawImage(off, 0, 0, cssW, cssH);
      }
    }

    // Graticule: 500 Hz vertical lines + 4 horizontal time lines matching ft8_dashboard.cpp:441-447
    ctx.strokeStyle = 'rgba(72, 108, 134, 0.42)';
    ctx.lineWidth = 1;
    for (const hz of HZ_TICKS) {
      const x = Math.round(
        ((hz - FT8_AUDIO_LOW_HZ) / (FT8_AUDIO_HIGH_HZ - FT8_AUDIO_LOW_HZ)) * cssW,
      ) + 0.5;
      ctx.beginPath();
      ctx.moveTo(x, 0);
      ctx.lineTo(x, cssH);
      ctx.stroke();
    }

    ctx.strokeStyle = 'rgba(32, 62, 84, 0.45)';
    for (let row = 1; row < 5; row++) {
      const y = Math.round((row / 5) * cssH) + 0.5;
      ctx.beginPath();
      ctx.moveTo(0, y);
      ctx.lineTo(cssW, y);
      ctx.stroke();
    }

    // Crosshair hover guide
    if (hoverHz !== null && showWaterfall) {
      const x = Math.round(
        ((hoverHz - FT8_AUDIO_LOW_HZ) / (FT8_AUDIO_HIGH_HZ - FT8_AUDIO_LOW_HZ)) * cssW,
      ) + 0.5;
      ctx.strokeStyle = 'rgba(107, 255, 0, 0.75)';
      ctx.setLineDash([4, 3]);
      ctx.beginPath();
      ctx.moveTo(x, 0);
      ctx.lineTo(x, cssH);
      ctx.stroke();
      ctx.setLineDash([]);
    }

    ctx.restore();
  }, [waterfall, showWaterfall, hoverHz]);

  const handlePointerMove = (e: React.PointerEvent<HTMLCanvasElement>) => {
    const rect = e.currentTarget.getBoundingClientRect();
    const frac = Math.max(0, Math.min(1, (e.clientX - rect.left) / rect.width));
    const hz = Math.round(FT8_AUDIO_LOW_HZ + frac * (FT8_AUDIO_HIGH_HZ - FT8_AUDIO_LOW_HZ));
    setHoverHz(hz);
  };

  const slotSec = slotSecondsText(mode);

  return (
    <section className="orc-panel rounded-lg p-4 flex flex-col gap-2.5 h-full">
      <div className="flex items-center justify-between gap-2 flex-wrap">
        <div className="flex items-center gap-2">
          <h2 className="orc-display text-xs sm:text-sm font-semibold tracking-wider text-[#29c7ff]">
            CURRENT {slotSec} SECOND SLOT
          </h2>
          <span className="text-[11px] orc-tabular text-[#7c96aa]">
            200–3000 Hz Audio Passband
          </span>
        </div>
        <div className="text-[11px] orc-tabular text-[#8fa6b8]">
          {hoverHz !== null && showWaterfall ? (
            <span className="text-[#6bff00]">DF {hoverHz} Hz</span>
          ) : (
            <span>{isPreview ? 'Simulated Preview Waterfall' : 'Device Audio Waterfall'}</span>
          )}
        </div>
      </div>

      <div className="relative flex-1 min-h-[220px] sm:min-h-[256px] rounded border border-[#00bcff]/25 overflow-hidden bg-[#030811]">
        <canvas
          ref={canvasRef}
          onPointerMove={handlePointerMove}
          onPointerLeave={() => setHoverHz(null)}
          className="w-full h-full block cursor-crosshair"
        />

        {/* Authentic Tab5 overlay states from ft8_dashboard.cpp:576-604 */}
        {showNoMemory && (
          <div className="absolute inset-0 bg-[#040810]/90 flex flex-col items-center justify-center p-5 text-center gap-2">
            <div className="orc-display text-lg sm:text-xl font-bold text-[#ff3b3b]">
              NOT ENOUGH MEMORY
            </div>
            <p className="text-xs sm:text-sm text-[#a6bccd] orc-tabular">
              Free {(memFree / 1048576).toFixed(1)} MB, largest block {Math.floor(memLargest / 1024)} KB
              {memNeeded ? '' : '; the decoder needs more than is available.'}
            </p>
            {memNeeded > 0 && (
              <p className="text-xs text-[#8fa6b8] orc-tabular">
                The decoder could not allocate {(memNeeded / 1048576).toFixed(1)} MB.
              </p>
            )}
            <p className="text-xs sm:text-sm text-[#ff9a2e]">
              {memHolders
                ? `Held by other features: ${memHolders}`
                : 'Nothing a feature can release is holding it: restart OrcSDR to recover.'}
            </p>
            <button
              type="button"
              disabled={!memHolders}
              onClick={onFreeMemory}
              className="mt-2 min-h-[42px] px-5 rounded border border-[#00bcff]/60 bg-[#0b2135] text-xs font-semibold orc-display tracking-wider text-white hover:border-[#6bff00] hover:text-[#6bff00] disabled:opacity-40"
            >
              FREE MEMORY
            </button>
          </div>
        )}

        {showUnbound && (
          <div className="absolute inset-0 bg-[#040810]/85 flex flex-col items-center justify-center p-5 text-center gap-2">
            <div className="orc-display text-lg sm:text-xl font-bold text-[#ff9a2e]">
              DECODER NOT BOUND
            </div>
            <p className="text-xs sm:text-sm text-[#8fa6b8] max-w-md">
              UI/model sandbox is live; DSP samples are not being decoded yet.
            </p>
          </div>
        )}

        {showClockRequired && (
          <div className="absolute inset-0 bg-[#040810]/85 flex flex-col items-center justify-center p-5 text-center gap-2">
            <div className="orc-display text-lg sm:text-xl font-bold text-[#ff9a2e]">
              UTC CLOCK REQUIRED
            </div>
            <p className="text-xs sm:text-sm text-[#8fa6b8] max-w-md">
              {mode === 'ft4'
                ? 'FT4 receive slots need accurate 7.5 second UTC boundaries.'
                : 'FT8 / JS8 Normal slots need accurate 15 second UTC boundaries.'}
            </p>
          </div>
        )}

        {showWaterfall && (!waterfall || waterfall.sequence === 0) && (
          <div className="absolute inset-0 flex items-center justify-center pointer-events-none">
            <span className="orc-display text-base text-[#8fa6b8]">LISTENING...</span>
          </div>
        )}
      </div>

      {/* Bottom 500..3000 Hz audio pitch scale */}
      <div className="relative h-5 select-none">
        {HZ_TICKS.map((hz) => {
          const pct = ((hz - FT8_AUDIO_LOW_HZ) / (FT8_AUDIO_HIGH_HZ - FT8_AUDIO_LOW_HZ)) * 100;
          return (
            <span
              key={hz}
              style={{ left: `${pct}%` }}
              className="absolute -translate-x-1/2 text-[11px] orc-tabular text-[#8fa6b8]"
            >
              {hz === 3000 ? '3000' : hz}
            </span>
          );
        })}
      </div>
    </section>
  );
};
