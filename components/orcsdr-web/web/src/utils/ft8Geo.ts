import {
  FT8_DECODER_CAPS,
  type Ft8ClockSyncLevel,
  type Ft8Decode,
  type Ft8DecodeKind,
  type Ft8DecoderState,
  type Ft8DigitalMode,
  type Ft8HunterEvidence,
  type Ft8HunterMode,
  type Ft8HunterPhase,
} from '../types/orcsdr';

// Exact port of apps/orcsdr-tab5/ui/ft8_model.cpp band tables
export interface Ft8BandPreset {
  index: number;
  label: string;
  ft8DialHz: number;
  ft4DialHz: number;
  js8DialHz: number;
  common: boolean;
}

export const FT8_AUDIO_LOW_HZ = 200;
export const FT8_AUDIO_HIGH_HZ = 3000;

export const FT8_BANDS: Ft8BandPreset[] = [
  { index: 0, label: '160m', ft8DialHz: 1840000, ft4DialHz: 1840000, js8DialHz: 1842000, common: true },
  { index: 1, label: '80m', ft8DialHz: 3573000, ft4DialHz: 3575000, js8DialHz: 3578000, common: true },
  { index: 2, label: '60m', ft8DialHz: 5357000, ft4DialHz: 5357000, js8DialHz: 5357000, common: false },
  { index: 3, label: '40m', ft8DialHz: 7074000, ft4DialHz: 7047500, js8DialHz: 7078000, common: true },
  { index: 4, label: '30m', ft8DialHz: 10136000, ft4DialHz: 10140000, js8DialHz: 10130000, common: true },
  { index: 5, label: '20m', ft8DialHz: 14074000, ft4DialHz: 14080000, js8DialHz: 14078000, common: true },
  { index: 6, label: '17m', ft8DialHz: 18100000, ft4DialHz: 18104000, js8DialHz: 18104000, common: true },
  { index: 7, label: '15m', ft8DialHz: 21074000, ft4DialHz: 21140000, js8DialHz: 21078000, common: true },
  { index: 8, label: '12m', ft8DialHz: 24915000, ft4DialHz: 24919000, js8DialHz: 24922000, common: true },
  { index: 9, label: '10m', ft8DialHz: 28074000, ft4DialHz: 28180000, js8DialHz: 28078000, common: true },
  { index: 10, label: '6m', ft8DialHz: 50313000, ft4DialHz: 50318000, js8DialHz: 50318000, common: true },
  { index: 11, label: '2m', ft8DialHz: 144174000, ft4DialHz: 144170000, js8DialHz: 144174000, common: false },
];

export const JS8_SUBMODES: Array<{ mode: Ft8DigitalMode; label: string }> = [
  { mode: 'js8_normal', label: 'NORMAL 15s' },
  { mode: 'js8_fast', label: 'FAST 10s' },
  { mode: 'js8_40', label: '40  6s' },
  { mode: 'js8_slow', label: 'SLOW 30s' },
  { mode: 'js8_60_experimental', label: '60 EXP' },
];

export const FT8_TUNE_STEPS_HZ = [10, 100, 1000, 5000, 10000, 100000] as const;
export const FT8_TUNE_STEP_LABELS = ['10 Hz', '100 Hz', '1 kHz', '5 kHz', '10 kHz', '100 kHz'] as const;
export const FT8_MIN_DIAL_HZ = 500000;
export const FT8_MAX_DIAL_HZ = 1766000000;

export function modeIsJs8(mode: Ft8DigitalMode): boolean {
  return (
    mode === 'js8_normal' ||
    mode === 'js8_fast' ||
    mode === 'js8_40' ||
    mode === 'js8_slow' ||
    mode === 'js8_60_experimental'
  );
}

export function modeFamilyIndex(mode: Ft8DigitalMode): 0 | 1 | 2 {
  if (mode === 'ft8') return 0;
  if (mode === 'ft4') return 1;
  return 2;
}

export function modeFamilyName(family: 0 | 1 | 2): string {
  return family === 0 ? 'FT8' : family === 1 ? 'FT4' : 'JS8CALL';
}

