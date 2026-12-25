// Pure FM Broadcast domain utilities (band regions, dial scale math, NRSC-4-B RBDS PI decode,
// RTL-SDR discrete gain snapping, RF health classification, and bounded RDS history).
import {
  WATERFALL_PALETTES,
  WATERFALL_SPEEDS,
  type WaterfallPaletteId,
  type WaterfallSpeedId,
} from './waterfallPalettes';

export type FmRegionId = 'us' | 'eu' | 'jp' | 'full';

export interface FmRegionSpec {
  id: FmRegionId;
  label: string;
  shortLabel: string;
  minHz: number;
  maxHz: number;
  stepHz: number;
  deEmphasisUs: 75 | 50;
  oddOnly: boolean;
  description: string;
}

export const FM_REGIONS: Record<FmRegionId, FmRegionSpec> = {
  us: {
    id: 'us',
    label: 'North America (87.9 – 107.9 MHz)',
    shortLabel: 'US / NA',
    minHz: 87_900_000,
    maxHz: 107_900_000,
    stepHz: 200_000,
    deEmphasisUs: 75,
    oddOnly: true,
    description: '200 kHz odd-tenth channels · 75 µs de-emphasis · RBDS',
  },
  eu: {
    id: 'eu',
    label: 'Europe / ITU (87.5 – 108.0 MHz)',
    shortLabel: 'EU / ITU',
    minHz: 87_500_000,
    maxHz: 108_000_000,
    stepHz: 100_000,
    deEmphasisUs: 50,
    oddOnly: false,
    description: '100 kHz raster (50 kHz fine) · 50 µs de-emphasis · RDS',
  },
  jp: {
    id: 'jp',
    label: 'Japan (76.0 – 95.0 MHz)',
    shortLabel: 'JP',
    minHz: 76_000_000,
    maxHz: 95_000_000,
    stepHz: 100_000,
    deEmphasisUs: 50,
    oddOnly: false,
    description: '100 kHz raster · 50 µs de-emphasis · Wide FM',
  },
  full: {
    id: 'full',
    label: 'Full Receiver Range (76.0 – 108.0 MHz)',
    shortLabel: 'FULL',
    minHz: 76_000_000,
    maxHz: 108_000_000,
    stepHz: 100_000,
    deEmphasisUs: 75,
    oddOnly: false,
    description: 'Complete Tab5 FM band · 76.0 – 108.0 MHz',
  },
};

export const FM_REGION_LIST: FmRegionSpec[] = [
  FM_REGIONS.us,
  FM_REGIONS.eu,
  FM_REGIONS.jp,
  FM_REGIONS.full,
];

export const DEFAULT_RTL_GAIN_STEPS_TENTH_DB: readonly number[] = [
  0, 9, 14, 27, 37, 77, 87, 125, 144, 157, 166, 197, 207, 229, 254, 280,
  297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496,
];

export function formatFmMhz(hz?: number | null): string {
  if (hz === undefined || hz === null || !Number.isFinite(hz) || hz <= 0) return '—';
  return (hz / 1_000_000).toFixed(1);
}

export function formatFmMhzExact(hz?: number | null): string {
  if (hz === undefined || hz === null || !Number.isFinite(hz) || hz <= 0) return '—';
  const mhz = hz / 1_000_000;
  return Math.round(hz) % 100_000 === 0 ? mhz.toFixed(1) : mhz.toFixed(2);
}

export function formatSpanMhz(spanHz?: number | null): string {
  if (!spanHz || !Number.isFinite(spanHz) || spanHz <= 0) return '—';
  return `${(spanHz / 1_000_000).toFixed(2)} MHz`;
}

export function formatBandwidthKhz(bwHz?: number | null): string {
  if (!bwHz || !Number.isFinite(bwHz) || bwHz <= 0) return '—';
  return `${Math.round(bwHz / 1_000)} kHz`;
}

/**
 * Normalize a frequency in Hz to [0, 1] along a given FM dial region.
 */
export function freqToDialRatio(hz: number, region: FmRegionSpec): number {
  const span = Math.max(1, region.maxHz - region.minHz);
  return Math.max(0, Math.min(1, (hz - region.minHz) / span));
}

/**
 * Convert a [0, 1] dial position to a snapped FM frequency in Hz.
 */
