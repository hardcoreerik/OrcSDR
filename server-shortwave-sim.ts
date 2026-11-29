// Preview-only Shortwave Explorer simulator mirroring:
// - apps/orcsdr-tab5/ui/shortwave_dashboard.hpp & shortwave_dashboard.cpp
// - apps/orcsdr-tab5/ui/shortwave_model.hpp & shortwave_model.cpp
// - apps/orcsdr-tab5/ui/shortwave_hunt.hpp & shortwave_hunt.cpp
// - apps/orcsdr-tab5/ui/shortwave_library.hpp, shortwave_library.cpp, shortwave_library_actions.cpp
// - apps/orcsdr-tab5/ui/shortwave_ssb.hpp & shortwave_ssb.cpp
// - apps/orcsdr-tab5/ui/shortwave_audio_dsp.hpp & shortwave_audio_dsp.cpp
// - apps/orcsdr-tab5/ui/receiver_tuning_controls.hpp
//
// NOTE: Strictly for AI Studio preview simulation. Never represented as live hardware.

export const SW_MIN_HZ = 24_000;
export const SW_MAX_HZ = 30_000_000;
export const SW_DEFAULT_HZ = 7_100_000; // shortwave_dashboard.hpp:14
export const SW_DEFAULT_STEP_HZ = 1_000;
export const SW_DEFAULT_FILTER_HZ = 6_000;
export const SW_DEFAULT_SPAN_HZ = 480_000;
export const SW_SSB_PASSBAND_HZ = 2_700; // shortwave_ssb.hpp:19
export const SW_CLARIFIER_LIMIT_HZ = 1_500; // shortwave_ssb.hpp:17
export const SW_CLARIFIER_STEP_HZ = 50; // shortwave_ssb.hpp:18
export const SW_NYQUIST_FOLD_HZ = 14_400_000; // shortwave_ssb.hpp:23
export const SW_DIRECT_SAMPLING_MAX_HZ = 24_000_000; // shortwave_ssb.hpp:25
export const SW_STEP_OPTIONS_HZ = [100, 500, 1_000, 5_000]; // shortwave_model.cpp:26
export const SW_FILTER_PRESETS_HZ = [4_000, 6_000, 9_000]; // shortwave_model.cpp:111-118
export const SW_GAIN_STEPS_TENTH_DB = [
  0, 9, 14, 27, 37, 77, 87, 125, 144, 157, 166, 197, 207, 229, 254, 280,
  297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496,
];

export type ShortwaveDemodMode = 'AM' | 'USB' | 'LSB';
export type ShortwaveModeChoice = 'auto' | 'am' | 'usb' | 'lsb';
export type ShortwaveReceiverRoute = 'direct_q' | 'hf_upconverter' | 'tuner' | 'unknown';
export type ShortwaveNoiseReduction = 'off' | 'low' | 'high';
export type ShortwaveSquelchMode = 'off' | 'auto' | 'manual';
export type ShortwaveStorageStatus = 'ready' | 'unavailable' | 'read_failed' | 'write_failed';

export interface ShortwaveBroadcastBand {
  label: string;
  min_hz: number;
  max_hz: number;
  default_hz: number;
}

// Exact 14 broadcast bands from apps/orcsdr-tab5/ui/shortwave_model.cpp:9-24
export const SHORTWAVE_BANDS: ShortwaveBroadcastBand[] = [
  { label: '120m', min_hz: 2_300_000, max_hz: 2_498_000, default_hz: 2_400_000 },
  { label: '90m', min_hz: 3_200_000, max_hz: 3_400_000, default_hz: 3_300_000 },
  { label: '75m', min_hz: 3_900_000, max_hz: 4_000_000, default_hz: 3_950_000 },
  { label: '60m', min_hz: 4_750_000, max_hz: 5_060_000, default_hz: 4_900_000 },
  { label: '49m', min_hz: 5_900_000, max_hz: 6_200_000, default_hz: 6_000_000 },
  { label: '41m', min_hz: 7_200_000, max_hz: 7_450_000, default_hz: 7_300_000 },
  { label: '31m', min_hz: 9_400_000, max_hz: 9_900_000, default_hz: 9_550_000 },
  { label: '25m', min_hz: 11_600_000, max_hz: 12_100_000, default_hz: 11_780_000 },
  { label: '22m', min_hz: 13_570_000, max_hz: 13_870_000, default_hz: 13_600_000 },
  { label: '19m', min_hz: 15_100_000, max_hz: 15_800_000, default_hz: 15_400_000 },
  { label: '16m', min_hz: 17_480_000, max_hz: 17_900_000, default_hz: 17_600_000 },
  { label: '15m', min_hz: 18_900_000, max_hz: 19_020_000, default_hz: 18_950_000 },
  { label: '13m', min_hz: 21_450_000, max_hz: 21_850_000, default_hz: 21_600_000 },
  { label: '11m', min_hz: 25_670_000, max_hz: 26_100_000, default_hz: 25_800_000 },
];

export interface ShortwaveStationCard {
  station: string;
  program: string;
  callsign: string;
  country: string;
  language: string;
  transmitter: string;
  target: string;
  source: string;
  frequency_hz: number;
  tolerance_hz: number;
  start_utc_minute: number;
  end_utc_minute: number;
  days_mask: number;
  power_w: number;
}

// Exact 4 built-in stations from apps/orcsdr-tab5/ui/shortwave_model.cpp:28-41
export const SHORTWAVE_BUILTIN_STATIONS: ShortwaveStationCard[] = [
  {
    station: 'WWV',
    program: 'US standard time and frequency',
    callsign: 'WWV',
    country: 'United States',
    language: 'English',
    transmitter: 'Fort Collins, Colorado',
    target: 'Worldwide',
    source: 'OrcSDR built-in',
    frequency_hz: 5_000_000,
    tolerance_hz: 2_500,
    start_utc_minute: 0,
    end_utc_minute: 24 * 60,
    days_mask: 0x7f,
    power_w: 10_000,
  },
  {
    station: 'WWV',
    program: 'US standard time and frequency',
    callsign: 'WWV',
    country: 'United States',
    language: 'English',
    transmitter: 'Fort Collins, Colorado',
    target: 'Worldwide',
    source: 'OrcSDR built-in',
    frequency_hz: 10_000_000,
    tolerance_hz: 2_500,
    start_utc_minute: 0,
    end_utc_minute: 24 * 60,
    days_mask: 0x7f,
    power_w: 10_000,
  },
  {
    station: 'WWV',
    program: 'US standard time and frequency',
    callsign: 'WWV',
    country: 'United States',
    language: 'English',
    transmitter: 'Fort Collins, Colorado',
    target: 'Worldwide',
    source: 'OrcSDR built-in',
    frequency_hz: 15_000_000,
    tolerance_hz: 2_500,
    start_utc_minute: 0,
    end_utc_minute: 24 * 60,
    days_mask: 0x7f,
    power_w: 10_000,
  },
  {
    station: 'CHU',
    program: 'Canada time signal',
    callsign: 'CHU',
    country: 'Canada',
    language: 'English/French',
    transmitter: 'Ottawa, Ontario',
    target: 'Worldwide',
    source: 'OrcSDR built-in',
    frequency_hz: 7_850_000,
    tolerance_hz: 2_500,
    start_utc_minute: 0,
    end_utc_minute: 24 * 60,
    days_mask: 0x7f,
    power_w: 3_000,
  },
];