export function familyTitle(mode: Ft8DigitalMode): string {
  if (mode === 'ft4') return 'FT4 RX';
  return modeIsJs8(mode) ? 'JS8 RX' : 'FT8 RX';
}

export function modeName(mode: Ft8DigitalMode): string {
  switch (mode) {
    case 'ft8':
      return 'FT8';
    case 'ft4':
      return 'FT4';
    case 'js8_normal':
      return 'JS8 NORMAL';
    case 'js8_fast':
      return 'JS8 FAST';
    case 'js8_40':
      return 'JS8 40';
    case 'js8_slow':
      return 'JS8 SLOW';
    case 'js8_60_experimental':
      return 'JS8 60 EXP';
  }
}

export function modeSlotMs(mode: Ft8DigitalMode): number {
  switch (mode) {
    case 'ft8':
      return 15000;
    case 'ft4':
      return 7500;
    case 'js8_normal':
      return 15000;
    case 'js8_fast':
      return 10000;
    case 'js8_40':
      return 6000;
    case 'js8_slow':
      return 30000;
    case 'js8_60_experimental':
      return 4000;
  }
}

export function slotSecondsText(mode: Ft8DigitalMode): string {
  const ms = modeSlotMs(mode);
  return ms % 1000 === 0 ? String(ms / 1000) : (ms / 1000).toFixed(1);
}

export function modeDialHz(bandIndex: number, mode: Ft8DigitalMode): number {
  const b = FT8_BANDS[bandIndex];
  if (!b) return 0;
  if (modeIsJs8(mode)) return b.js8DialHz;
  return mode === 'ft4' ? b.ft4DialHz : b.ft8DialHz;
}

export function modeSupported(capabilities: number, mode: Ft8DigitalMode): boolean {
  if (capabilities === 0) return mode === 'ft8';
  switch (mode) {
    case 'ft8':
      return (capabilities & FT8_DECODER_CAPS.ft8) !== 0;
    case 'ft4':
      return (capabilities & FT8_DECODER_CAPS.ft4) !== 0;
    case 'js8_normal':
      return (capabilities & (FT8_DECODER_CAPS.js8 | FT8_DECODER_CAPS.js8_normal)) !== 0;
    case 'js8_fast':
    case 'js8_40':
    case 'js8_slow':
    case 'js8_60_experimental':
      return (capabilities & FT8_DECODER_CAPS.js8) !== 0;
  }
}

export function familyAvailable(capabilities: number, family: 0 | 1 | 2): boolean {
  if (family === 0) return modeSupported(capabilities, 'ft8');
  if (family === 1) return modeSupported(capabilities, 'ft4');
  return JS8_SUBMODES.some((s) => modeSupported(capabilities, s.mode));
}

export function slotClock(utcMs: number, mode: Ft8DigitalMode) {
  const periodMs = modeSlotMs(mode);
  const slotIndex = Math.floor(utcMs / periodMs);
  const elapsedMs = utcMs % periodMs;
  const remainingMs = periodMs - elapsedMs;
  const secInMin = Math.floor(utcMs / 1000) % 60;
  return {
    slotIndex,
    elapsedMs,
    remainingMs,
    firstHalfMinute: secInMin < 30,
    periodMs,
  };
}

export function formatUtcTime(epochSec: number): string {
  if (!epochSec) return '--:--:--';
  const d = new Date(epochSec * 1000);
  const pad = (n: number) => String(n).padStart(2, '0');
  return `${pad(d.getUTCHours())}:${pad(d.getUTCMinutes())}:${pad(d.getUTCSeconds())}`;
}

export function formatUtcStamp(epochSec: number): string {
  if (!epochSec) return '--';
  const d = new Date(epochSec * 1000);
  const pad = (n: number) => String(n).padStart(2, '0');
  return `${d.getUTCFullYear()}-${pad(d.getUTCMonth() + 1)}-${pad(d.getUTCDate())}  ${pad(d.getUTCHours())}:${pad(d.getUTCMinutes())} UTC`;
}

export function formatDialMhz(hz: number): string {
  if (!hz) return '--';
  return `${(hz / 1_000_000).toFixed(6)} MHz`;
}