export function dialRatioToFreqHz(ratio: number, region: FmRegionSpec, stepHz?: number): number {
  const clamped = Math.max(0, Math.min(1, ratio));
  const rawHz = region.minHz + clamped * (region.maxHz - region.minHz);
  const grid = stepHz && stepHz > 0 ? stepHz : region.stepHz;
  if (region.oddOnly && grid === 200_000) {
    // North American FM channels sit at 87.9, 88.1, 88.3 ... 107.9 MHz
    const offset = Math.round((rawHz - 87_900_000) / 200_000) * 200_000;
    return Math.max(region.minHz, Math.min(region.maxHz, 87_900_000 + offset));
  }
  const snapped = Math.round((rawHz - region.minHz) / grid) * grid + region.minHz;
  return Math.max(region.minHz, Math.min(region.maxHz, snapped));
}

/**
 * Relative FM RF level percentage (mirrors fm_dashboard.cpp -90..0 dBFS scaling).
 */
export function relativeSignalPercent(dbfs: number): number {
  if (!Number.isFinite(dbfs)) return 0;
  return Math.max(0, Math.min(100, Math.round((dbfs + 90) * (100 / 90))));
}

/**
 * Count of lit segments on a segmented RF level bar (mirrors fm_dashboard.cpp -40..0 dBFS range).
 */
export function signalMeterSegments(dbfs: number, segments = 12, floorDb = -46, topDb = -4): number {
  if (!Number.isFinite(dbfs)) return 0;
  const norm = Math.max(0, Math.min(1, (dbfs - floorDb) / (topDb - floorDb)));
  return Math.round(norm * segments);
}

/**
 * Snap a desired gain (in tenths of dB) to the nearest valid RTL-SDR tuner step.
 */
export function snapGainTenthDb(
  targetTenthDb: number,
  steps: readonly number[] = DEFAULT_RTL_GAIN_STEPS_TENTH_DB,
): number {
  const list = steps.length > 0 ? steps : DEFAULT_RTL_GAIN_STEPS_TENTH_DB;
  if (!Number.isFinite(targetTenthDb)) return list[0];
  let nearest = list[0];
  let bestDiff = Infinity;
  for (const s of list) {
    const diff = Math.abs(s - targetTenthDb);
    if (diff < bestDiff) {
      bestDiff = diff;
      nearest = s;
    }
  }
  return nearest;
}

export function formatGainReadout(params: {
  gainAuto: boolean;
  gainAutoSelecting?: boolean;
  gainTenthDb: number;
  clippingPercent: number;
}): { label: string; valueText: string; tone: 'nominal' | 'manual' | 'clip' } {
  if (params.clippingPercent > 0.1) {
    return {
      label: 'OVERLOAD',
      valueText: `CLIP ${params.clippingPercent.toFixed(2)}%`,
      tone: 'clip',
    };
  }
  if (params.gainAuto) {
    return {
      label: 'SMART',
      valueText: params.gainAutoSelecting
        ? 'CALIBRATING…'
        : `${(params.gainTenthDb / 10).toFixed(1)} dB`,
      tone: 'nominal',
    };
  }
  return {
    label: 'MANUAL',
    valueText: `${(params.gainTenthDb / 10).toFixed(1)} dB`,
    tone: 'manual',
  };
}

/**
 * NRSC-4-B (North American RBDS) deterministic PI-code to 4-letter broadcast callsign decoder.
 * - 0x1000..0x54A7 -> KAAA..KZZZ (base 4096)
 * - 0x54A8..0x994F -> WAAA..WZZZ (base 21672)
 * Returns null for non-callsign / regional / invalid PI codes.
 */
export function decodeRbdsCallsignFromPi(piHex?: string | null): string | null {
  if (!piHex) return null;
  const cleaned = piHex.trim().replace(/^0x/i, '').toUpperCase();
  if (!/^[0-9A-F]{4}$/.test(cleaned)) return null;
  const code = parseInt(cleaned, 16);
  let prefix: 'K' | 'W' | null = null;
  let offset = 0;
  if (code >= 0x1000 && code <= 0x54a7) {
    prefix = 'K';
    offset = code - 0x1000;
  } else if (code >= 0x54a8 && code <= 0x994f) {
    prefix = 'W';
    offset = code - 0x54a8;
  } else {
    return null;
  }
  const c1 = Math.floor(offset / (26 * 26));
  const rem = offset % (26 * 26);
  const c2 = Math.floor(rem / 26);
  const c3 = rem % 26;
  if (c1 < 0 || c1 > 25 || c2 < 0 || c2 > 25 || c3 < 0 || c3 > 25) return null;
  return (
    prefix +
    String.fromCharCode(65 + c1) +
    String.fromCharCode(65 + c2) +
    String.fromCharCode(65 + c3)
  );
}

