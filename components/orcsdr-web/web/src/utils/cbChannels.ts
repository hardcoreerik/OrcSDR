// Faithful TypeScript port of apps/orcsdr-tab5/ui/cb_scanner.hpp & cb_scanner.cpp
// Exact FCC Part 95 40-channel CB frequency table (26.965 - 27.405 MHz).
// Note: Channel 23 (27.255 MHz, index 22) sits above Channels 24 (27.235) and 25 (27.245) per FCC allocation.

export const CB_CHANNEL_COUNT = 40;
export const CB_EMERGENCY_CHANNEL_INDEX = 8; // Ch 9 (27.065 MHz)
export const CB_HIGHWAY_CHANNEL_INDEX = 18; // Ch 19 (27.185 MHz)
export const CB_FIRST_SSB_CHANNEL_INDEX = 35; // Ch 36..40 (27.365..27.405 MHz)
export const CB_LOG_CAPACITY = 48; // Monitor::kLogCapacity in cb_scanner.hpp
export const CB_MIN_HZ = 26_965_000;
export const CB_MAX_HZ = 27_405_000;
export const CB_CLARIFIER_MIN_HZ = -1500;
export const CB_CLARIFIER_MAX_HZ = 1500;

export const CB_CHANNELS_HZ: readonly number[] = [
  26_965_000, 26_975_000, 26_985_000, 27_005_000, 27_015_000, // 1..5
  27_025_000, 27_035_000, 27_055_000, 27_065_000, 27_075_000, // 6..10 (Ch 9 = 27.065)
  27_085_000, 27_105_000, 27_115_000, 27_125_000, 27_135_000, // 11..15
  27_155_000, 27_165_000, 27_175_000, 27_185_000, 27_205_000, // 16..20 (Ch 19 = 27.185)
  27_215_000, 27_225_000, 27_255_000, 27_235_000, 27_245_000, // 21..25 (Ch 23 out of order!)
  27_265_000, 27_275_000, 27_285_000, 27_295_000, 27_305_000, // 26..30
  27_315_000, 27_325_000, 27_335_000, 27_345_000, 27_355_000, // 31..35
  27_365_000, 27_375_000, 27_385_000, 27_395_000, 27_405_000, // 36..40 (SSB activity)
] as const;

export type CbDemodMode = 'AM' | 'USB' | 'LSB';
export type CbScannerState = 'off' | 'watching' | 'settling' | 'receiving' | 'hang' | 'held';

export function cbChannelFrequencyHz(channelIndex: number): number {
  if (channelIndex < 0 || channelIndex >= CB_CHANNEL_COUNT) return CB_CHANNELS_HZ[CB_HIGHWAY_CHANNEL_INDEX];
  return CB_CHANNELS_HZ[channelIndex];
}

// Mirrors cb_scanner.cpp:19-27
export function cbChannelNote(channelIndex: number): string {
  switch (channelIndex) {
    case CB_EMERGENCY_CHANNEL_INDEX:
      return 'EMERGENCY / ASSISTANCE';
    case CB_HIGHWAY_CHANNEL_INDEX:
      return 'HIGHWAY / TRAVELERS';
    case 37: // Ch 38
      return 'SSB CALLING (LSB)';
    case 35:
    case 36:
    case 38:
    case 39:
      return 'SSB ACTIVITY';
    default:
      return channelIndex >= 0 && channelIndex < CB_CHANNEL_COUNT ? 'GENERAL USE' : '';
  }
}

// Mirrors cb_scanner.cpp:29-41
export function cbNearestChannelIndex(frequencyHz: number): number {
  let best = 0;
  let bestDist = Number.POSITIVE_INFINITY;
  for (let i = 0; i < CB_CHANNEL_COUNT; i++) {
    const d = Math.abs(CB_CHANNELS_HZ[i] - frequencyHz);
    if (d < bestDist) {
      best = i;
      bestDist = d;
    }
  }
  return best;
}

// Relative S-meter conversion from cb_scanner.hpp (S9 = -36 dBFS, 6 dB per S-unit).
// Uncalibrated relative dBFS mapping — never claims calibrated dBm.
export function cbRelativeSUnits(dbfs: number): number {
  if (!Number.isFinite(dbfs) || dbfs <= -120) return 0;
  const s = 9 + (dbfs - -36) / 6;
  return Math.max(0, Math.min(15, s));
}

export function formatCbSMeter(dbfs: number): string {
  if (!Number.isFinite(dbfs) || dbfs <= -120) return 'S0';
  const overS9 = dbfs - -36;
  if (overS9 >= 1) {
    const plusDb = Math.min(40, Math.round(overS9 / 10) * 10 || Math.round(overS9));
    return `S9+${plusDb}`;
  }
  const s = Math.max(1, Math.min(9, Math.round(9 + overS9 / 6)));
  return `S${s}`;
}

export function cbScannerStateLabel(state: CbScannerState): string {
  switch (state) {
    case 'off':
      return 'MANUAL';
    case 'watching':
      return 'SCANNING';
    case 'settling':
      return 'CHECKING';
    case 'receiving':
      return 'RECEIVING';
    case 'hang':
      return 'HANG';
    case 'held':
      return 'HOLD';
  }
}