export function kindName(kind: Ft8DecodeKind): string {
  switch (kind) {
    case 'cq':
      return 'CQ';
    case 'qso':
      return 'QSO';
    case 'free_text':
      return 'TEXT';
    case 'unknown':
      return '?';
  }
}

export function decoderStateName(state: Ft8DecoderState): string {
  switch (state) {
    case 'unbound':
      return 'UNBOUND';
    case 'armed':
      return 'ARMED';
    case 'listening':
      return 'LISTENING';
    case 'decoding':
      return 'DECODING';
    case 'ready':
      return 'READY';
    case 'error':
      return 'ERROR';
    case 'no_memory':
      return 'NO MEMORY';
  }
}

export function hunterModeName(mode: Ft8HunterMode): string {
  return mode === 'decode' ? 'DECODE HUNT' : 'FAST HUNT';
}

export function hunterPhaseName(phase: Ft8HunterPhase): string {
  switch (phase) {
    case 'idle':
      return 'IDLE';
    case 'tuning':
      return 'TUNING';
    case 'waiting_slot':
      return 'WAIT SLOT';
    case 'observing':
      return 'OBSERVING';
    case 'decoding':
      return 'DECODING';
    case 'complete':
      return 'COMPLETE';
    case 'stopped':
      return 'STOPPED';
    case 'error':
      return 'ERROR';
  }
}

export function hunterEvidenceName(evidence: Ft8HunterEvidence): string {
  switch (evidence) {
    case 'quiet':
      return 'QUIET';
    case 'energy':
      return 'ENERGY';
    case 'signature':
      return 'FT8 SIG';
    case 'decoded':
      return 'DECODED';
  }
}

// Exact port of apps/orcsdr-tab5/ui/clock_sync_status.cpp
function formatAgeShort(seconds: number): string {
  if (seconds < 90) return 'NOW';
  if (seconds < 3600) return `${Math.floor((seconds + 30) / 60)}m`;
  return `${Math.floor(seconds / 3600)}h`;
}

function formatAgeLong(seconds: number): string {
  if (seconds < 90) return 'JUST NOW';
  if (seconds < 3600) return `${Math.floor((seconds + 30) / 60)} MIN AGO`;
  return `${Math.floor(seconds / 3600)} H AGO`;
}

export function clockChipText(
  level: Ft8ClockSyncLevel,
  ageSeconds: number,
): { title: string; value: string; tone: 'green' | 'cyan' | 'amber' } {
  const age = formatAgeShort(ageSeconds);
  const title = level === 'syncing' ? 'CLOCK' : 'CLOCK - TAP';
  const tone =
    level === 'synced' || level === 'signal'
      ? 'green'
      : level === 'syncing'
        ? 'cyan'
        : 'amber';
  switch (level) {
    case 'synced':
      return { title, value: `SYNCED ${age}`, tone };
    case 'syncing':
      return { title, value: 'SYNCING', tone };
    case 'stale':
      return { title, value: `STALE ${age}`, tone };
    case 'failed':
      return { title, value: 'FAILED', tone };
    case 'no_wifi':
      return { title, value: 'NO WI-FI', tone };
    case 'signal':
      return { title, value: `VIA RF ${age}`, tone };
    case 'unsynced':
    default:
      return { title, value: 'UNSYNCED', tone };
  }
}

export function clockLongText(level: Ft8ClockSyncLevel, ageSeconds: number): string {
  const age = formatAgeLong(ageSeconds);
  switch (level) {
    case 'synced':
      return `SYNCED ${age}`;
    case 'syncing':
      return 'SYNCING...';
    case 'stale':
      return `STALE, SYNCED ${age}`;
    case 'failed':
      return 'SYNC FAILED';
    case 'no_wifi':
      return 'NOT SYNCED, NO WI-FI';
    case 'signal':
      return `FROM RF SIGNALS ${age}`;
    case 'unsynced':
    default:
      return 'NOT SYNCED';
  }
}

// Exact port of apps/orcsdr-tab5/ui/ft8_model.cpp Maidenhead & great-circle math
export interface GeoPoint {
  latitude: number;
  longitude: number;
  precision: number;
}

