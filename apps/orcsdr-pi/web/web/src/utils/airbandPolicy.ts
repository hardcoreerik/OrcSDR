// Faithful TypeScript port of apps/orcsdr-tab5/ui/airband_scanner.hpp & airband_scanner.cpp
// VHF Civil Aviation Band: 118.000 - 136.975 MHz AM, Guard 121.500 MHz.
// Exact ICAO 8.33 kHz raster = 25 kHz / 3 (avoids 0.8 kHz cumulative error across the band).

export const AIRBAND_MIN_HZ = 118_000_000;
export const AIRBAND_MAX_HZ = 136_975_000;
export const AIRBAND_GUARD_HZ = 121_500_000;
export const AIRBAND_BANK_CAPACITY = 32;
export const AIRBAND_ACTIVITY_CAPACITY = 32;
export const AIRBAND_RADIUS_OPTIONS_NM = [25, 50, 100, 250, 500, 0] as const; // 0 = ALL

export type AirbandSpacing = '25khz' | '833khz';
export type AirbandScanSource = 'airport_bank' | 'full_band';
export type AirbandScanState = 'off' | 'scanning' | 'settling' | 'receiving' | 'hang' | 'held';

export function airbandInBand(frequencyHz: number): boolean {
  return frequencyHz >= AIRBAND_MIN_HZ && frequencyHz <= AIRBAND_MAX_HZ;
}

export function airbandClamp(frequencyHz: number): number {
  return Math.min(AIRBAND_MAX_HZ, Math.max(AIRBAND_MIN_HZ, Math.round(frequencyHz)));
}

export function airbandFilterBandwidthHz(spacing: AirbandSpacing): number {
  return spacing === '833khz' ? 6000 : 10000;
}

export function airbandSpacingLabel(spacing: AirbandSpacing): string {
  return spacing === '833khz' ? '8.33 kHz' : '25 kHz';
}

export function airbandScanStateLabel(state: AirbandScanState): string {
  switch (state) {
    case 'off':
      return 'MANUAL';
    case 'scanning':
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

// Mirrors airband_scanner.cpp:53-74
export function airbandSnapFrequency(frequencyHz: number, spacing: AirbandSpacing): number {
  const clamped = airbandClamp(frequencyHz);
  const offset = clamped - AIRBAND_MIN_HZ;
  if (spacing === '833khz') {
    const maxIndex = Math.floor(((AIRBAND_MAX_HZ - AIRBAND_MIN_HZ) * 3) / 25000);
    const index = Math.min(maxIndex, Math.floor((offset * 3 + 12500) / 25000));
    const snappedOffset = Math.floor((index * 25000 + 1) / 3);
    return AIRBAND_MIN_HZ + snappedOffset;
  }
  const maxIndex = Math.floor((AIRBAND_MAX_HZ - AIRBAND_MIN_HZ) / 25000);
  const index = Math.min(maxIndex, Math.floor((offset + 12500) / 25000));
  return AIRBAND_MIN_HZ + index * 25000;
}

// Mirrors airband_scanner.cpp:76-96
export function airbandStepFrequency(
  frequencyHz: number,
  direction: number,
  spacing: AirbandSpacing,
): number {
  const current = airbandSnapFrequency(frequencyHz, spacing);
  const offset = current - AIRBAND_MIN_HZ;
  let index =
    spacing === '833khz'
      ? Math.floor((offset * 3 + 12500) / 25000)
      : Math.floor((offset + 12500) / 25000);
  const maxIndex =
    spacing === '833khz'
      ? Math.floor(((AIRBAND_MAX_HZ - AIRBAND_MIN_HZ) * 3) / 25000)
      : Math.floor((AIRBAND_MAX_HZ - AIRBAND_MIN_HZ) / 25000);

  if (direction < 0) {
    if (index <= 0) return AIRBAND_MIN_HZ;
    index -= 1;
  } else {
    if (index >= maxIndex) return AIRBAND_MAX_HZ;
    index += 1;
  }

  const steppedOffset =
    spacing === '833khz' ? Math.floor((index * 25000 + 1) / 3) : index * 25000;
  return AIRBAND_MIN_HZ + steppedOffset;
}