interface SimulatedHfSignal {
  frequency_hz: number;
  label: string;
  mode: ShortwaveDemodMode;
  strength_dbfs: number;
  tone_hz: number;
  heterodyne_hz?: number;
}

// Simulated HF spectrum carriers spanning broadcast bands, time signals, and amateur SSB segments
const SIMULATED_HF_SIGNALS: SimulatedHfSignal[] = [
  // Time signals (matching built-in kStations)
  { frequency_hz: 5_000_000, label: 'WWV 5 MHz (Simulated)', mode: 'AM', strength_dbfs: -28.4, tone_hz: 500 },
  { frequency_hz: 7_850_000, label: 'CHU 7.85 MHz (Simulated)', mode: 'USB', strength_dbfs: -31.2, tone_hz: 1000 },
  { frequency_hz: 10_000_000, label: 'WWV 10 MHz (Simulated)', mode: 'AM', strength_dbfs: -24.0, tone_hz: 600 },
  { frequency_hz: 15_000_000, label: 'WWV 15 MHz (Simulated)', mode: 'AM', strength_dbfs: -26.5, tone_hz: 500 },
  // 40m Amateur LSB (default 7.100 MHz lands inside 40m LSB!)
  { frequency_hz: 7_100_000, label: '40m Regional Net (Simulated LSB)', mode: 'LSB', strength_dbfs: -30.5, tone_hz: 410 },
  { frequency_hz: 7_185_000, label: '40m SSB QSO (Simulated LSB)', mode: 'LSB', strength_dbfs: -34.2, tone_hz: 370 },
  // 20m Amateur USB
  { frequency_hz: 14_230_000, label: '20m Calling / SSTV (Simulated USB)', mode: 'USB', strength_dbfs: -29.8, tone_hz: 440 },
  { frequency_hz: 14_300_000, label: 'Maritime Mobile Net (Simulated USB)', mode: 'USB', strength_dbfs: -32.0, tone_hz: 390 },
  // Broadcast bands across 120m..11m so HUNT finds peaks on every band
  { frequency_hz: 2_390_000, label: '120m Tropical Carrier (Sim)', mode: 'AM', strength_dbfs: -37.2, tone_hz: 260 },
  { frequency_hz: 2_450_000, label: '120m Night Relay (Sim)', mode: 'AM', strength_dbfs: -41.5, tone_hz: 290 },
  { frequency_hz: 3_255_000, label: '90m Tropical Broadcast (Sim)', mode: 'AM', strength_dbfs: -35.8, tone_hz: 270 },
  { frequency_hz: 3_325_000, label: '90m Regional Voice (Sim)', mode: 'AM', strength_dbfs: -39.1, tone_hz: 310 },
  { frequency_hz: 3_955_000, label: '75m Evening Broadcast (Sim)', mode: 'AM', strength_dbfs: -33.4, tone_hz: 250 },
  { frequency_hz: 3_985_000, label: '75m Shortwave Relay (Sim)', mode: 'AM', strength_dbfs: -38.0, tone_hz: 300 },
  { frequency_hz: 4_840_000, label: '60m WWCR-Sim Night (Sim)', mode: 'AM', strength_dbfs: -31.0, tone_hz: 262 },
  { frequency_hz: 4_980_000, label: '60m WRMI-Sim Carrier (Sim)', mode: 'AM', strength_dbfs: -34.6, tone_hz: 288 },
  { frequency_hz: 5_935_000, label: '49m WWCR-Sim (Sim)', mode: 'AM', strength_dbfs: -25.4, tone_hz: 277, heterodyne_hz: 1000 },
  { frequency_hz: 5_950_000, label: '49m WRMI-Sim News (Sim)', mode: 'AM', strength_dbfs: -27.9, tone_hz: 247 },
  { frequency_hz: 6_070_000, label: '49m CFRX-Sim Toronto (Sim)', mode: 'AM', strength_dbfs: -30.2, tone_hz: 294 },
  { frequency_hz: 6_115_000, label: '49m Broadcast Relay (Sim)', mode: 'AM', strength_dbfs: -34.8, tone_hz: 233 },
  { frequency_hz: 6_185_000, label: '49m Radio Educacion-Sim (Sim)', mode: 'AM', strength_dbfs: -36.5, tone_hz: 311 },
  { frequency_hz: 7_260_000, label: '41m International Service (Sim)', mode: 'AM', strength_dbfs: -26.8, tone_hz: 262 },
  { frequency_hz: 7_315_000, label: '41m World Broadcast (Sim)', mode: 'AM', strength_dbfs: -29.3, tone_hz: 294, heterodyne_hz: 1250 },
  { frequency_hz: 7_385_000, label: '41m Pacific Relay (Sim)', mode: 'AM', strength_dbfs: -33.7, tone_hz: 220 },
  { frequency_hz: 7_425_000, label: '41m Evening News (Sim)', mode: 'AM', strength_dbfs: -37.0, tone_hz: 330 },
  { frequency_hz: 9_455_000, label: '31m WRMI-Sim Okeechobee (Sim)', mode: 'AM', strength_dbfs: -23.6, tone_hz: 277 },
  { frequency_hz: 9_580_000, label: '31m BBC-Sim Asia Relay (Sim)', mode: 'AM', strength_dbfs: -26.1, tone_hz: 247 },
  { frequency_hz: 9_670_000, label: '31m Channel 292-Sim (Sim)', mode: 'AM', strength_dbfs: -29.5, tone_hz: 311 },
  { frequency_hz: 9_790_000, label: '31m RFI-Sim French (Sim)', mode: 'AM', strength_dbfs: -31.9, tone_hz: 233 },
  { frequency_hz: 9_850_000, label: '31m Maritime Broadcast (Sim)', mode: 'AM', strength_dbfs: -35.4, tone_hz: 262 },
  { frequency_hz: 11_695_000, label: '25m Daytime World Service (Sim)', mode: 'AM', strength_dbfs: -27.5, tone_hz: 294 },
  { frequency_hz: 11_780_000, label: '25m Radio Nacional-Sim (Sim)', mode: 'AM', strength_dbfs: -25.0, tone_hz: 262 },
  { frequency_hz: 11_945_000, label: '25m Pacific Broadcast (Sim)', mode: 'AM', strength_dbfs: -32.4, tone_hz: 220 },
  { frequency_hz: 13_600_000, label: '22m Midday Relay (Sim)', mode: 'AM', strength_dbfs: -28.9, tone_hz: 277 },
  { frequency_hz: 13_755_000, label: '22m RNZ-Sim Pacific (Sim)', mode: 'AM', strength_dbfs: -31.8, tone_hz: 247 },
  { frequency_hz: 15_190_000, label: '19m Daytime International (Sim)', mode: 'AM', strength_dbfs: -26.4, tone_hz: 294 },
  { frequency_hz: 15_400_000, label: '19m Ascension Relay (Sim)', mode: 'AM', strength_dbfs: -24.2, tone_hz: 262 },
  { frequency_hz: 15_610_000, label: '19m WEWN-Sim (Sim)', mode: 'AM', strength_dbfs: -30.5, tone_hz: 311 },
  { frequency_hz: 17_600_000, label: '16m Solar High Band (Sim)', mode: 'AM', strength_dbfs: -29.1, tone_hz: 247 },
  { frequency_hz: 17_775_000, label: '16m KVOH-Sim (Sim)', mode: 'AM', strength_dbfs: -33.2, tone_hz: 277 },
  { frequency_hz: 18_950_000, label: '15m High-HF Broadcast (Sim)', mode: 'AM', strength_dbfs: -34.0, tone_hz: 294 },
  { frequency_hz: 21_525_000, label: '13m Daytime DX Relay (Sim)', mode: 'AM', strength_dbfs: -30.8, tone_hz: 262 },
  { frequency_hz: 21_670_000, label: '13m Tropical DX (Sim)', mode: 'AM', strength_dbfs: -35.1, tone_hz: 233 },
  { frequency_hz: 25_770_000, label: '11m DRM/AM Carrier (Sim)', mode: 'AM', strength_dbfs: -36.0, tone_hz: 277 },
  { frequency_hz: 25_850_000, label: '11m Beacon Broadcast (Sim)', mode: 'AM', strength_dbfs: -39.4, tone_hz: 311 },
];