export function maidenheadValid(locator: string): boolean {
  if (!locator) return false;
  const n = locator.length;
  if (n !== 4 && n !== 6 && n !== 8) return false;
  const u = locator.toUpperCase();
  if (u[0] < 'A' || u[0] > 'R' || u[1] < 'A' || u[1] > 'R') return false;
  if (u[2] < '0' || u[2] > '9' || u[3] < '0' || u[3] > '9') return false;
  if (n >= 6) {
    if (u[4] < 'A' || u[4] > 'X' || u[5] < 'A' || u[5] > 'X') return false;
  }
  if (n === 8) {
    if (u[6] < '0' || u[6] > '9' || u[7] < '0' || u[7] > '9') return false;
  }
  return true;
}

export function maidenheadCenter(locator: string): GeoPoint | null {
  if (!maidenheadValid(locator)) return null;
  const u = locator.toUpperCase();
  const n = u.length;
  let lon = -180 + (u.charCodeAt(0) - 65) * 20 + Number(u[2]) * 2;
  let lat = -90 + (u.charCodeAt(1) - 65) * 10 + Number(u[3]) * 1;
  let cellLon = 2;
  let cellLat = 1;
  if (n >= 6) {
    cellLon /= 24;
    cellLat /= 24;
    lon += (u.charCodeAt(4) - 65) * cellLon;
    lat += (u.charCodeAt(5) - 65) * cellLat;
  }
  if (n === 8) {
    cellLon /= 10;
    cellLat /= 10;
    lon += Number(u[6]) * cellLon;
    lat += Number(u[7]) * cellLat;
  }
  return {
    latitude: lat + cellLat / 2,
    longitude: lon + cellLon / 2,
    precision: n,
  };
}

export function distanceBearing(
  from: { latitude: number; longitude: number },
  to: { latitude: number; longitude: number },
): { distanceKm: number; bearingDeg: number } | null {
  if (
    !Number.isFinite(from.latitude) ||
    !Number.isFinite(from.longitude) ||
    !Number.isFinite(to.latitude) ||
    !Number.isFinite(to.longitude)
  ) {
    return null;
  }
  if (
    Math.abs(from.latitude) > 90 ||
    Math.abs(to.latitude) > 90 ||
    Math.abs(from.longitude) > 180 ||
    Math.abs(to.longitude) > 180
  ) {
    return null;
  }
  const rad = Math.PI / 180;
  const earthKm = 6371;
  const p1 = from.latitude * rad;
  const p2 = to.latitude * rad;
  const dl = (to.longitude - from.longitude) * rad;
  const sdp = Math.sin((p2 - p1) / 2);
  const sdl = Math.sin(dl / 2);
  const a = Math.min(1, Math.max(0, sdp * sdp + Math.cos(p1) * Math.cos(p2) * sdl * sdl));
  const distanceKm = 2 * earthKm * Math.asin(Math.sqrt(a));
  const y = Math.sin(dl) * Math.cos(p2);
  const x = Math.cos(p1) * Math.sin(p2) - Math.sin(p1) * Math.cos(p2) * Math.cos(dl);
  let bearingDeg = Math.atan2(y, x) / rad;
  if (bearingDeg < 0) bearingDeg += 360;
  if (bearingDeg >= 360) bearingDeg -= 360;
  return { distanceKm, bearingDeg };
}

// Exact port of apps/orcsdr-tab5/ui/ft8_conditions.cpp
export const SECTOR_NAMES = ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW'] as const;

export function bearingSector(bearingDeg: number): number {
  if (!Number.isFinite(bearingDeg)) return 0;
  let b = bearingDeg % 360;
  if (b < 0) b += 360;
  return Math.floor((b + 22.5) / 45) % 8;
}

export interface Ft8Conditions {
  stations: number;
  farthestValid: boolean;
  farthestKm: number;
  farthestBearingDeg: number;
  farthestCall: string;
  medianKm: number;
  sectorCounts: number[];
}

