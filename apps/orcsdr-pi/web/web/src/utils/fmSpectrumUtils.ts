// Pure RF spectrum math, peak detection, and visualization view-mode specs for FM / HD / DAB+.

export type SpectrumViewMode = 'split' | 'persistence' | 'terrain' | 'bars' | 'dual';

export interface SpectrumViewSpec {
  id: SpectrumViewMode;
  label: string;
  shortLabel: string;
  description: string;
}

export const SPECTRUM_VIEW_MODES: readonly SpectrumViewSpec[] = [
  {
    id: 'split',
    label: 'Split + Waterfall',
    shortLabel: 'Split',
    description: 'High-contrast spline trace with dBFS graticule and scrolling waterfall',
  },
  {
    id: 'persistence',
    label: 'Phosphor DPO',
    shortLabel: 'Phosphor',
    description: 'Digital phosphor density heatmap revealing modulation & intermittent spurs',
  },
  {
    id: 'terrain',
    label: '3D RF Ridge',
    shortLabel: '3D Ridge',
    description: '2.5D receding terrain cascade of live RF carriers and sideband shoulders',
  },
  {
    id: 'bars',
    label: 'LED Band Bars',
    shortLabel: 'LED Bars',
    description: 'Broadcast segmented LED bargraph with falling peak-hold caps',
  },
  {
    id: 'dual',
    label: 'Channel Zoom',
    shortLabel: 'Zoom',
    description: 'Wideband panorama paired with close-up FM/IBOC/DAB passband microscope',
  },
];

export const SPECTRUM_VIEW_MODE_IDS: readonly SpectrumViewMode[] = SPECTRUM_VIEW_MODES.map(
  (m) => m.id,
);

export interface SpectrumStationHint {
  frequencyHz: number;
  label: string;
  tag?: string;
}

export interface DetectedSpectrumPeak {
  binIndex: number;
  ratio: number; // 0..1 across canvas
  frequencyHz: number;
  deltaKhz: number;
  normLevel: number; // 0..1
  approxDbfs: number;
  stationLabel: string | null;
  stationTag: string | null;
}

/**
 * Map a normalized spectrum amplitude [0, 1] to an approximate display dBFS (-90..0 dBFS).
 */
export function normToApproxDbfs(norm: number): number {
  const clamped = Math.max(0, Math.min(1, Number.isFinite(norm) ? norm : 0));
  return Math.round((-90 + clamped * 84) * 10) / 10;
}

/**
 * Map a bin index [0..binCount-1] to center frequency in Hz for a given center & span.
 */
export function binToFreqHz(
  binIndex: number,
  binCount: number,
  centerHz: number,
  spanHz: number,
): number {
  const safeSpan = spanHz > 0 ? spanHz : 960_000;
  const denom = Math.max(1, binCount - 1);
  const ratio = Math.max(0, Math.min(1, binIndex / denom));
  return Math.round((centerHz + (ratio - 0.5) * safeSpan) / 1000) * 1000;
}

/**
 * Map a frequency in Hz to normalized [0..1] horizontal canvas position (or null if out of span).
 */
export function freqToSpanRatio(
  targetHz: number,
  centerHz: number,
  spanHz: number,
): number | null {
  if (!Number.isFinite(targetHz) || !Number.isFinite(centerHz) || spanHz <= 0) return null;
  const ratio = 0.5 + (targetHz - centerHz) / spanHz;
  if (ratio < 0 || ratio > 1) return null;
  return ratio;
}

/**
 * Estimate the median noise floor [0..1] of an FFT frame (robust against strong carriers).
 */
export function computeNoiseFloorNorm(bins: ArrayLike<number>): number {
  const n = bins.length;
  if (n === 0) return 0;
  const sorted: number[] = [];
  for (let i = 0; i < n; i++) {
    const v = bins[i];
    if (Number.isFinite(v)) sorted.push(v);
  }
  if (sorted.length === 0) return 0;
  sorted.sort((a, b) => a - b);
  // 35th percentile tracks the RF noise floor even when wideband DAB occupies 60% of the span
  const idx = Math.floor(sorted.length * 0.35);
  return sorted[Math.min(sorted.length - 1, idx)];
}

/**
 * Detect strongest distinct RF carrier peaks in a normalized spectrum buffer.
 */
export function detectSpectrumPeaks(params: {
  bins: ArrayLike<number>;
  centerHz: number;
  spanHz: number;
  minProminence?: number;
  minSeparationBins?: number;
  maxPeaks?: number;
  stationHints?: readonly SpectrumStationHint[];
}): DetectedSpectrumPeak[] {
  const {
    bins,
    centerHz,
    spanHz,
    minProminence = 0.16,
    minSeparationBins = 4,
    maxPeaks = 6,
    stationHints = [],
  } = params;

  const n = bins.length;
  if (n < 5) return [];

  const floor = computeNoiseFloorNorm(bins);
  const threshold = Math.min(0.85, floor + minProminence);

  const candidates: Array<{ idx: number; val: number }> = [];
  for (let i = 1; i < n - 1; i++) {
    const val = bins[i];
    if (!Number.isFinite(val) || val < threshold) continue;
    if (val >= bins[i - 1] && val >= bins[i + 1]) {
      candidates.push({ idx: i, val });
    }
  }

  // Sort highest amplitude first and enforce minimum bin spacing
  candidates.sort((a, b) => b.val - a.val);
  const chosen: Array<{ idx: number; val: number }> = [];
  for (const c of candidates) {
    if (chosen.some((ex) => Math.abs(ex.idx - c.idx) < minSeparationBins)) continue;
    chosen.push(c);
    if (chosen.length >= maxPeaks) break;
  }

  const safeSpan = spanHz > 0 ? spanHz : 960_000;
  const binHz = safeSpan / Math.max(1, n - 1);
  const matchToleranceHz = Math.max(45_000, binHz * 2.2);

  return chosen
    .sort((a, b) => a.idx - b.idx)
    .map((c) => {
      // Parabolic interpolation around peak bin for sharper frequency estimate
      const yL = bins[Math.max(0, c.idx - 1)] ?? c.val;
      const yC = c.val;
      const yR = bins[Math.min(n - 1, c.idx + 1)] ?? c.val;
      const denom = yL - 2 * yC + yR;
      const subShift = Math.abs(denom) > 1e-6 ? Math.max(-0.5, Math.min(0.5, (0.5 * (yL - yR)) / denom)) : 0;
      const refinedIdx = Math.max(0, Math.min(n - 1, c.idx + subShift));
      const ratio = refinedIdx / Math.max(1, n - 1);
      const rawHz = centerHz + (ratio - 0.5) * safeSpan;
      const freqHz = Math.round(rawHz / 1000) * 1000;

      // Match nearest station hint if within tolerance
      let bestHint: SpectrumStationHint | null = null;
      let bestDist = matchToleranceHz;
      for (const h of stationHints) {
        const d = Math.abs(h.frequencyHz - freqHz);
        if (d <= bestDist) {
          bestDist = d;
          bestHint = h;
        }
      }

      const displayHz = bestHint ? bestHint.frequencyHz : freqHz;
      const deltaKhz = Math.round((displayHz - centerHz) / 100) / 10;

      return {
        binIndex: c.idx,
        ratio,
        frequencyHz: displayHz,
        deltaKhz,
        normLevel: Math.max(0, Math.min(1, c.val)),
        approxDbfs: normToApproxDbfs(c.val),
        stationLabel: bestHint?.label ?? null,
        stationTag: bestHint?.tag ?? null,
      };
    });
}