export interface ShortwaveMemoryRecord {
  frequency_hz: number;
  bandwidth_hz: number;
  saved_utc: number;
  favorite: boolean;
  mode: ShortwaveDemodMode;
  station: string;
  callsign: string;
  country: string;
  language: string;
  notes: string;
}

export interface ShortwaveLogRecord {
  timestamp_utc: number;
  local_offset_minutes: number;
  frequency_hz: number;
  bandwidth_hz: number;
  signal_dbfs: number;
  mode: ShortwaveDemodMode;
  station: string;
  program: string;
  callsign: string;
  country: string;
  language: string;
  device: string;
  antenna: string;
  notes: string;
  recording_path: string;
}

export interface ShortwaveHuntCandidate {
  frequency_hz: number;
  level_dbfs: number;
}

export interface ShortwavePreviewStatePayload {
  frequency_hz: number;
  step_hz: number;
  step_options_hz: number[];
  filter_bandwidth_hz: number;
  span_hz: number;
  mode: ShortwaveDemodMode;
  mode_choice: ShortwaveModeChoice;
  mode_auto: boolean;
  clarifier_hz: number;
  spectrum_inverted: boolean;
  band_label: string | null;
  region_label: string;
  mode_guide: {
    likely_mode: string;
    reason: string;
    supported_now: boolean;
  };
  dsp: {
    noise_reduction: ShortwaveNoiseReduction;
    auto_notch: boolean;
    squelch: ShortwaveSquelchMode;
    squelch_dbfs: number;
    audio_boost: boolean;
    clean_active: boolean;
  };
  dsp_metrics: {
    squelch_open: boolean;
    notch_active: boolean;
    notch_hz: number;
  };
  controls: {
    route: ShortwaveReceiverRoute;
    device: string;
    tuner_agc_available: boolean;
    tuner_agc: boolean;
    rtl_agc_available: boolean;
    rtl_agc: boolean;
    rf_gain_available: boolean;
    gain_tenth_db: number;
    gain_steps_tenth_db: number[];
    clipping_percent: number;
  };
  utc_valid: boolean;
  utc_minute: number;
  utc_weekday: number;
  storage_status: ShortwaveStorageStatus;
  bands: ShortwaveBroadcastBand[];
  builtin_stations: ShortwaveStationCard[];
  hunt_band_index: number;
  hunt_active: boolean;
  hunt_step: number;
  hunt_total: number;
  hunt_candidates: ShortwaveHuntCandidate[];
  memories: ShortwaveMemoryRecord[];
  logs: ShortwaveLogRecord[];
  matched_signal: { frequency_hz: number; label: string; mode: ShortwaveDemodMode } | null;
}

function clamp(v: number, min: number, max: number): number {
  return v < min ? min : v > max ? max : v;
}

export function findShortwaveBand(hz: number): ShortwaveBroadcastBand | null {
  for (const band of SHORTWAVE_BANDS) {
    if (hz >= band.min_hz && hz <= band.max_hz) return band;
  }
  return null;
}

export function shortwaveRegionLabel(hz: number): string {
  if (hz >= 24_000 && hz < 30_000) return 'VLF EDGE';
  if (hz < 300_000) return 'LF';
  if (hz < 3_000_000) return 'MF';
  if (hz <= 30_000_000) return 'HF / SHORTWAVE';
  return 'OUT OF RANGE';
}

// Mirrors apps/orcsdr-tab5/ui/shortwave_model.cpp:145-167
export function shortwaveModeGuide(hz: number): {
  likely_mode: string;
  reason: string;
  supported_now: boolean;
} {
  if ((hz >= 3_900_000 && hz <= 4_000_000) || (hz >= 7_200_000 && hz <= 7_300_000)) {
    return {
      likely_mode: 'CHECK',
      reason:
        'Broadcast and amateur allocations overlap here. Check the signal and local band plan.',
      supported_now: false,
    };
  }
  if (findShortwaveBand(hz) || (hz >= 520_000 && hz <= 1_710_000)) {
    return {
      likely_mode: 'AM',
      reason: 'Broadcast band: start with AM and a 6-10 kHz filter.',
      supported_now: true,
    };
  }
  if (
    (hz >= 1_800_000 && hz <= 2_000_000) ||
    (hz >= 3_500_000 && hz <= 4_000_000) ||
    (hz >= 7_000_000 && hz <= 7_300_000)
  ) {
    return {
      likely_mode: 'LSB',
      reason: 'Amateur voice below 10 MHz usually uses LSB.',
      supported_now: true,
    };
  }
  if (
    (hz >= 5_330_500 && hz <= 5_406_500) ||
    (hz >= 14_000_000 && hz <= 14_350_000) ||
    (hz >= 18_068_000 && hz <= 18_168_000) ||
    (hz >= 21_000_000 && hz <= 21_450_000) ||
    (hz >= 24_890_000 && hz <= 24_990_000) ||
    (hz >= 28_000_000 && hz <= 29_700_000)
  ) {
    return {
      likely_mode: 'USB',
      reason: 'Amateur voice above 10 MHz usually uses USB; 60 m is an exception.',
      supported_now: true,
    };
  }
  return {
    likely_mode: 'CHECK',
    reason: 'Frequency alone cannot identify a signal. Check a band guide or schedule.',
    supported_now: false,
  };
}

// Mirrors apps/orcsdr-tab5/ui/shortwave_ssb.cpp:20-57
export function suggestShortwaveMode(hz: number): ShortwaveDemodMode {
  if (hz >= 5_330_500 && hz <= 5_406_500) return 'USB';
  if (
    (hz >= 1_800_000 && hz <= 2_000_000) ||
    (hz >= 3_500_000 && hz <= 4_000_000) ||
    (hz >= 7_000_000 && hz <= 7_300_000)
  ) {
    return 'LSB';
  }
  if (
    (hz >= 10_100_000 && hz <= 10_150_000) ||
    (hz >= 14_000_000 && hz <= 14_350_000) ||
    (hz >= 18_068_000 && hz <= 18_168_000) ||
    (hz >= 21_000_000 && hz <= 21_450_000) ||
    (hz >= 24_890_000 && hz <= 24_990_000) ||
    (hz >= 28_000_000 && hz <= 29_700_000)
  ) {
    return 'USB';
  }
  return 'AM';
}