export function computeConditions(
  decodes: Ft8Decode[],
  station: { latitude: number; longitude: number },
): Ft8Conditions {
  const byCall = new Map<string, { utc: number; km: number; bearing: number }>();
  for (const d of decodes) {
    if (!d.callsign || !maidenheadValid(d.grid)) continue;
    const center = maidenheadCenter(d.grid);
    if (!center) continue;
    const geom = distanceBearing(station, center);
    if (!geom) continue;
    const existing = byCall.get(d.callsign);
    if (!existing || d.utc_epoch >= existing.utc) {
      byCall.set(d.callsign, { utc: d.utc_epoch, km: geom.distanceKm, bearing: geom.bearingDeg });
    }
  }
  const sectorCounts = [0, 0, 0, 0, 0, 0, 0, 0];
  const distances: number[] = [];
  let farthestValid = false;
  let farthestKm = 0;
  let farthestBearingDeg = 0;
  let farthestCall = '';

  for (const [call, info] of byCall.entries()) {
    distances.push(info.km);
    sectorCounts[bearingSector(info.bearing)] += 1;
    if (!farthestValid || info.km > farthestKm) {
      farthestValid = true;
      farthestKm = info.km;
      farthestBearingDeg = info.bearing;
      farthestCall = call;
    }
  }

  distances.sort((a, b) => a - b);
  const n = distances.length;
  const medianKm =
    n === 0 ? 0 : n % 2 === 1 ? distances[Math.floor(n / 2)] : 0.5 * (distances[n / 2 - 1] + distances[n / 2]);

  return {
    stations: n,
    farthestValid,
    farthestKm,
    farthestBearingDeg,
    farthestCall,
    medianKm,
    sectorCounts,
  };
}

// Exact port of apps/orcsdr-tab5/ui/ft8_tuning.cpp
export function parseExpertMhz(text: string): number | null {
  if (!text) return null;
  let whole = 0;
  let fraction = 0;
  let decimals = 0;
  let dot = false;
  let digits = false;
  for (let i = 0; i < text.length; i++) {
    const ch = text[i];
    if (ch === '.') {
      if (dot) return null;
      dot = true;
    } else if (ch >= '0' && ch <= '9') {
      digits = true;
      const d = ch.charCodeAt(0) - 48;
      if (!dot) {
        whole = whole * 10 + d;
        if (whole > 5000) return null;
      } else {
        if (decimals >= 6) return null;
        fraction = fraction * 10 + d;
        decimals += 1;
      }
    } else {
      return null;
    }
  }
  if (!digits) return null;
  for (let i = decimals; i < 6; i++) fraction *= 10;
  const value = whole * 1_000_000 + fraction;
  if (value < FT8_MIN_DIAL_HZ || value > FT8_MAX_DIAL_HZ) return null;
  return value;
}

export function applyTuneSteps(dialHz: number, detents: number, stepHz: number): number {
  const next = dialHz + detents * stepHz;
  return Math.max(FT8_MIN_DIAL_HZ, Math.min(FT8_MAX_DIAL_HZ, next));
}

export function applyTuneEntryKey(current: string, key: string): string {
  if (key === '<') {
    return current.slice(0, -1);
  }
  if (current.length >= 11) return current;
  if (key === '.') {
    if (current.includes('.')) return current;
    if (current.length === 0) return '0.';
    return current + '.';
  }
  if (key < '0' || key > '9') return current;
  const dotIdx = current.indexOf('.');
  if (dotIdx >= 0 && current.length - dotIdx - 1 >= 6) return current;
  if (current === '0') return key;
  return current + key;
}

// Exact StandardFacts from apps/orcsdr-tab5/ui/ft8_dashboard.cpp:1148-1163
export interface Ft8StandardFacts {
  signal: string;
  code: string;
  messages: string;
  snr: string;
  snrTone: 'green' | 'amber';
}

