// Pure domain specifications & evaluators for HD Radio (NRSC-5 FM IBOC)
// and DAB / DAB+ (ETSI EN 300 401 VHF Band III 174–240 MHz).

import type { HealthSeverity } from './fmBroadcast';

export type BroadcastStandard = 'fm' | 'hd' | 'dab';

// ---- NRSC-5 FM IBOC (HD Radio) Constants ----
// Primary digital OFDM sidebands occupy ±129.361 kHz to ±198.402 kHz around the analog FM carrier.
// Extended hybrid partitions extend inward to ±101.744 kHz.
export const NRSC5_PRIMARY_INNER_HZ = 129_361;
export const NRSC5_PRIMARY_OUTER_HZ = 198_402;
export const NRSC5_EXTENDED_INNER_HZ = 101_744;
export const NRSC5_MIN_SAMPLE_RATE_HZ = 744_188;
export const NRSC5_NOMINAL_SAMPLE_RATE_HZ = 1_488_375;

// ---- DAB / DAB+ (ETSI EN 300 401) VHF Band III Channel Table ----
export const DAB_ENSEMBLE_BANDWIDTH_HZ = 1_536_000;
export const DAB_NOMINAL_SAMPLE_RATE_HZ = 2_048_000;
export const DAB_MAX_CAPACITY_UNITS = 864;

export interface DabChannelSpec {
  block: string;
  frequencyHz: number;
}

// Complete 38-block ITU / ETSI Band III DAB frequency allocation (5A – 13F)
export const DAB_BAND_III_CHANNELS: readonly DabChannelSpec[] = [
  { block: '5A', frequencyHz: 174_928_000 },
  { block: '5B', frequencyHz: 176_640_000 },
  { block: '5C', frequencyHz: 178_352_000 },
  { block: '5D', frequencyHz: 180_064_000 },
  { block: '6A', frequencyHz: 181_936_000 },
  { block: '6B', frequencyHz: 183_648_000 },
  { block: '6C', frequencyHz: 185_360_000 },
  { block: '6D', frequencyHz: 187_072_000 },
  { block: '7A', frequencyHz: 188_928_000 },
  { block: '7B', frequencyHz: 190_640_000 },
  { block: '7C', frequencyHz: 192_352_000 },
  { block: '7D', frequencyHz: 194_064_000 },
  { block: '8A', frequencyHz: 195_936_000 },
  { block: '8B', frequencyHz: 197_648_000 },
  { block: '8C', frequencyHz: 199_360_000 },
  { block: '8D', frequencyHz: 201_072_000 },
  { block: '9A', frequencyHz: 202_928_000 },
  { block: '9B', frequencyHz: 204_640_000 },
  { block: '9C', frequencyHz: 206_352_000 },
  { block: '9D', frequencyHz: 208_064_000 },
  { block: '10A', frequencyHz: 209_936_000 },
  { block: '10B', frequencyHz: 211_648_000 },
  { block: '10C', frequencyHz: 213_360_000 },
  { block: '10D', frequencyHz: 215_072_000 },
  { block: '11A', frequencyHz: 216_928_000 },
  { block: '11B', frequencyHz: 218_640_000 },
  { block: '11C', frequencyHz: 220_352_000 },
  { block: '11D', frequencyHz: 222_064_000 },
  { block: '12A', frequencyHz: 223_936_000 },
  { block: '12B', frequencyHz: 225_648_000 },
  { block: '12C', frequencyHz: 227_360_000 },
  { block: '12D', frequencyHz: 229_072_000 },
  { block: '13A', frequencyHz: 230_784_000 },
  { block: '13B', frequencyHz: 232_496_000 },
  { block: '13C', frequencyHz: 234_208_000 },
  { block: '13D', frequencyHz: 235_776_000 },
  { block: '13E', frequencyHz: 237_488_000 },
  { block: '13F', frequencyHz: 239_200_000 },
];

export function findDabChannel(block: string): DabChannelSpec | null {
  const norm = block.trim().toUpperCase();
  return DAB_BAND_III_CHANNELS.find((c) => c.block === norm) ?? null;
}

export function formatDabMhz(hz?: number | null): string {
  if (!hz || !Number.isFinite(hz) || hz <= 0) return '—';
  return (hz / 1_000_000).toFixed(3);
}

export function dabCapacityUtilizationPct(totalCu: number): number {
  if (!Number.isFinite(totalCu) || totalCu <= 0) return 0;
  return Math.min(100, Math.round((totalCu / DAB_MAX_CAPACITY_UNITS) * 1000) / 10);
}

export function evaluateHdMerSeverity(merDb: number | null): HealthSeverity {
  if (merDb === null || !Number.isFinite(merDb)) return 'unavailable';
  if (merDb >= 13.0) return 'nominal';
  if (merDb >= 9.0) return 'caution';
  return 'critical';
}

export function evaluateDabSnrSeverity(snrDb: number | null): HealthSeverity {
  if (snrDb === null || !Number.isFinite(snrDb)) return 'unavailable';
  if (snrDb >= 12.0) return 'nominal';
  if (snrDb >= 7.5) return 'caution';
  return 'critical';
}

export function formatBerScientific(ber: number | null): string {
  if (ber === null || !Number.isFinite(ber) || ber < 0) return '—';
  if (ber === 0) return '0.0e+0';
  return ber.toExponential(1);
}