export function resolveShortwaveMode(
  choice: ShortwaveModeChoice,
  hz: number,
): ShortwaveDemodMode {
  if (choice === 'am') return 'AM';
  if (choice === 'usb') return 'USB';
  if (choice === 'lsb') return 'LSB';
  return suggestShortwaveMode(hz);
}

function nextModeChoice(choice: ShortwaveModeChoice): ShortwaveModeChoice {
  switch (choice) {
    case 'auto':
      return 'am';
    case 'am':
      return 'usb';
    case 'usb':
      return 'lsb';
    case 'lsb':
    default:
      return 'auto';
  }
}

function csvQuote(value: string): string {
  return `"${value.replace(/"/g, '""')}"`;
}

// Mirrors apps/orcsdr-tab5/ui/shortwave_library.cpp:153-166
export function encodeShortwaveLogCsv(entries: ShortwaveLogRecord[]): string {
  const lines = [
    '"timestamp_utc","local_offset_minutes","frequency_hz","bandwidth_hz","signal_dbfs","mode","station","program","callsign","country","language","device","antenna","notes","recording_path"',
  ];
  for (const e of entries) {
    lines.push(
      [
        csvQuote(String(e.timestamp_utc)),
        csvQuote(String(e.local_offset_minutes)),
        csvQuote(String(e.frequency_hz)),
        csvQuote(String(e.bandwidth_hz)),
        csvQuote(e.signal_dbfs.toFixed(3)),
        csvQuote(e.mode),
        csvQuote(e.station),
        csvQuote(e.program),
        csvQuote(e.callsign),
        csvQuote(e.country),
        csvQuote(e.language),
        csvQuote(e.device),
        csvQuote(e.antenna),
        csvQuote(e.notes),
        csvQuote(e.recording_path),
      ].join(','),
    );
  }
  return `${lines.join('\n')}\n`;
}

// Mirrors apps/orcsdr-tab5/ui/shortwave_library.cpp:189-213
export function encodeShortwaveAdif(entries: ShortwaveLogRecord[]): string {
  const tag = (name: string, val: string) => `<${name}:${val.length}>${val}`;
  const blocks: string[] = [];
  for (const e of entries) {
    const dt = new Date(e.timestamp_utc * 1000);
    const pad = (n: number) => String(n).padStart(2, '0');
    const dateStr = `${dt.getUTCFullYear()}${pad(dt.getUTCMonth() + 1)}${pad(dt.getUTCDate())}`;
    const timeStr = `${pad(dt.getUTCHours())}${pad(dt.getUTCMinutes())}${pad(dt.getUTCSeconds())}`;
    const freqMhz = (e.frequency_hz / 1_000_000).toFixed(4);
    const comment = `OrcSDR listener log; station=${e.station}; program=${e.program}; language=${e.language}; antenna=${e.antenna}; device=${e.device}; bandwidth=${e.bandwidth_hz} Hz; signal=${e.signal_dbfs.toFixed(1)} dBFS; notes=${e.notes}`;
    let line =
      'Generated by OrcSDR<EOH>' +
      tag('QSO_DATE', dateStr) +
      tag('TIME_ON', timeStr) +
      tag('FREQ', freqMhz) +
      tag('MODE', e.mode) +
      tag('SWL', 'Y');
    if (e.callsign) {
      line += tag('CALL', e.callsign);
    }
    line += `${tag('COMMENT', comment)}<EOR>\n`;
    blocks.push(line);
  }
  return blocks.join('');
}

export class ShortwavePreviewSimulator {
  private frequencyHz = SW_DEFAULT_HZ;
  private stepHz = SW_DEFAULT_STEP_HZ;
  private amFilterBandwidthHz = SW_DEFAULT_FILTER_HZ;
  private spanHz = SW_DEFAULT_SPAN_HZ;
  private modeChoice: ShortwaveModeChoice = 'auto';
  private clarifierHz = 0;

  private noiseReduction: ShortwaveNoiseReduction = 'off';
  private autoNotch = false;
  private squelch: ShortwaveSquelchMode = 'off';
  private squelchDbfs = -65;
  private audioBoost = false;

  private route: ShortwaveReceiverRoute = 'hf_upconverter';
  private tunerAgc = true;
  private rtlAgc = false;
  private gainTenthDb = 254;

  private utcValid = true;
  private storageStatus: ShortwaveStorageStatus = 'ready';

  private huntBandIndex = 6; // 31m default for immediate rich demo
  private huntActive = false;
  private huntStep = 0;
  private huntTotal = 0;
  private huntRestoreHz = SW_DEFAULT_HZ;
  private huntCandidates: ShortwaveHuntCandidate[] = [];
  private huntTimer: ReturnType<typeof setInterval> | null = null;

  // Seed 8 simulated memories & 8 simulated logs so 7-per-page pagination (PAGE 1/2) works out of the box
  private memories: ShortwaveMemoryRecord[] = [
    {
      frequency_hz: 5_000_000,
      bandwidth_hz: 6_000,
      saved_utc: Math.floor(Date.now() / 1000) - 86_400 * 3,
      favorite: true,
      mode: 'AM',
      station: 'WWV Time Signal (Sim)',
      callsign: 'WWV',
      country: 'United States',
      language: 'English',
      notes: 'Clean 5 MHz time ticks at dusk (simulated preview)',
    },
    {
      frequency_hz: 5_935_000,
      bandwidth_hz: 6_000,
      saved_utc: Math.floor(Date.now() / 1000) - 86_400 * 2,
      favorite: false,
      mode: 'AM',
      station: '49m WWCR-Sim',
      callsign: '',
      country: 'United States',
      language: 'English',
      notes: 'Slight 1 kHz heterodyne — test NOTCH filter here',
    },
    {
      frequency_hz: 7_100_000,
      bandwidth_hz: 2_700,
      saved_utc: Math.floor(Date.now() / 1000) - 72_000,
      favorite: true,
      mode: 'LSB',
      station: '40m Regional Net (Sim)',
      callsign: '',
      country: '',
      language: 'English',
      notes: 'LSB amateur voice check with clarifier',
    },
    {
      frequency_hz: 7_850_000,
      bandwidth_hz: 2_700,
      saved_utc: Math.floor(Date.now() / 1000) - 54_000,
      favorite: true,
      mode: 'USB',
      station: 'CHU Canada Time (Sim)',
      callsign: 'CHU',
      country: 'Canada',
      language: 'English/French',
      notes: 'Ottawa time signal reference',
    },
    {
      frequency_hz: 9_455_000,
      bandwidth_hz: 6_000,
      saved_utc: Math.floor(Date.now() / 1000) - 36_000,
      favorite: false,
      mode: 'AM',
      station: '31m WRMI-Sim',
      callsign: '',
      country: 'United States',
      language: 'English',
      notes: 'Strong 31m evening broadcast carrier',
    },
    {
      frequency_hz: 10_000_000,
      bandwidth_hz: 6_000,
      saved_utc: Math.floor(Date.now() / 1000) - 24_000,
      favorite: true,
      mode: 'AM',
      station: 'WWV 10 MHz (Sim)',
      callsign: 'WWV',
      country: 'United States',
      language: 'English',
      notes: 'Daytime propagation benchmark',
    },
    {
      frequency_hz: 14_230_000,
      bandwidth_hz: 2_700,
      saved_utc: Math.floor(Date.now() / 1000) - 12_000,
      favorite: false,
      mode: 'USB',
      station: '20m Calling USB (Sim)',
      callsign: '',
      country: '',
      language: 'English',
      notes: 'Upper sideband voice & SSTV calling',
    },
    {
      frequency_hz: 15_400_000,
      bandwidth_hz: 9_000,
      saved_utc: Math.floor(Date.now() / 1000) - 6_000,
      favorite: false,
      mode: 'AM',
      station: '19m Ascension Relay (Sim)',
      callsign: '',
      country: '',
      language: 'English',
      notes: 'Wide 9 kHz filter daylight music test',
    },
  ];