export function standardFacts(mode: Ft8DigitalMode): Ft8StandardFacts {
  if (mode === 'ft8') {
    return {
      signal: '15 s slot  /  79 symbols  /  8 tones x 6.25 Hz  /  50 Hz wide',
      code: 'LDPC(174,91) + CRC-14',
      messages: 'CQ, CALLS, GRIDS, REPORTS (CONTEST TYPES PENDING)',
      snr: 'ESTIMATED FROM THE SIGNAL',
      snrTone: 'green',
    };
  }
  if (mode === 'ft4') {
    return {
      signal: '7.5 s slot  /  105 symbols (with ramps)  /  4 tones x 20.83 Hz',
      code: 'LDPC(174,91) + CRC-14',
      messages: 'CQ, CALLS, GRIDS, REPORTS (CONTEST TYPES PENDING)',
      snr: 'ESTIMATED FROM THE SIGNAL',
      snrTone: 'green',
    };
  }
  return {
    signal: '15 s slot  /  79 symbols  /  8 tones x 6.25 Hz  /  50 Hz wide',
    code: 'LDPC(174,87) + CRC-12',
    messages: 'HEARTBEAT SNR REPLIES (OTHER FRAME TYPES PENDING)',
    snr: 'SENT BY THE STATION, NOT MEASURED',
    snrTone: 'amber',
  };
}

// Verbatim help pages ported from apps/orcsdr-tab5/ui/ft8_info_text.cpp
export type Ft8TabId = 'live' | 'decodes' | 'map' | 'hunter' | 'heard' | 'setup';

export interface Ft8InfoPage {
  title: string;
  paragraphs: string[];
}