export type HealthSeverity = 'nominal' | 'caution' | 'critical' | 'unavailable';

export interface FmPipelineSummary {
  overall: HealthSeverity;
  overallLabel: string;
  sampleRatePct: number | null;
  sampleRateSeverity: HealthSeverity;
  dspSeverity: HealthSeverity;
  ringSeverity: HealthSeverity;
  overrunsSeverity: HealthSeverity;
}

export function evaluateFmPipelineHealth(input: {
  running: boolean;
  rtlReady: boolean;
  effectiveSps: number;
  targetSps: number;
  usbOverruns: number | null;
  consumerDrops: number | null;
  audioUnderruns: number | null;
  dspPercent: number | null;
  ringPressurePercent: number | null;
  clippingPercent: number | null;
}): FmPipelineSummary {
  const sampleRatePct =
    input.targetSps > 0 && input.effectiveSps > 0
      ? Math.min(100, Math.round((input.effectiveSps / input.targetSps) * 1000) / 10)
      : null;

  const sampleRateSeverity: HealthSeverity =
    sampleRatePct === null
      ? 'unavailable'
      : sampleRatePct >= 97
        ? 'nominal'
        : sampleRatePct >= 90
          ? 'caution'
          : 'critical';

  const dspSeverity: HealthSeverity =
    input.dspPercent === null
      ? 'unavailable'
      : input.dspPercent < 70
        ? 'nominal'
        : input.dspPercent < 85
          ? 'caution'
          : 'critical';

  const ringSeverity: HealthSeverity =
    input.ringPressurePercent === null || input.ringPressurePercent < 0
      ? 'unavailable'
      : input.ringPressurePercent < 70
        ? 'nominal'
        : input.ringPressurePercent < 85
          ? 'caution'
          : 'critical';

  const totalDrops =
    (input.usbOverruns ?? 0) + (input.consumerDrops ?? 0) + (input.audioUnderruns ?? 0);
  const hasCounters =
    input.usbOverruns !== null || input.consumerDrops !== null || input.audioUnderruns !== null;
  const overrunsSeverity: HealthSeverity = !hasCounters
    ? 'unavailable'
    : totalDrops === 0
      ? 'nominal'
      : totalDrops < 5
        ? 'caution'
        : 'critical';

  const clippingBad = input.clippingPercent !== null && input.clippingPercent > 0.5;

  let overall: HealthSeverity = 'nominal';
  let overallLabel = 'NOMINAL';
  if (!input.rtlReady || !input.running) {
    overall = 'critical';
    overallLabel = 'CHECK RECEIVER';
  } else if (
    sampleRateSeverity === 'critical' ||
    dspSeverity === 'critical' ||
    ringSeverity === 'critical' ||
    overrunsSeverity === 'critical' ||
    clippingBad
  ) {
    overall = 'critical';
    overallLabel = 'DEGRADED';
  } else if (
    sampleRateSeverity === 'caution' ||
    dspSeverity === 'caution' ||
    ringSeverity === 'caution' ||
    overrunsSeverity === 'caution'
  ) {
    overall = 'caution';
    overallLabel = 'ELEVATED LOAD';
  }

  return {
    overall,
    overallLabel,
    sampleRatePct,
    sampleRateSeverity,
    dspSeverity,
    ringSeverity,
    overrunsSeverity,
  };
}

export interface RdsLogEntry {
  id: string;
  timestamp: string;
  frequencyHz: number;
  ps: string;
  rt: string;
  pi: string;
  pty: string;
}

export const RDS_LOG_MAX_ENTRIES = 24;

export function appendRdsLogEntry(
  history: RdsLogEntry[],
  candidate: Omit<RdsLogEntry, 'id'>,
): RdsLogEntry[] {
  const psClean = candidate.ps.trim();
  const rtClean = candidate.rt.trim();
  const piClean = candidate.pi.trim();
  if (!psClean && !rtClean && !piClean) return history;

  const latest = history[0];
  if (
    latest &&
    Math.abs(latest.frequencyHz - candidate.frequencyHz) < 5000 &&
    latest.ps === psClean &&
    latest.rt === rtClean &&
    latest.pi === piClean
  ) {
    return history;
  }

  const nextEntry: RdsLogEntry = {
    id: `${candidate.frequencyHz}-${piClean}-${Date.now()}-${history.length}`,
    timestamp: candidate.timestamp,
    frequencyHz: candidate.frequencyHz,
    ps: psClean,
    rt: rtClean,
    pi: piClean,
    pty: candidate.pty.trim(),
  };

  return [nextEntry, ...history].slice(0, RDS_LOG_MAX_ENTRIES);
}