  private logs: ShortwaveLogRecord[] = [
    {
      timestamp_utc: Math.floor(Date.now() / 1000) - 90_000,
      local_offset_minutes: -480,
      frequency_hz: 10_000_000,
      bandwidth_hz: 6_000,
      signal_dbfs: -24.1,
      mode: 'AM',
      station: 'WWV 10 MHz (Sim)',
      program: 'US standard time and frequency',
      callsign: 'WWV',
      country: 'United States',
      language: 'English',
      device: 'RTL-SDR Blog V4 (Simulated)',
      antenna: 'MLA-30+ Active Loop',
      notes: 'Steady S9+10 carrier, clean minute announcements (simulated)',
      recording_path: '',
    },
    {
      timestamp_utc: Math.floor(Date.now() / 1000) - 72_000,
      local_offset_minutes: -480,
      frequency_hz: 7_100_000,
      bandwidth_hz: 2_700,
      signal_dbfs: -30.6,
      mode: 'LSB',
      station: '40m Regional Net (Sim)',
      program: '',
      callsign: '',
      country: '',
      language: 'English',
      device: 'RTL-SDR Blog V4 (Simulated)',
      antenna: '20m Random Wire + 9:1 Unun',
      notes: 'Readable voice with NR LOW enabled (simulated)',
      recording_path: '',
    },
    {
      timestamp_utc: Math.floor(Date.now() / 1000) - 60_000,
      local_offset_minutes: -480,
      frequency_hz: 5_935_000,
      bandwidth_hz: 6_000,
      signal_dbfs: -25.8,
      mode: 'AM',
      station: '49m WWCR-Sim',
      program: '',
      callsign: '',
      country: 'United States',
      language: 'English',
      device: 'RTL-SDR Blog V4 (Simulated)',
      antenna: 'MLA-30+ Active Loop',
      notes: 'Auto-notch cleared adjacent carrier whistle (simulated)',
      recording_path: '',
    },
    {
      timestamp_utc: Math.floor(Date.now() / 1000) - 48_000,
      local_offset_minutes: -480,
      frequency_hz: 7_850_000,
      bandwidth_hz: 2_700,
      signal_dbfs: -31.5,
      mode: 'USB',
      station: 'CHU Canada Time (Sim)',
      program: 'Canada time signal',
      callsign: 'CHU',
      country: 'Canada',
      language: 'English/French',
      device: 'RTL-SDR Blog V4 (Simulated)',
      antenna: 'MLA-30+ Active Loop',
      notes: 'Bilingual time announcement on the minute (simulated)',
      recording_path: '',
    },
    {
      timestamp_utc: Math.floor(Date.now() / 1000) - 36_000,
      local_offset_minutes: -480,
      frequency_hz: 9_455_000,
      bandwidth_hz: 6_000,
      signal_dbfs: -23.9,
      mode: 'AM',
      station: '31m WRMI-Sim',
      program: '',
      callsign: '',
      country: 'United States',
      language: 'English',
      device: 'RTL-SDR Blog V4 (Simulated)',
      antenna: '20m Random Wire + 9:1 Unun',
      notes: 'Mild QSB fading over 30s period (simulated)',
      recording_path: '',
    },
    {
      timestamp_utc: Math.floor(Date.now() / 1000) - 24_000,
      local_offset_minutes: -480,
      frequency_hz: 11_780_000,
      bandwidth_hz: 6_000,
      signal_dbfs: -25.2,
      mode: 'AM',
      station: '25m Radio Nacional-Sim',
      program: '',
      callsign: '',
      country: 'Brazil',
      language: 'Portuguese',
      device: 'RTL-SDR Blog V4 (Simulated)',
      antenna: 'MLA-30+ Active Loop',
      notes: 'Music & talk clear in 6 kHz filter (simulated)',
      recording_path: '',
    },
    {
      timestamp_utc: Math.floor(Date.now() / 1000) - 12_000,
      local_offset_minutes: -480,
      frequency_hz: 14_230_000,
      bandwidth_hz: 2_700,
      signal_dbfs: -29.9,
      mode: 'USB',
      station: '20m Calling USB (Sim)',
      program: '',
      callsign: '',
      country: '',
      language: 'English',
      device: 'RTL-SDR Blog V4 (Simulated)',
      antenna: '20m Random Wire + 9:1 Unun',
      notes: 'Clarifier +50 Hz centered voice pitch (simulated)',
      recording_path: '',
    },
    {
      timestamp_utc: Math.floor(Date.now() / 1000) - 3_600,
      local_offset_minutes: -480,
      frequency_hz: 15_000_000,
      bandwidth_hz: 6_000,
      signal_dbfs: -26.7,
      mode: 'AM',
      station: 'WWV 15 MHz (Sim)',
      program: 'US standard time and frequency',
      callsign: 'WWV',
      country: 'United States',
      language: 'English',
      device: 'RTL-SDR Blog V4 (Simulated)',
      antenna: 'MLA-30+ Active Loop',
      notes: 'Strong daytime HF skip (simulated)',
      recording_path: '',
    },
  ];

  private readonly onStateSync: (patch: {
    frequency_hz: number;
    step_hz: number;
    filter_bandwidth_hz: number;
    span_hz: number;
    mode: ShortwaveDemodMode;
  }) => void;

  constructor(
    onStateSync: (patch: {
      frequency_hz: number;
      step_hz: number;
      filter_bandwidth_hz: number;
      span_hz: number;
      mode: ShortwaveDemodMode;
    }) => void,
  ) {
    this.onStateSync = onStateSync;
  }

  public getFrequencyHz(): number {
    return this.frequencyHz;
  }

  public getStepHz(): number {
    return this.stepHz;
  }

  public getEffectiveMode(): ShortwaveDemodMode {
    return resolveShortwaveMode(this.modeChoice, this.frequencyHz);
  }

  public getEffectiveFilterBandwidthHz(): number {
    return this.getEffectiveMode() === 'AM' ? this.amFilterBandwidthHz : SW_SSB_PASSBAND_HZ;
  }

  public getSpanHz(): number {
    return this.spanHz;
  }