export function ft8InfoPage(tab: Ft8TabId, mode: Ft8DigitalMode): Ft8InfoPage {
  switch (tab) {
    case 'live':
      return {
        title: 'LIVE',
        paragraphs: [
          'WATERFALL (left): time scrolls down the screen. Each bright streak is a signal. The numbers along the bottom are audio pitch in Hz (200 to 3000), not the radio frequency.',
          'SLOT DIAL (right): digital modes send in fixed time slots. The ring fills as the slot runs. When it ends, the decoder reads that slot. FT8 and JS8 Normal use 15 second slots. FT4 uses 7.5 seconds.',
          'DIAL: the radio frequency. Auto uses the standard one for the band. MODE: FT8, FT4 or JS8. The decoder reads one mode at a time. CLOCK must say SYNCED / VIA RF. Slot timing needs accurate UTC time. DECODER: LISTENING, DECODING or READY shows what it is doing now. GAIN: tap it to set the receiver gain: AUTO, or a manual step with a live input-level meter that warns when the input is overloaded.',
          'LATEST DECODES (bottom): the newest messages as they arrive.',
          'If Expert Tuning is on (Setup), the DIAL box says TAP TO TUNE. Tap it to type a frequency or step it up and down.',
        ],
      };
    case 'decodes':
      return {
        title: 'DECODES',
        paragraphs: [
          'Every message the decoder has read this session, newest first.',
          'UTC — the time of the slot the message arrived in. SNR — signal strength over noise. A dash means it is not available (JS8 messages carry the sender\'s own number). DT — how early or late the signal was, in seconds. DF — the audio pitch of the signal in Hz. TYPE — CQ means someone is calling anyone. A ? is not classified. MESSAGE — the text. GRID, DIST and BRG come from the sender\'s grid locator: where they are, how far, and which way.',
          'NEW — a callsign heard for the first time (never before). BAR — the coloured marker at the left of a row: green = first time heard, blue = heard on an earlier occasion, gold = worked. TAP — tap a row to see when that station was first and last heard, how often, and on which bands and modes.',
          'DIST and BRG need your own location to be set. NEWER and OLDER page through the list. CLEAR empties this list on screen. Saved logs on the SD card are not touched.',
        ],
      };
    case 'map':
      return {
        title: 'MAP',
        paragraphs: [
          'Stations are placed by their Maidenhead grid locator, for example EN82, which is a square on the map about 100 by 150 km.',
          'Only stations that send a grid can appear. FT8 and FT4 CQ calls usually include one.',
          'JS8 heartbeat replies do not carry a grid, so a JS8 map stays empty until frames that include a grid are decoded.',
          'Your own position comes from Settings. Without it there is no distance or direction.',
          'No Internet is used. The map is built into the device.',
        ],
      };
    case 'hunter':
      return {
        title: 'HUNTER',
        paragraphs: [
          'The Hunter finds which band has FT8 activity right now, so you do not have to try each band by hand.',
          'It visits the common bands one after another and listens. FAST HUNT checks signal energy for about 6 seconds per band. DECODE HUNT listens for two slots and also tries to decode messages.',
          'Each band gets the strongest evidence it showed: QUIET (nothing there), ENERGY (some signal power), FT8 SIG (something that looks like an FT8 signal), DECODED (at least one valid message).',
          'The best band is the one with the strongest evidence, then the most decodes, then the best signal. When it is COMPLETE, LISTEN BEST tunes to it. STOP ends a hunt early.',
          'The Hunter uses FT8 today. FT4 and JS8 hunts are not available yet.',
        ],
      };
    case 'heard':
      return {
        title: 'HEARD',
        paragraphs: [
          'Each callsign decoded this session, shown once with its grid, last audio pitch and signal report. It is a who-is-on list, not a log of every message. Tap a station to see its history on this device.',
          'CONDITIONS (right) summarises what was decoded: the farthest station, the typical distance, and which directions the signals come from. It needs your location and stations that sent a grid.',
          'Everything here comes from this device\'s own decodes. The history is kept on the SD card. No Internet lookups are made.',
        ],
      };
    case 'setup':
      if (mode === 'ft4') {
        return {
          title: 'SETUP - FT4',
          paragraphs: [
            'Choose the standard to receive: FT8, FT4 or JS8CALL. The decoder reads one at a time, and each uses its own frequencies.',
            'FT4 uses 7.5 second slots, 105 symbols including ramps, 4 tones 20.83 Hz apart, about 83 Hz wide, with LDPC(174,91) and a 14-bit CRC to check every message. It is quicker than FT8 and a little less sensitive. SNR is estimated from the signal.',
            'DECODER BINDING and UTC SLOT CLOCK show if the decoder is running and the clock is accurate enough for slot timing.',
            'EXPERT TUNING: leave it off and Auto uses the standard dial for each band. Check it to type a dial frequency or step it by 10 Hz to 100 kHz (tap DIAL on Live). OrcDial is optional: with expert tuning on, tapping its centre switches the knob between bands and fine tuning.',
            'OrcSDR only receives. It never transmits.',
          ],
        };
      }
      if (modeIsJs8(mode)) {
        return {
          title: 'SETUP - JS8CALL',
          paragraphs: [
            'Choose the standard to receive: FT8, FT4 or JS8CALL. The decoder reads one at a time, and each uses its own frequencies.',
            'JS8 has several speeds. Only NORMAL works today; the others stay grey until their decoders are verified.',
            'The rows below describe JS8 Normal: 15 second slots, 79 symbols, 8 tones 6.25 Hz apart, about 50 Hz wide, with LDPC(174,87) and a 12-bit CRC. Only heartbeat SNR replies are shown as messages so far. The SNR number is what the sender reported, not what we measured.',
            'DECODER BINDING and UTC SLOT CLOCK show if the decoder is running and the clock is accurate enough for slot timing.',
            'EXPERT TUNING: leave it off and Auto uses the standard dial for each band. Check it to type a dial frequency or step it by 10 Hz to 100 kHz (tap DIAL on Live). OrcSDR only receives. It never transmits.',
          ],
        };
      }
      return {
        title: 'SETUP - FT8',
        paragraphs: [
          'Choose the standard to receive: FT8, FT4 or JS8CALL. The decoder reads one at a time, and each uses its own frequencies.',
          'The rows below describe FT8: 15 second slots, 79 symbols, 8 tones 6.25 Hz apart, about 50 Hz wide, with LDPC(174,91) and a 14-bit CRC to check every message. SNR is estimated from the signal.',
          'DECODER BINDING and UTC SLOT CLOCK show if the decoder is running and the clock is accurate enough for slot timing.',
          'EXPERT TUNING: leave it off and Auto uses the standard dial for each band. Check it to type a dial frequency or step it by 10 Hz to 100 kHz (tap DIAL on Live). OrcDial is optional: with expert tuning on, tapping its centre switches the knob between bands and fine tuning.',
          'OrcSDR only receives. It never transmits.',
        ],
      };
  }
}
