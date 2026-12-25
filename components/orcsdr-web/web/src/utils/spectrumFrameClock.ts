/**
 * Pure 60 FPS spectrum frame interpolation, dt-independent smoothing, and
 * continuous sub-pixel waterfall scroll accumulation.
 *
 * Eliminates the "short burst then freeze" visual artifact that occurs when
 * low-cadence RF snapshots (e.g. 4 Hz HTTP /api/spectrum on ESP32-P4 hardware
 * or 30 Hz WebSocket frames in preview) are fed into a fast per-frame EMA.
 */

export const DEFAULT_SPECTRUM_BINS = 64;

/**
 * Frame-rate-independent exponential smoothing factor:
 * alpha = 1 - exp(-dtMs / tauMs).
 * Running two 16.67 ms frames produces the exact same decay/response as one
 * 33.33 ms frame, keeping decay speed identical on 60 Hz, 120 Hz, and 30 Hz displays.
 */
export function expSmoothingAlpha(dtMs: number, tauMs: number): number {
  if (!Number.isFinite(dtMs) || dtMs <= 0) return 0;
  if (!Number.isFinite(tauMs) || tauMs <= 0) return 1;
  return 1 - Math.exp(-dtMs / tauMs);
}

/**
 * Frame-rate-independent multiplicative decay per frame:
 * Given a reference decay factor at 60 Hz (16.667 ms), returns the equivalent
 * decay multiplier for an arbitrary `dtMs`.
 */
export function dtDecayFactor(decayAt60Hz: number, dtMs: number): number {
  if (!Number.isFinite(dtMs) || dtMs <= 0) return 1;
  const clamped = Math.max(0.0001, Math.min(1, decayAt60Hz));
  return Math.pow(clamped, dtMs / 16.6667);
}

/**
 * Smoothstep easing on [0, 1] for C1-continuous inter-frame transitions
 * (zero velocity discontinuity at snapshot arrivals).
 */
export function smoothstep01(t: number): number {
  const c = t <= 0 ? 0 : t >= 1 ? 1 : t;
  return c * c * (3 - 2 * c);
}

/**
 * Interpolates discrete upstream FFT snapshots smoothly across the measured
 * inter-arrival interval so a 60 Hz requestAnimationFrame loop renders
 * continuous motion across the entire window instead of bursting and pausing.
 */
export class SpectrumInterpolator {
  readonly binCount: number;
  private readonly startBins: Float32Array;
  private readonly targetBins: Float32Array;
  private readonly currentBins: Float32Array;
  private segmentStartMs = 0;
  private segmentDurationMs: number;
  private lastArrivalMs = 0;
  private measuredIntervalMs: number;
  private initialized = false;

  constructor(binCount = DEFAULT_SPECTRUM_BINS, initialIntervalMs = 250) {
    this.binCount = binCount;
    this.startBins = new Float32Array(binCount);
    this.targetBins = new Float32Array(binCount);
    this.currentBins = new Float32Array(binCount);
    this.measuredIntervalMs = Math.max(16, Math.min(400, initialIntervalMs));
    this.segmentDurationMs = this.measuredIntervalMs;
  }

  /**
   * Push a newly arrived upstream FFT frame (normalized 0..1 or raw uint8 0..255).
   * Starts a fresh smooth interpolation segment from the current displayed state
   * to the new target over the adaptively measured arrival cadence.
   */
  pushSnapshot(
    bins: ArrayLike<number>,
    nowMs: number,
    options?: { isUint8?: boolean },
  ): void {
    const scale = options?.isUint8 ? 1 / 255 : 1;
    const len = Math.min(this.binCount, bins.length);

    if (!this.initialized) {
      for (let i = 0; i < len; i++) {
        const v = clamp01((bins[i] ?? 0) * scale);
        this.startBins[i] = v;
        this.targetBins[i] = v;
        this.currentBins[i] = v;
      }
      this.segmentStartMs = nowMs;
      this.lastArrivalMs = nowMs;
      this.initialized = true;
      return;
    }

    // Snapshot the current interpolated position as the new segment origin
    // so there is zero visual jump when an early or late packet arrives.
    this.sample(nowMs, this.currentBins);
    this.startBins.set(this.currentBins);

    for (let i = 0; i < len; i++) {
      this.targetBins[i] = clamp01((bins[i] ?? 0) * scale);
    }

    const rawDelta = nowMs - this.lastArrivalMs;
    if (rawDelta >= 12 && rawDelta <= 600) {
      // Smoothly adapt to actual arrival rate (e.g. 33 ms on WS or 250 ms on hardware HTTP)
      this.measuredIntervalMs = this.measuredIntervalMs * 0.7 + rawDelta * 0.3;
    }
    this.lastArrivalMs = nowMs;
    this.segmentStartMs = nowMs;
    // Slight 1.05x cushion ensures the trace is still gliding right as the next packet lands
    this.segmentDurationMs = Math.max(18, Math.min(360, this.measuredIntervalMs * 1.05));
  }

  /**
   * Sample the smoothly interpolated 64-bin spectrum at `nowMs` into `out`.
   */
  sample(nowMs: number, out: Float32Array): Float32Array {
    if (!this.initialized) {
      return out;
    }
    const elapsed = Math.max(0, nowMs - this.segmentStartMs);
    const t = this.segmentDurationMs > 0 ? Math.min(1, elapsed / this.segmentDurationMs) : 1;
    // Blend 70% linear + 30% smoothstep so motion stays visually steady across the full interval
    const eased = t * 0.7 + smoothstep01(t) * 0.3;
    const inv = 1 - eased;

    const len = Math.min(this.binCount, out.length);
    for (let i = 0; i < len; i++) {
      const v = this.startBins[i] * inv + this.targetBins[i] * eased;
      this.currentBins[i] = v;
      out[i] = v;
    }
    return out;
  }

  /**
   * Reset interpolation state immediately (e.g., on frequency retune or span change).
   */
  reset(): void {
    this.startBins.fill(0);
    this.targetBins.fill(0);
    this.currentBins.fill(0);
    this.initialized = false;
    this.lastArrivalMs = 0;
    this.segmentStartMs = 0;
  }

  getEstimatedCadenceMs(): number {
    return this.measuredIntervalMs;
  }
}

/**
 * Continuous sub-pixel scroll accumulator for 60 FPS waterfall scrolling.
 * Converts an arbitrary frame `dtMs` and speed (`pxPerSec`) into exact integer
 * rows to shift on this frame without 100 ms staircase pauses.
 */
export class WaterfallScrollAccumulator {
  private carryPx = 0;

  advance(dtMs: number, pxPerSec: number, maxRowsPerFrame = 6): number {
    if (!Number.isFinite(dtMs) || dtMs <= 0 || !Number.isFinite(pxPerSec) || pxPerSec <= 0) {
      return 0;
    }
    const clampedDt = Math.min(60, dtMs);
    this.carryPx += (pxPerSec * clampedDt) / 1000;
    const rows = Math.floor(this.carryPx);
    if (rows <= 0) return 0;
    this.carryPx -= rows;
    return Math.min(maxRowsPerFrame, rows);
  }

  reset(): void {
    this.carryPx = 0;
  }
}

function clamp01(v: number): number {
  return v <= 0 ? 0 : v >= 1 ? 1 : v;
}