  public syncExternalSpan(spanHz: number): void {
    this.spanHz = clamp(spanHz, 60_000, 2_400_000);
  }

  public syncExternalFrequency(hz: number): void {
    this.frequencyHz = clamp(Math.round(hz), SW_MIN_HZ, SW_MAX_HZ);
  }

  public findMatchedSignal(freqHz = this.frequencyHz): SimulatedHfSignal | null {
    let best: SimulatedHfSignal | null = null;
    let bestDiff = Infinity;
    for (const sig of SIMULATED_HF_SIGNALS) {
      const diff = Math.abs(sig.frequency_hz - freqHz);
      if (diff <= 3_000 && diff < bestDiff) {
        best = sig;
        bestDiff = diff;
      }
    }
    return best;
  }

  private rfGainAvailable(): boolean {
    if (this.route === 'direct_q' && this.frequencyHz < SW_DIRECT_SAMPLING_MAX_HZ) {
      return false;
    }
    return this.route === 'hf_upconverter' || this.route === 'tuner';
  }

  private effectiveRoute(): ShortwaveReceiverRoute {
    if (this.route === 'direct_q' && this.frequencyHz >= SW_DIRECT_SAMPLING_MAX_HZ) {
      return 'tuner';
    }
    return this.route;
  }

  private deviceLabel(): string {
    switch (this.route) {
      case 'hf_upconverter':
        return 'RTL-SDR Blog V4 · HF Upconverter (Sim)';
      case 'direct_q':
        return 'RTL-SDR Blog V3 · Direct Q (Sim)';
      case 'tuner':
        return 'Generic R820T2 Tuner (Sim)';
      default:
        return 'NO RTL-SDR (Simulated)';
    }
  }

  public computeClippingPercent(): number {
    if (!this.rfGainAvailable() || this.tunerAgc) return 0;
    if (this.gainTenthDb <= 420) return 0;
    return Number((((this.gainTenthDb - 420) / 76) * 2.2).toFixed(2));
  }

  public computeSignalDbfs(nowMs: number): number {
    const t = nowMs / 1000;
    const matched = this.findMatchedSignal(this.frequencyHz);
    const manualDelta =
      this.rfGainAvailable() && !this.tunerAgc
        ? (this.gainTenthDb - 254) / 36
        : !this.rfGainAvailable() && this.rtlAgc
          ? 4.0
          : 0;

    // Characteristic HF ionospheric QSB slow fade
    const qsb = 2.1 * Math.sin(t * 0.45) + 0.8 * Math.cos(t * 1.4);

    if (!matched) {
      return Number(clamp(-78.5 + manualDelta + qsb * 0.6, -90, -25).toFixed(1));
    }

    const detunePenalty = (Math.abs(matched.frequency_hz - this.frequencyHz) / 1000) * 4.5;
    return Number(
      clamp(matched.strength_dbfs - detunePenalty + manualDelta + qsb, -89, -12).toFixed(1),
    );
  }

  public computeSpectrumBins(nowMs: number, binCount: number): Uint8Array {
    const t = nowMs / 1000;
    const center = (binCount - 1) / 2;
    const hzPerBin = this.spanHz / binCount;
    const out = new Uint8Array(binCount);

    const gainOffset =
      this.rfGainAvailable() && !this.tunerAgc ? (this.gainTenthDb - 254) / 750 : 0;

    for (let i = 0; i < binCount; i++) {
      const binFreq = this.frequencyHz + (i - center) * hzPerBin;
      let level =
        0.12 +
        gainOffset * 0.22 +
        0.024 * Math.sin(i * 0.77 + t * 2.6) +
        0.019 * Math.cos(i * 1.63 - t * 5.2) +
        (Math.random() - 0.5) * 0.05;

      for (const sig of SIMULATED_HF_SIGNALS) {
        const diffHz = binFreq - sig.frequency_hz;
        if (Math.abs(diffHz) > Math.max(28_000, hzPerBin * 4)) continue;
        const relStrength = clamp((sig.strength_dbfs + 72) / 52, 0.22, 0.9);
        const qsbMod = 0.84 + 0.12 * Math.sin(t * 1.6 + sig.frequency_hz * 1e-5);
        if (sig.mode === 'AM') {
          const carrierSigma = Math.max(1_800, hzPerBin * 0.55);
          const sbSigma = Math.max(5_500, hzPerBin * 1.35);
          level +=
            (relStrength * qsbMod + gainOffset * 0.25) *
              Math.exp(-0.5 * (diffHz / carrierSigma) ** 2) +
            relStrength *
              0.3 *
              (0.5 + 0.5 * Math.sin(t * 7.2 + i * 0.9)) *
              Math.exp(-0.5 * (diffHz / sbSigma) ** 2);
        } else {
          // SSB: asymmetric voice energy shifted above (USB) or below (LSB) dial
          const ssbCenter = sig.mode === 'USB' ? 1_500 : -1_500;
          const ssbSigma = Math.max(2_000, hzPerBin * 0.85);
          const voiceSyllable = 0.45 + 0.55 * Math.sin(t * 6.4 + sig.frequency_hz * 1e-4) ** 2;
          level +=
            relStrength *
            qsbMod *
            voiceSyllable *
            Math.exp(-0.5 * ((diffHz - ssbCenter) / ssbSigma) ** 2);
        }
      }

      out[i] = Math.round(clamp(level, 0, 1) * 255);
    }

    return out;
  }

  private emitSync(): void {
    this.onStateSync({
      frequency_hz: this.frequencyHz,
      step_hz: this.stepHz,
      filter_bandwidth_hz: this.getEffectiveFilterBandwidthHz(),
      span_hz: this.spanHz,
      mode: this.getEffectiveMode(),
    });
  }

  private stopHunt(restoreFreq = false): void {
    if (this.huntTimer) {
      clearInterval(this.huntTimer);
      this.huntTimer = null;
    }
    const wasActive = this.huntActive;
    this.huntActive = false;
    if (restoreFreq && wasActive && this.huntRestoreHz >= SW_MIN_HZ) {
      this.frequencyHz = this.huntRestoreHz;
      this.emitSync();
    }
  }