export interface FmLocalPrefs {
  region: FmRegionId;
  showDialMarkers: boolean;
  showListenScope: boolean;
  defaultPalette: WaterfallPaletteId;
  defaultSpeed: WaterfallSpeedId;
  contrastLevel: number;
  spectrumViewMode: 'split' | 'persistence' | 'terrain' | 'bars' | 'dual';
  showPeakHold: boolean;
  showAverageTrace: boolean;
  showCarrierLabels: boolean;
}

const VALID_SPECTRUM_VIEWS = ['split', 'persistence', 'terrain', 'bars', 'dual'] as const;

export const DEFAULT_FM_LOCAL_PREFS: FmLocalPrefs = {
  region: 'us',
  showDialMarkers: true,
  showListenScope: true,
  defaultPalette: 'FM',
  defaultSpeed: 'NORMAL',
  contrastLevel: 5,
  spectrumViewMode: 'split',
  showPeakHold: true,
  showAverageTrace: true,
  showCarrierLabels: true,
};

export const FM_LOCAL_PREFS_KEY = 'orcsdr.fm.localPrefs.v1';

export function loadFmLocalPrefs(): FmLocalPrefs {
  if (typeof window === 'undefined') return DEFAULT_FM_LOCAL_PREFS;
  try {
    const raw = window.localStorage.getItem(FM_LOCAL_PREFS_KEY);
    if (!raw) return DEFAULT_FM_LOCAL_PREFS;
    const parsed = JSON.parse(raw) as Partial<FmLocalPrefs>;
    const region: FmRegionId =
      parsed.region && parsed.region in FM_REGIONS ? parsed.region : DEFAULT_FM_LOCAL_PREFS.region;
    const spectrumViewMode =
      parsed.spectrumViewMode &&
      (VALID_SPECTRUM_VIEWS as readonly string[]).includes(parsed.spectrumViewMode)
        ? parsed.spectrumViewMode
        : DEFAULT_FM_LOCAL_PREFS.spectrumViewMode;
    return {
      region,
      showDialMarkers:
        typeof parsed.showDialMarkers === 'boolean'
          ? parsed.showDialMarkers
          : DEFAULT_FM_LOCAL_PREFS.showDialMarkers,
      showListenScope:
        typeof parsed.showListenScope === 'boolean'
          ? parsed.showListenScope
          : DEFAULT_FM_LOCAL_PREFS.showListenScope,
      defaultPalette:
        parsed.defaultPalette && WATERFALL_PALETTES.includes(parsed.defaultPalette)
          ? parsed.defaultPalette
          : DEFAULT_FM_LOCAL_PREFS.defaultPalette,
      defaultSpeed:
        parsed.defaultSpeed && WATERFALL_SPEEDS.includes(parsed.defaultSpeed)
          ? parsed.defaultSpeed
          : DEFAULT_FM_LOCAL_PREFS.defaultSpeed,
      contrastLevel:
        typeof parsed.contrastLevel === 'number' &&
        parsed.contrastLevel >= 1 &&
        parsed.contrastLevel <= 7
          ? Math.round(parsed.contrastLevel)
          : DEFAULT_FM_LOCAL_PREFS.contrastLevel,
      spectrumViewMode,
      showPeakHold:
        typeof parsed.showPeakHold === 'boolean'
          ? parsed.showPeakHold
          : DEFAULT_FM_LOCAL_PREFS.showPeakHold,
      showAverageTrace:
        typeof parsed.showAverageTrace === 'boolean'
          ? parsed.showAverageTrace
          : DEFAULT_FM_LOCAL_PREFS.showAverageTrace,
      showCarrierLabels:
        typeof parsed.showCarrierLabels === 'boolean'
          ? parsed.showCarrierLabels
          : DEFAULT_FM_LOCAL_PREFS.showCarrierLabels,
    };
  } catch {
    return DEFAULT_FM_LOCAL_PREFS;
  }
}

export function saveFmLocalPrefs(prefs: FmLocalPrefs): void {
  if (typeof window === 'undefined') return;
  try {
    window.localStorage.setItem(FM_LOCAL_PREFS_KEY, JSON.stringify(prefs));
  } catch {
    // Ignore storage quota / privacy mode errors cleanly
  }
}
