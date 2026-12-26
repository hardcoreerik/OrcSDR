// Faithful port of apps/orcsdr-tab5/ui/waterfall_style.cpp palettes and speeds

export type WaterfallPaletteId =
  | 'CLASSIC'
  | 'FM'
  | 'FIRE'
  | 'ICE'
  | 'PLASMA'
  | 'GRAY'
  | 'TURBO';

export type WaterfallSpeedId = 'NORMAL' | 'FAST' | 'FASTER';

export const WATERFALL_PALETTES: WaterfallPaletteId[] = [
  'CLASSIC',
  'FM',
  'FIRE',
  'ICE',
  'PLASMA',
  'GRAY',
  'TURBO',
];

export const WATERFALL_SPEEDS: WaterfallSpeedId[] = ['NORMAL', 'FAST', 'FASTER'];

interface Stop {
  at: number;
  r: number;
  g: number;
  b: number;
}

const FIRE_STOPS: Stop[] = [
  { at: 0.0, r: 0, g: 0, b: 0 },
  { at: 0.3, r: 120, g: 0, b: 0 },
  { at: 0.6, r: 255, g: 90, b: 0 },
  { at: 0.85, r: 255, g: 220, b: 0 },
  { at: 1.0, r: 255, g: 255, b: 255 },
];

const ICE_STOPS: Stop[] = [
  { at: 0.0, r: 0, g: 0, b: 20 },
  { at: 0.4, r: 0, g: 60, b: 200 },
  { at: 0.75, r: 0, g: 200, b: 255 },
  { at: 1.0, r: 255, g: 255, b: 255 },
];

const PLASMA_STOPS: Stop[] = [
  { at: 0.0, r: 20, g: 0, b: 70 },
  { at: 0.35, r: 120, g: 0, b: 160 },
  { at: 0.65, r: 230, g: 60, b: 90 },
  { at: 0.85, r: 255, g: 170, b: 0 },
  { at: 1.0, r: 255, g: 250, b: 140 },
];

const GRAY_STOPS: Stop[] = [
  { at: 0.0, r: 0, g: 0, b: 0 },
  { at: 1.0, r: 255, g: 255, b: 255 },
];

const TURBO_STOPS: Stop[] = [
  { at: 0.0, r: 0, g: 0, b: 20 },
  { at: 0.2, r: 0, g: 0, b: 100 },
  { at: 0.5, r: 0, g: 180, b: 255 },
  { at: 0.75, r: 255, g: 255, b: 0 },
  { at: 0.9, r: 255, g: 0, b: 0 },
  { at: 1.0, r: 255, g: 255, b: 255 },
];

function clamp01(v: number): number {
  return v < 0 ? 0 : v > 1 ? 1 : v;
}

function evalRamp(stops: Stop[], value: number): [number, number, number] {
  let i = 1;
  while (i + 1 < stops.length && value > stops[i].at) i += 1;
  const a = stops[i - 1];
  const b = stops[i];
  const t = clamp01((value - a.at) / (b.at - a.at));
  return [
    Math.round(a.r + (b.r - a.r) * t),
    Math.round(a.g + (b.g - a.g) * t),
    Math.round(a.b + (b.b - a.b) * t),
  ];
}

export function waterfallRgb(
  palette: WaterfallPaletteId,
  level: number,
): [number, number, number] {
  const v = clamp01(level);
  switch (palette) {
    case 'FM': {
      const r = v < 0.5 ? 0 : Math.min(255, Math.round((v - 0.5) * 510));
      const g = v < 0.25 ? 0 : Math.min(255, Math.round((v - 0.25) * 510));
      const b = v < 0.65 ? Math.min(255, Math.round((0.65 - v) * 390)) : 0;
      return [r, g, b];
    }
    case 'FIRE':
      return evalRamp(FIRE_STOPS, v);
    case 'ICE':
      return evalRamp(ICE_STOPS, v);
    case 'PLASMA':
      return evalRamp(PLASMA_STOPS, v);
    case 'GRAY':
      return evalRamp(GRAY_STOPS, v);
    case 'TURBO':
      return evalRamp(TURBO_STOPS, v);
    case 'CLASSIC':
    default: {
      const r = v > 0.62 ? Math.min(255, Math.round((v - 0.62) * 670)) : 0;
      const g = v > 0.25 ? Math.min(255, Math.round((v - 0.25) * 520)) : 0;
      const b = Math.round(35 + (1 - v) * 150);
      return [r, g, b];
    }
  }
}

export function waterfallScrollMs(speed: WaterfallSpeedId): number {
  switch (speed) {
    case 'FASTER':
      return 45;
    case 'FAST':
      return 70;
    case 'NORMAL':
    default:
      return 100;
  }
}

/**
 * Continuous scroll rate in CSS pixels per second for 60 FPS VSync waterfall rendering.
 * Replaces coarse 100ms / 2px stepped jumps with steady 1-2px per-frame motion.
 */
export function waterfallScrollPxPerSec(speed: WaterfallSpeedId): number {
  switch (speed) {
    case 'FASTER':
      return 120;
    case 'FAST':
      return 60;
    case 'NORMAL':
    default:
      return 32;
  }
}

const lutCache = new Map<WaterfallPaletteId, Uint8ClampedArray>();

/**
 * Returns a cached 256-entry RGBA lookup table (1024 bytes) for zero-allocation
 * 60 FPS waterfall scanline rendering.
 */
export function getWaterfallPaletteLut(palette: WaterfallPaletteId): Uint8ClampedArray {
  const existing = lutCache.get(palette);
  if (existing) return existing;
  const lut = new Uint8ClampedArray(256 * 4);
  for (let i = 0; i < 256; i++) {
    const [r, g, b] = waterfallRgb(palette, i / 255);
    const o = i * 4;
    lut[o] = r;
    lut[o + 1] = g;
    lut[o + 2] = b;
    lut[o + 3] = 255;
  }
  lutCache.set(palette, lut);
  return lut;
}