  private startHunt(bandIndex: number): void {
    const safeIdx = clamp(bandIndex, 0, SHORTWAVE_BANDS.length - 1);
    const band = SHORTWAVE_BANDS[safeIdx];
    this.stopHunt(false);
    this.huntBandIndex = safeIdx;
    this.huntRestoreHz = this.frequencyHz;
    this.huntCandidates = [];

    const kStepHz = 5_000; // shortwave_hunt.cpp:10
    const grid: number[] = [];
    for (let hz = band.min_hz; hz <= band.max_hz; hz += kStepHz) {
      grid.push(hz);
    }

    this.huntActive = true;
    this.huntStep = 0;
    this.huntTotal = grid.length;

    const perTick = Math.max(4, Math.ceil(grid.length / 14));
    this.huntTimer = setInterval(() => {
      for (let k = 0; k < perTick && this.huntStep < grid.length; k++) {
        const hz = grid[this.huntStep];
        let level = -76 + (Math.random() - 0.5) * 3.0;
        for (const sig of SIMULATED_HF_SIGNALS) {
          const diff = Math.abs(sig.frequency_hz - hz);
          if (diff <= 2_500) {
            level = Math.max(level, sig.strength_dbfs + (Math.random() - 0.5) * 1.2);
          } else if (diff <= 7_500) {
            level = Math.max(level, sig.strength_dbfs - 15.0);
          }
        }
        // Keep strongest peaks matching Hunt::observe() (sorted by dBFS desc, max 16)
        if (level > -66) {
          const existing = this.huntCandidates.find((c) => c.frequency_hz === hz);
          if (existing) {
            existing.level_dbfs = Math.max(existing.level_dbfs, Number(level.toFixed(1)));
          } else {
            this.huntCandidates.push({
              frequency_hz: hz,
              level_dbfs: Number(level.toFixed(1)),
            });
          }
          this.huntCandidates.sort((a, b) =>
            b.level_dbfs !== a.level_dbfs
              ? b.level_dbfs - a.level_dbfs
              : a.frequency_hz - b.frequency_hz,
          );
          if (this.huntCandidates.length > 16) {
            this.huntCandidates.length = 16;
          }
        }
        this.huntStep += 1;
      }

      if (this.huntStep >= grid.length) {
        this.stopHunt(false);
      }
    }, 110);
  }

  public buildLogsCsv(): string {
    return encodeShortwaveLogCsv(this.logs);
  }

  public buildLogsAdif(): string {
    return encodeShortwaveAdif(this.logs);
  }

  public applyCommand(
    action: string,
    payload: { value?: number | string | boolean; label?: string; notes?: string; antenna?: string },
  ): boolean {
    const val = payload.value;

    switch (action) {
      case 'tune_hz': {
        if (typeof val !== 'number' || !Number.isFinite(val)) return false;
        this.frequencyHz = clamp(Math.round(val), SW_MIN_HZ, SW_MAX_HZ);
        this.emitSync();
        return true;
      }
      case 'step_down': {
        this.frequencyHz = clamp(this.frequencyHz - this.stepHz, SW_MIN_HZ, SW_MAX_HZ);
        this.emitSync();
        return true;
      }
      case 'step_up': {
        this.frequencyHz = clamp(this.frequencyHz + this.stepHz, SW_MIN_HZ, SW_MAX_HZ);
        this.emitSync();
        return true;
      }
      case 'step_cycle': {
        const idx = SW_STEP_OPTIONS_HZ.indexOf(this.stepHz);
        this.stepHz = SW_STEP_OPTIONS_HZ[(idx + 1) % SW_STEP_OPTIONS_HZ.length];
        this.emitSync();
        return true;
      }
      case 'filter_cycle': {
        if (this.getEffectiveMode() !== 'AM') return true;
        const cur = this.amFilterBandwidthHz;
        this.amFilterBandwidthHz = cur <= 4_000 ? 6_000 : cur <= 6_000 ? 9_000 : 4_000;
        this.emitSync();
        return true;
      }
      case 'filter_down': {
        if (this.getEffectiveMode() !== 'AM') return true;
        this.amFilterBandwidthHz = this.amFilterBandwidthHz <= 6_000 ? 4_000 : 6_000;
        this.emitSync();
        return true;
      }
      case 'filter_up': {
        if (this.getEffectiveMode() !== 'AM') return true;
        this.amFilterBandwidthHz = this.amFilterBandwidthHz < 6_000 ? 6_000 : 9_000;
        this.emitSync();
        return true;
      }
      case 'filter_bandwidth_hz': {
        if (this.getEffectiveMode() !== 'AM') return true;
        if (typeof val !== 'number' || !Number.isFinite(val)) return false;
        const rounded = Math.round(val / 1_000) * 1_000;
        this.amFilterBandwidthHz = clamp(rounded, 3_000, 30_000);
        this.emitSync();
        return true;
      }
      case 'mode_cycle': {
        this.modeChoice = nextModeChoice(this.modeChoice);
        this.emitSync();
        return true;
      }
      case 'clarifier_down': {
        this.clarifierHz = clamp(
          this.clarifierHz - SW_CLARIFIER_STEP_HZ,
          -SW_CLARIFIER_LIMIT_HZ,
          SW_CLARIFIER_LIMIT_HZ,
        );
        return true;
      }
      case 'clarifier_up': {
        this.clarifierHz = clamp(
          this.clarifierHz + SW_CLARIFIER_STEP_HZ,
          -SW_CLARIFIER_LIMIT_HZ,
          SW_CLARIFIER_LIMIT_HZ,
        );
        return true;
      }
      case 'clean_audio': {
        this.amFilterBandwidthHz = 6_000;
        this.audioBoost = false;
        this.noiseReduction = 'low';
        this.autoNotch = true;
        this.squelch = 'off';
        this.emitSync();
        return true;
      }
      case 'audio_boost': {
        this.audioBoost = typeof val === 'boolean' ? val : !this.audioBoost;
        return true;
      }
      case 'noise_reduction_cycle': {
        this.noiseReduction =
          this.noiseReduction === 'off'
            ? 'low'
            : this.noiseReduction === 'low'
              ? 'high'
              : 'off';
        return true;
      }
      case 'auto_notch_toggle': {
        this.autoNotch = !this.autoNotch;
        return true;
      }
      case 'squelch_cycle': {
        this.squelch =
          this.squelch === 'off' ? 'auto' : this.squelch === 'auto' ? 'manual' : 'off';
        return true;
      }
      case 'squelch_down': {
        this.squelchDbfs = clamp(this.squelchDbfs - 5, -100, -20);
        this.squelch = 'manual';
        return true;
      }
      case 'squelch_up': {
        this.squelchDbfs = clamp(this.squelchDbfs + 5, -100, -20);
        this.squelch = 'manual';
        return true;
      }
      case 'gain_auto': {
        if (!this.rfGainAvailable()) return true;
        this.tunerAgc = !this.tunerAgc;
        return true;
      }
      case 'gain_tenth_db': {
        if (!this.rfGainAvailable()) return true;
        if (typeof val !== 'number' || !Number.isFinite(val)) return false;
        let nearest = SW_GAIN_STEPS_TENTH_DB[0];
        let bestDiff = Infinity;
        for (const step of SW_GAIN_STEPS_TENTH_DB) {
          const diff = Math.abs(step - val);
          if (diff < bestDiff) {
            bestDiff = diff;
            nearest = step;
          }
        }
        this.tunerAgc = false;
        this.gainTenthDb = nearest;
        return true;
      }
      case 'rtl_agc': {
        this.rtlAgc = typeof val === 'boolean' ? val : !this.rtlAgc;
        return true;
      }
      case 'route_profile': {
        if (
          val !== 'hf_upconverter' &&
          val !== 'direct_q' &&
          val !== 'tuner' &&
          val !== 'unknown'
        ) {
          return false;
        }
        this.route = val;
        return true;
      }
      case 'utc_valid_toggle': {
        this.utcValid = typeof val === 'boolean' ? val : !this.utcValid;
        return true;
      }
      case 'storage_status_toggle': {
        this.storageStatus = this.storageStatus === 'ready' ? 'unavailable' : 'ready';
        return true;
      }
      case 'hunt_band_select': {
        if (typeof val !== 'number' || val < 0 || val >= SHORTWAVE_BANDS.length) return false;
        this.huntBandIndex = Math.floor(val);
        return true;
      }
      case 'hunt_start': {
        const bandIdx = typeof val === 'number' ? Math.floor(val) : this.huntBandIndex;
        this.startHunt(bandIdx);
        return true;
      }
      case 'hunt_cancel': {
        this.stopHunt(true);
        return true;
      }
      case 'save_memory': {
        if (this.storageStatus !== 'ready' || this.memories.length >= 128) return false;
        const mode = this.getEffectiveMode();
        const duplicate = this.memories.some(
          (m) => m.frequency_hz === this.frequencyHz && m.mode === mode,
        );
        if (duplicate) return true;
        this.memories.push({
          frequency_hz: this.frequencyHz,
          bandwidth_hz: this.getEffectiveFilterBandwidthHz(),
          saved_utc: this.utcValid ? Math.floor(Date.now() / 1000) : 0,
          favorite: false,
          mode,
          station: (payload.label ?? '').trim().slice(0, 63),
          callsign: '',
          country: '',
          language: '',
          notes: (payload.notes ?? '').trim().slice(0, 159),
        });
        return true;
      }
      case 'update_memory': {
        if (typeof val !== 'number' || val < 0 || val >= this.memories.length) return false;
        const m = this.memories[val];
        m.station = (payload.label ?? m.station).trim().slice(0, 63);
        m.notes = (payload.notes ?? m.notes).trim().slice(0, 159);
        return true;
      }
      case 'favorite_memory': {
        if (typeof val !== 'number' || val < 0 || val >= this.memories.length) return false;
        this.memories[val].favorite = !this.memories[val].favorite;
        return true;
      }
      case 'delete_memory': {
        if (typeof val !== 'number' || val < 0 || val >= this.memories.length) return false;
        this.memories.splice(val, 1);
        return true;
      }
      case 'save_log': {
        if (this.storageStatus !== 'ready' || !this.utcValid || this.logs.length >= 128) {
          return false;
        }
        const now = Date.now();
        const memMatch = this.memories.find((m) => m.frequency_hz === this.frequencyHz);
        const antenna = (payload.antenna ?? '').trim().slice(0, 63) || 'Not recorded';
        const notes = (payload.notes ?? '').trim().slice(0, 239);
        this.logs.unshift({
          timestamp_utc: Math.floor(now / 1000),
          local_offset_minutes: -new Date(now).getTimezoneOffset(),
          frequency_hz: this.frequencyHz,
          bandwidth_hz: this.getEffectiveFilterBandwidthHz(),
          signal_dbfs: this.computeSignalDbfs(now),
          mode: this.getEffectiveMode(),
          station: memMatch?.station ?? '',
          program: '',
          callsign: memMatch?.callsign ?? '',
          country: memMatch?.country ?? '',
          language: memMatch?.language ?? '',
          device: this.deviceLabel().slice(0, 39),
          antenna,
          notes,
          recording_path: '',
        });
        return true;
      }
      case 'update_log': {
        if (typeof val !== 'number' || val < 0 || val >= this.logs.length) return false;
        const entry = this.logs[val];
        entry.antenna = (payload.antenna ?? entry.antenna).trim().slice(0, 63) || 'Not recorded';
        entry.notes = (payload.notes ?? entry.notes).trim().slice(0, 239);
        return true;
      }
      case 'delete_log': {
        if (typeof val !== 'number' || val < 0 || val >= this.logs.length) return false;
        this.logs.splice(val, 1);
        return true;
      }
      default:
        return false;
    }
  }

