// Source-verified firmware HTTP / WebSocket contract helpers mirroring:
// - apps/orcsdr-tab5/ui/web_command.hpp (14 open= IDs, tune= bounds, literal actions)
// - apps/orcsdr-tab5/ui/web_console.cpp (47-byte body cap, 0..255 volume, 64-bin spectrum)
// - apps/orcsdr-tab5/ui/main.cpp (kRtlVolumeMax=255, kRtlVolumeStep=16, rtl_mode_name, line 8410 audio gate)

export const FIRMWARE_VOLUME_MIN = 0;
export const FIRMWARE_VOLUME_MAX = 255;
export const FIRMWARE_VOLUME_DEFAULT = 128;
export const FIRMWARE_VOLUME_STEP = 16;

export const FIRMWARE_ACTION_MAX_BYTES = 47; // web_console.cpp:263 char body[48]{}
export const FIRMWARE_TUNE_MIN_HZ = 24_000; // web_command.hpp:8
export const FIRMWARE_TUNE_MAX_HZ = 1_766_000_000; // web_command.hpp:9
export const FIRMWARE_ACTION_DRAIN_MS = 400; // main.cpp:20966
export const FIRMWARE_MAX_CLIENT_SOCKETS = 2; // web_console.cpp:340 max_open_sockets=5 (3 reserved by esp_http_server)

export const FIRMWARE_LITERAL_COMMANDS = new Set<string>([
  'volume_down',
  'volume_up',
  'sound_toggle',
  'span_down',
  'span_up',
  'step_down',
  'step_up',
]);

// Exact 14 dashboard IDs accepted by apps/orcsdr-tab5/ui/web_command.hpp:29-42
export const FIRMWARE_OPEN_IDS = new Set<string>([
  'home',
  'fm',
  'am',
  'p25',
  'adsb',
  'shortwave',
  'weather',
  'cb',
  'lora',
  'airband',
  'marine',
  'satellite',
  'rf_lab',
  'settings',
]);

export interface CommandValidationResult {
  valid: boolean;
  reason?: string;
}

export function validateFirmwareCommand(raw: string): CommandValidationResult {
  if (typeof raw !== 'string' || raw.length === 0 || raw.length > FIRMWARE_ACTION_MAX_BYTES) {
    return { valid: false, reason: 'invalid length' };
  }
  if (FIRMWARE_LITERAL_COMMANDS.has(raw)) {
    return { valid: true };
  }
  if (raw.startsWith('tune=')) {
    const digits = raw.slice(5);
    if (!/^\d+$/.test(digits)) {
      return { valid: false, reason: 'tune= requires integer Hz digits only' };
    }
    const hz = Number(digits);
    if (!Number.isSafeInteger(hz) || hz < FIRMWARE_TUNE_MIN_HZ || hz > FIRMWARE_TUNE_MAX_HZ) {
      return { valid: false, reason: 'frequency outside 24 kHz–1766 MHz firmware bounds' };
    }
    return { valid: true };
  }
  if (raw.startsWith('open=')) {
    const id = raw.slice(5);
    if (!FIRMWARE_OPEN_IDS.has(id)) {
      return { valid: false, reason: `open=${id} is not supported by firmware web_command.hpp` };
    }
    return { valid: true };
  }
  return { valid: false, reason: 'unknown command' };
}

// Firmware rtl_live_volume is 0..255 (main.cpp:728-736), NOT 0..100
export function volumeToPercent(rawVolume?: number): number {
  if (typeof rawVolume !== 'number' || !Number.isFinite(rawVolume)) return 0;
  const clamped = Math.max(FIRMWARE_VOLUME_MIN, Math.min(FIRMWARE_VOLUME_MAX, rawVolume));
  return Math.round((clamped / FIRMWARE_VOLUME_MAX) * 100);
}

// Firmware reports battery_percent = -1 when battery telemetry is unavailable (main.cpp:11740)
export function formatBatteryPercent(rawBattery?: number): string {
  if (typeof rawBattery !== 'number' || !Number.isFinite(rawBattery) || rawBattery < 0) {
    return '—';
  }
  return `${Math.min(100, Math.round(rawBattery))}%`;
}

export interface NormalizedFirmwareMode {
  raw: string;
  display: string;
  isFm: boolean;
  isLora: boolean;
  audioSupported: boolean;
}

// Normalizes real firmware status.mode strings (main.cpp:2936 rtl_mode_name + home_vfo::demod_name:
// "WBFM", "WFM", "NFM", "AM", "USB", "LSB", "CSS", "1090", "P25 C4FM", "POCSAG1200", "AUTO")
// as well as lowercase dashboard IDs used in legacy web_console.html checks.
export function normalizeFirmwareMode(mode?: string): NormalizedFirmwareMode {
  const raw = (mode ?? '').trim();
  const upper = raw.toUpperCase();
  if (!upper) {
    return { raw: '', display: 'STANDBY', isFm: false, isLora: false, audioSupported: true };
  }
  if (upper === 'WBFM' || upper === 'WFM' || upper === 'FM') {
    return { raw, display: 'WBFM', isFm: true, isLora: false, audioSupported: true };
  }
  if (upper === 'CSS' || upper === 'LORA') {
    // main.cpp:8410 skips demodulate_home() -> web_audio::publish() on RtlBand::lora
    return { raw, display: 'CSS (LORA)', isFm: false, isLora: true, audioSupported: false };
  }
  if (upper === '1090' || upper === 'ADSB') {
    return { raw, display: '1090 (ADS-B)', isFm: false, isLora: false, audioSupported: false };
  }
  if (upper === 'P25 C4FM' || upper === 'P25') {
    return { raw, display: 'P25 C4FM', isFm: false, isLora: false, audioSupported: false };
  }
  if (upper === 'POCSAG1200' || upper === 'POCSAG') {
    return { raw, display: 'POCSAG1200', isFm: false, isLora: false, audioSupported: false };
  }
  return { raw, display: upper, isFm: false, isLora: false, audioSupported: true };
}
