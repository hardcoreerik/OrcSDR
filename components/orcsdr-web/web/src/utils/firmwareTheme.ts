import type { DashboardId } from '../types/orcsdr';

export const FIRMWARE_PALETTE = {
  bg: '#000000',
  surface: '#000000',
  surfaceInset: '#04070a',
  cyan: '#00bfff',
  cyanBright: '#29c7ff',
  cyanBorder: 'rgba(0, 184, 255, 0.58)',
  cyanBorderSoft: 'rgba(0, 184, 255, 0.34)',
  green: '#5eff1a',
  greenText: '#6bff00',
  greenFill: '#0b4416',
  greenFillDeep: '#07240d',
  amber: '#ffbe2e',
  red: '#ff3b3b',
  muted: '#8ea4b5',
} as const;

// Canonical subtitle labels rendered beneath "OrcSDR" in the native Tab5 TFT header
// (verified across github.com/hardcoreerik/OrcSDR.wiki dashboard screenshots).
export const FIRMWARE_HEADER_SUBTITLES: Record<DashboardId | 'dsp_lab', string> = {
  home: 'HOME',
  fm: 'FM BROADCAST',
  am: 'AM BROADCAST',
  shortwave: 'SHORTWAVE EXPLORER',
  weather: 'WEATHER RADIO',
  cb: 'CB SCANNER',
  marine: 'MARINE VHF',
  p25: 'P25 TRUNKING',
  digital_voice: 'DIGITAL VOICE',
  lora: 'LORA MESH',
  pocsag: 'POCSAG/FLEX MONITOR',
  ft8: 'FT8 RECEIVER',
  sstv: 'SSTV RECEIVER',
  ais: 'AIS MARITIME',
  satellite: 'SATELLITE RX',
  adsb: 'ADS-B 1090',
  acars: 'ACARS',
  airband: 'AIRBAND',
  rf_lab: 'RF LAB',
  dead_air: 'DEAD AIR',
  wifi_analysis: '2.4 GHZ ANALYZER',
  visualizer: 'RF VISUALIZER',
  settings: 'SETTINGS',
  dsp_lab: 'DSP LAB',
};

export interface BatteryBarState {
  valid: boolean;
  percent: number | null;
  lit: number;
  total: number;
  tone: 'green' | 'amber' | 'red' | 'muted';
}

export function getFirmwareHeaderSubtitle(id: DashboardId | 'dsp_lab' | 'recorder'): string {
  if (id === 'recorder') return 'IQ RECORDER';
  return FIRMWARE_HEADER_SUBTITLES[id] ?? 'ORCSDR';
}

export function computeBatterySegments(
  percent: number | null | undefined,
  total = 4,
): BatteryBarState {
  const safeTotal = Math.max(1, Math.round(total));
  if (typeof percent !== 'number' || !Number.isFinite(percent) || percent < 0) {
    return { valid: false, percent: null, lit: 0, total: safeTotal, tone: 'muted' };
  }
  const clamped = Math.max(0, Math.min(100, Math.round(percent)));
  const lit = clamped === 0 ? 0 : Math.max(1, Math.min(safeTotal, Math.round((clamped / 100) * safeTotal)));
  const tone = clamped <= 15 ? 'red' : clamped <= 35 ? 'amber' : 'green';
  return { valid: true, percent: clamped, lit, total: safeTotal, tone };
}