  public getStatePayload(): ShortwavePreviewStatePayload {
    const now = Date.now();
    const dt = new Date(now);
    const utcMinute = dt.getUTCHours() * 60 + dt.getUTCMinutes();
    const utcWeekday = dt.getUTCDay();
    const effMode = this.getEffectiveMode();
    const effBw = this.getEffectiveFilterBandwidthHz();
    const sigDbfs = this.computeSignalDbfs(now);
    const matched = this.findMatchedSignal(this.frequencyHz);
    const rfGainAvail = this.rfGainAvailable();
    const effRoute = this.effectiveRoute();
    const spectrumInverted =
      effRoute === 'direct_q' &&
      this.frequencyHz > SW_NYQUIST_FOLD_HZ &&
      this.frequencyHz < SW_DIRECT_SAMPLING_MAX_HZ;

    const squelchOpen =
      this.squelch === 'off'
        ? true
        : this.squelch === 'auto'
          ? sigDbfs >= -68
          : sigDbfs >= this.squelchDbfs;
    const notchActive = Boolean(this.autoNotch && matched?.heterodyne_hz);
    const cleanActive =
      this.amFilterBandwidthHz === 6_000 &&
      this.noiseReduction === 'low' &&
      this.autoNotch &&
      this.squelch === 'off';

    const band = findShortwaveBand(this.frequencyHz);

    return {
      frequency_hz: this.frequencyHz,
      step_hz: this.stepHz,
      step_options_hz: SW_STEP_OPTIONS_HZ,
      filter_bandwidth_hz: effBw,
      span_hz: this.spanHz,
      mode: effMode,
      mode_choice: this.modeChoice,
      mode_auto: this.modeChoice === 'auto',
      clarifier_hz: this.clarifierHz,
      spectrum_inverted: spectrumInverted,
      band_label: band?.label ?? null,
      region_label: shortwaveRegionLabel(this.frequencyHz),
      mode_guide: shortwaveModeGuide(this.frequencyHz),
      dsp: {
        noise_reduction: this.noiseReduction,
        auto_notch: this.autoNotch,
        squelch: this.squelch,
        squelch_dbfs: this.squelchDbfs,
        audio_boost: this.audioBoost,
        clean_active: cleanActive,
      },
      dsp_metrics: {
        squelch_open: squelchOpen,
        notch_active: notchActive,
        notch_hz: notchActive && matched?.heterodyne_hz ? matched.heterodyne_hz : 0,
      },
      controls: {
        route: effRoute,
        device: this.deviceLabel(),
        tuner_agc_available: rfGainAvail,
        tuner_agc: this.tunerAgc,
        rtl_agc_available: effRoute !== 'unknown',
        rtl_agc: this.rtlAgc,
        rf_gain_available: rfGainAvail,
        gain_tenth_db: this.gainTenthDb,
        gain_steps_tenth_db: SW_GAIN_STEPS_TENTH_DB,
        clipping_percent: this.computeClippingPercent(),
      },
      utc_valid: this.utcValid,
      utc_minute: utcMinute,
      utc_weekday: utcWeekday,
      storage_status: this.storageStatus,
      bands: SHORTWAVE_BANDS,
      builtin_stations: SHORTWAVE_BUILTIN_STATIONS,
      hunt_band_index: this.huntBandIndex,
      hunt_active: this.huntActive,
      hunt_step: this.huntStep,
      hunt_total: this.huntTotal,
      hunt_candidates: this.huntCandidates.map((c) => ({ ...c })),
      memories: this.memories.map((m) => ({ ...m })),
      logs: this.logs.map((l) => ({ ...l })),
      matched_signal: matched
        ? { frequency_hz: matched.frequency_hz, label: matched.label, mode: matched.mode }
        : null,
    };
  }
}
