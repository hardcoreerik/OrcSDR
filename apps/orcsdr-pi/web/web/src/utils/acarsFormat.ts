// Shared pure TypeScript port of OrcSDR native ACARS formatting, validation,
// regional presets, and ARINC 620 / 622 / 623 application interpretation.
//
// Authority sources:
// - apps/orcsdr-tab5/ui/acars_dashboard_model.{hpp,cpp}
// - apps/orcsdr-tab5/ui/acars_dashboard_ui.{hpp,cpp}
// - apps/orcsdr-tab5/ui/acars_interpret.{hpp,cpp}
// - apps/orcsdr-tab5/ui/acars_receiver.{hpp,cpp}

export const ACARS_MIN_HZ = 118_000_000;
export const ACARS_MAX_HZ = 137_000_000;
export const ACARS_STEP_HZ = 25_000;

export const ACARS_HISTORY_CAPACITY = 48;
export const ACARS_AIRCRAFT_TABLE = 16;
export const ACARS_AIRCRAFT_HISTORY = 6;
export const ACARS_LIVE_ROWS_PER_PAGE = 12;
export const ACARS_AIRCRAFT_ROWS_PER_PAGE = 8;
export const ACARS_ARCHIVE_ROWS_PER_PAGE = 8;

export type AcarsRegionId = 'north_america' | 'europe' | 'asia_pacific';
export type AcarsTextFormat = 'escaped' | 'plain';
export type AcarsMessageFilter = 'all' | 'repaired_only';
export type AcarsAircraftSort = 'recent' | 'most_messages';
export type AcarsDemoScenario = 'mixed' | 'full' | 'empty' | 'disconnected' | 'paused' | 'no_time';
export type AcarsReceiverState = 'disconnected' | 'unavailable' | 'paused' | 'running' | 'error';
export type AcarsTuneState = 'not_tuned' | 'pending' | 'tuned' | 'failed';
export type AcarsSource = 'live' | 'demo';

export interface AcarsPresetChannel {
  frequency_hz: number;
  label: string;
  source: string;
  region: AcarsRegionId;
  vdl2: boolean;
}

export interface AcarsRegionSpec {
  id: AcarsRegionId;
  name: string;
  presets: AcarsPresetChannel[];
}

// Mirrors apps/orcsdr-tab5/ui/acars_receiver.hpp: is_vdl2_channel(136.725..136.975 MHz)
export function isVdl2Channel(frequencyHz: number): boolean {
  return frequencyHz >= 136_725_000 && frequencyHz <= 136_975_000;
}

// Verbatim regional presets from apps/orcsdr-tab5/ui/acars_dashboard_model.cpp:16-36.
// 131.550 MHz is North America primary (not claimed as universal).
export const ACARS_REGIONS: AcarsRegionSpec[] = [
  {
    id: 'north_america',
    name: 'NORTH AMERICA',
    presets: [
      { frequency_hz: 131_550_000, label: 'PRIMARY', source: 'ARINC / ICAO Annex 10', region: 'north_america', vdl2: false },
      { frequency_hz: 130_025_000, label: 'SECONDARY', source: 'ARINC North America', region: 'north_america', vdl2: false },
      { frequency_hz: 129_125_000, label: 'US / CA', source: 'ARINC North America', region: 'north_america', vdl2: false },
      { frequency_hz: 130_450_000, label: 'US / CA', source: 'ARINC North America', region: 'north_america', vdl2: false },
      { frequency_hz: 131_125_000, label: 'US', source: 'ARINC United States', region: 'north_america', vdl2: false },
      { frequency_hz: 130_425_000, label: 'US', source: 'ARINC United States', region: 'north_america', vdl2: false },
      { frequency_hz: 136_975_000, label: 'VDL2', source: 'ICAO VDL Mode 2 (SITA/ARINC)', region: 'north_america', vdl2: true },
    ],
  },
  {
    id: 'europe',
    name: 'EUROPE',
    presets: [
      { frequency_hz: 131_725_000, label: 'PRIMARY', source: 'SITA Europe', region: 'europe', vdl2: false },
      { frequency_hz: 131_525_000, label: 'SECONDARY', source: 'SITA Europe', region: 'europe', vdl2: false },
      { frequency_hz: 131_825_000, label: 'EXTRA', source: 'SITA Europe', region: 'europe', vdl2: false },
      { frequency_hz: 131_550_000, label: 'WORLDWIDE', source: 'ARINC / ICAO Annex 10', region: 'europe', vdl2: false },
      { frequency_hz: 136_975_000, label: 'VDL2', source: 'ICAO VDL Mode 2 CSC', region: 'europe', vdl2: true },
    ],
  },
  {
    id: 'asia_pacific',
    name: 'ASIA-PACIFIC',
    presets: [
      { frequency_hz: 131_550_000, label: 'PRIMARY', source: 'ARINC / ICAO Annex 10', region: 'asia_pacific', vdl2: false },
      { frequency_hz: 131_450_000, label: 'JAPAN', source: 'ARINC / AVICOM Japan', region: 'asia_pacific', vdl2: false },
      { frequency_hz: 136_975_000, label: 'VDL2', source: 'ICAO VDL Mode 2 CSC', region: 'asia_pacific', vdl2: true },
    ],
  },
];

export const ACARS_DEMO_SCENARIOS: Array<{ id: AcarsDemoScenario; name: string; description: string }> = [
  { id: 'mixed', name: 'MIXED', description: '14 deterministic synthetic ACARS messages with CRC OK and 1-2 bit repairs' },
  { id: 'full', name: 'FULL HISTORY', description: '60 synthetic messages injected to verify 48-slot ring eviction and 16-aircraft LRU' },
  { id: 'empty', name: 'EMPTY', description: 'Running demo receiver with 0 decoded messages (empty state check)' },
  { id: 'disconnected', name: 'DISCONNECTED', description: 'Receiver feed disconnected state (no RF link)' },
  { id: 'paused', name: 'PAUSED', description: 'Receiver stream paused state' },
  { id: 'no_time', name: 'NO CLOCK', description: 'Synthetic messages with UTC=0 falling back to +M:SS SINCE BOOT timestamps' },
];

export function getAcarsRegion(id: AcarsRegionId): AcarsRegionSpec {
  return ACARS_REGIONS.find((r) => r.id === id) ?? ACARS_REGIONS[0];
}

export function clampAcarsFrequencyHz(hz: number): number {
  if (!Number.isFinite(hz)) return 131_550_000;
  const clamped = Math.min(ACARS_MAX_HZ, Math.max(ACARS_MIN_HZ, Math.round(hz)));
  const steps = Math.round((clamped - ACARS_MIN_HZ) / ACARS_STEP_HZ);
  return ACARS_MIN_HZ + steps * ACARS_STEP_HZ;
}

// Mirrors acars_dashboard_model.cpp:135 normalise_tail()
export function normaliseTail(raw: string): string {
  if (!raw) return '';
  let i = 0;
  while (i < raw.length && (raw[i] === '.' || raw[i] === ' ')) i++;
  let end = raw.length;
  while (end > i && (raw[end - 1] === ' ' || raw[end - 1] === '\0')) end--;
  return raw.slice(i, end).slice(0, 7);
}

// Mirrors acars_dashboard_model.cpp:150 sanitize_preview()
// Note: matches model_self_check exact vector: ['A', 0, '\r', 0x03, 'z'] -> "A. .z"
export function sanitizePreview(raw: string, maxLen = 64): string {
  if (!raw) return '';
  let out = '';
  for (let i = 0; i < raw.length && out.length < maxLen; i++) {
    const code = raw.charCodeAt(i) & 0xff;
    if (code >= 0x20 && code <= 0x7e) {
      out += raw[i];
    } else if (code === 0x0d || code === 0x0a || code === 0x09) {
      if (out.length > 0 && out[out.length - 1] !== ' ') {
        out += ' ';
      }
    } else {
      out += '.';
    }
  }
  return out;
}

// Mirrors acars_dashboard_model.cpp:166 escape_text()
export function escapeText(raw: string, format: AcarsTextFormat = 'escaped'): string {
  if (!raw) return '';
  let out = '';
  for (let i = 0; i < raw.length; i++) {
    const code = raw.charCodeAt(i) & 0xff;
    if (code >= 0x20 && code <= 0x7e) {
      out += raw[i];
    } else if (format === 'plain') {
      if (code === 0x0d || code === 0x0a || code === 0x09) {
        out += ' ';
      } else {
        out += '.';
      }
    } else {
      if (code === 0x0d) out += '<CR>';
      else if (code === 0x0a) out += '<LF>';
      else if (code === 0x09) out += '<TAB>';
      else out += `<${code.toString(16).toUpperCase().padStart(2, '0')}>`;
    }
  }
  return out;
}

// Mirrors acars_dashboard_model.cpp:187 end_marker_name()
export function endMarkerName(marker: number): 'ETX' | 'ETB' | 'UNKNOWN' {
  if (marker === 0x03) return 'ETX';
  if (marker === 0x17) return 'ETB';
  return 'UNKNOWN';
}

export function fmtMhz(hz: number): string {
  if (!hz || !Number.isFinite(hz)) return '---.---';
  return (hz / 1_000_000).toFixed(3);
}

// Mirrors acars_dashboard_ui.cpp:fmt_time()
export function fmtAcarsTime(utcEpoch: number, rxMs: number, longForm = false): string {
  if (utcEpoch > 0) {
    const sec = Math.floor(utcEpoch) % 86400;
    const hh = String(Math.floor(sec / 3600)).padStart(2, '0');
    const mm = String(Math.floor((sec % 3600) / 60)).padStart(2, '0');
    const ss = String(sec % 60).padStart(2, '0');
    return longForm ? `${hh}:${mm}:${ss} UTC` : `${hh}:${mm}:${ss}`;
  }
  const totalSec = Math.floor(Math.max(0, rxMs) / 1000);
  const mins = Math.floor(totalSec / 60);
  const secs = String(totalSec % 60).padStart(2, '0');
  return longForm ? `+${mins}:${secs} SINCE BOOT` : `+${mins}:${secs}`;
}

export function fmtReceiverState(state: AcarsReceiverState): string {
  switch (state) {
    case 'running':
      return 'RECEIVER RUNNING';
    case 'paused':
      return 'RECEIVER PAUSED';
    case 'unavailable':
      return 'RECEIVER UNAVAILABLE';
    case 'error':
      return 'RECEIVER ERROR';
    case 'disconnected':
    default:
      return 'RECEIVER FEED NOT CONNECTED';
  }
}

export function fmtTuneState(state: AcarsTuneState, hasLiveReception: boolean): string {
  switch (state) {
    case 'tuned':
      return 'TUNED';
    case 'pending':
      return 'TUNE REQUEST PENDING';
    case 'failed':
      return 'TUNE FAILED';
    case 'not_tuned':
    default:
      return hasLiveReception ? 'NOT TUNED' : 'NOT TUNED - NO RECEIVER RUNTIME';
  }
}

// ---- ARINC 620 / 622 / 623 Label & Airline Tables (apps/orcsdr-tab5/ui/acars_interpret.cpp) ----

const ACARS_LABELS: Record<string, string> = {
  '_ ': 'No information / general response',
  '_?': 'General response / acknowledgement',
  '_d': 'Link ping (demand mode)',
  '_J': 'General response',
  'Q0': 'ACARS link test',
  'Q1': 'Departure / arrival report',
  'Q2': 'ETA report',
  'Q3': 'Clock update',
  'Q4': 'Voice circuit request',
  'Q5': 'Unable to process uplink',
  'Q6': 'Voice to ACARS change-over',
  'Q7': 'Delay message',
  'QA': 'Out event (gate departure)',
  'QB': 'Off event (takeoff)',
  'QC': 'On event (landing)',
  'QD': 'In event (gate arrival)',
  'QE': 'Out / fuel quantity',
  'QF': 'Off / destination',
  'QG': 'Out / return to gate',
  'QH': 'Out event report',
  'QK': 'Landing report',
  'QL': 'Arrival report',
  'QM': 'Arrival information',
  'QN': 'Diversion report',
  'QP': 'Out report',
  'QQ': 'Off report',
  'QR': 'On report',
  'QS': 'In report',
  'QT': 'Out / return',
  'QX': 'Intercept',
  'SQ': 'Ground station squitter',
  ':;': 'Frequency autotune command',
  'H1': 'Message to/from terminal (ARINC 620)',
  'H2': 'Meteorological report',
  '10': 'Airline operational report',
  '12': 'Position report',
  '13': 'Weather / turbulence report',
  '15': 'General aviation / position report',
  '16': 'Weather / position report',
  '17': 'Airline position / status report',
  '20': 'Crew / flight operations message',
  '21': 'Position report',
  '22': 'Position report',
  '24': 'Flight operations report',
  '25': 'Airline operational report',
  '26': 'Airline operational report',
  '28': 'In-range / arrival report',
  '30': 'Airline operational report',
  '32': 'Position / status report',
  '33': 'Position / flight report',
  '39': 'Airline operational report',
  '44': 'In-flight position / weather report',
  '4A': 'Airline operational message',
  '54': 'Voice contact request',
  '57': 'Alternate weather request',
  '5D': 'Automatic terminal information (ATIS)',
  '5U': 'Weather request',
  '5Y': 'Revision to previous ETA',
  '5Z': 'Airline designated downlink',
  '80': 'Crew-addressed downlink',
  '81': 'Crew-addressed downlink',
  '82': 'Crew-addressed downlink',
  '83': 'Position / weather downlink',
  'A1': 'Deliver oceanic clearance',
  'A4': 'Acknowledge PDC',
  'A6': 'Request ADS report',
  'A8': 'Deliver departure slot',
  'A9': 'Deliver ATIS information',
  'AA': 'ATC uplink (ARINC 622)',
  'B1': 'Request oceanic clearance',
  'B2': 'Request oceanic readback',
  'B3': 'Request departure clearance',
  'B4': 'Acknowledge departure clearance',
  'B5': 'Provide position report',
  'B6': 'Provide ADS report',
  'B9': 'Request ATIS information',
  'BA': 'ATC downlink (ARINC 622)',
  'C1': 'Uplink to cockpit printer',
  'SA': 'Media advisory',
  'AV': 'VDL2 data frame (non-ACARS)',
};

const ACARS_AIRLINES: Record<string, string> = {
  AA: 'American Airlines',
  AC: 'Air Canada',
  AF: 'Air France',
  AM: 'Aeromexico',
  AS: 'Alaska Airlines',
  BA: 'British Airways',
  CX: 'Cathay Pacific',
  DL: 'Delta Air Lines',
  EK: 'Emirates',
  F9: 'Frontier Airlines',
  FX: 'FedEx Express',
  HA: 'Hawaiian Airlines',
  IB: 'Iberia',
  JB: 'JetBlue',
  JL: 'Japan Airlines',
  KL: 'KLM',
  LH: 'Lufthansa',
  LX: 'SWISS',
  NH: 'All Nippon Airways',
  NK: 'Spirit Airlines',
  OO: 'SkyWest Airlines',
  QF: 'Qantas',
  QX: 'Horizon Air',
  SK: 'SAS',
  SQ: 'Singapore Airlines',
  UA: 'United Airlines',
  UP: 'UPS Airlines',
  VS: 'Virgin Atlantic',
  WN: 'Southwest Airlines',
  WS: 'WestJet',
  XE: 'ExpressJet',
  YX: 'Republic Airways',
};

const H1_SUBLABELS: Record<string, string> = {
  CF: 'central fault display',
  DF: 'flight data acquisition unit',
  M1: 'flight management computer 1',
  M2: 'flight management computer 2',
  M3: 'flight management computer 3',
  MD: 'flight management computer',
  PS: 'printer',
  T1: 'airline system T1',
  W1: 'weather radar',
  FB: 'flight bag / cabin',
};

export function labelName(label: string): string | null {
  if (!label || label.length < 2) return null;
  const key = label.slice(0, 2);
  if (ACARS_LABELS[key]) return ACARS_LABELS[key];
  if (key[0] === '8' && ((key[1] >= '0' && key[1] <= '9') || key[1] === '`')) {
    return 'Crew-addressed downlink';
  }
  return null;
}

export function airlineName(flight: string): string | null {
  if (!flight || flight.length < 3) return null;
  if (flight[2] < '0' || flight[2] > '9') return null;
  return ACARS_AIRLINES[flight.slice(0, 2)] ?? null;
}

export interface AcarsMessageInput {
  mode: string;
  tail: string;
  flight: string;
  label: string;
  block_id: string;
  ack: number;
  has_text: boolean;
  text: string;
}

export interface AcarsInterpretation {
  recognised: boolean;
  decoded: boolean;
  headline: string;
  summary: string;
  lines: string[];
}

function crc16Arinc(bytes: number[]): number {
  let crc = 0xffff;
  for (const b of bytes) {
    crc ^= (b & 0xff) << 8;
    for (let k = 0; k < 8; k++) {
      crc = (crc & 0x8000) !== 0 ? ((crc << 1) ^ 0x1021) & 0xffff : (crc << 1) & 0xffff;
    }
  }
  return (crc ^ 0xffff) & 0xffff;
}

function isDigit(ch: string | undefined): boolean {
  return Boolean(ch && ch >= '0' && ch <= '9');
}

function isUpper(ch: string | undefined): boolean {
  return Boolean(ch && ch >= 'A' && ch <= 'Z');
}

function isHex(ch: string | undefined): boolean {
  return Boolean(ch && ((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F')));
}

function validHms(s: string): boolean {
  if (!/^\d{6}$/.test(s)) return false;
  const hh = Number(s.slice(0, 2));
  const mm = Number(s.slice(2, 4));
  const ss = Number(s.slice(4, 6));
  return hh < 24 && mm < 60 && ss < 60;
}

function validHhmm(s: string): boolean {
  if (!/^\d{4}$/.test(s)) return false;
  return Number(s.slice(0, 2)) < 24 && Number(s.slice(2, 4)) < 60;
}

function fmtHms(s: string): string {
  return `${s.slice(0, 2)}:${s.slice(2, 4)}:${s.slice(4, 6)}Z`;
}

function fmtCoord(hemi: string, milliDeg: number): string {
  const deg = Math.floor(milliDeg / 1000);
  const frac = String(milliDeg % 1000).padStart(3, '0');
  return `${deg}.${frac}${hemi}`;
}

interface ParsedHeader {
  ok: boolean;
  msn: string;
  flight: string;
  airline: string | null;
}

function parseHeader(m: AcarsMessageInput, text: string): ParsedHeader {
  if (text.length < 10) return { ok: false, msn: '', flight: '', airline: null };
  const msn = text.slice(0, 4);
  if (!/^[A-Z0-9]{4}$/.test(msn)) return { ok: false, msn: '', flight: '', airline: null };
  const flightRaw = text.slice(4, 10).trim();
  const flight = flightRaw || m.flight;
  if (!flight || flight.length < 3 || !/^[A-Z0-9]+$/.test(flight)) {
    return { ok: false, msn: '', flight: '', airline: null };
  }
  return { ok: true, msn, flight, airline: airlineName(flight) };
}

function headerLine(h: ParsedHeader): string | null {
  if (!h.ok) return null;
  return h.airline
    ? `Flight ${h.flight} (${h.airline})   Message ${h.msn}`
    : `Flight ${h.flight}   Message ${h.msn}`;
}

function interpretFmcPosition(body: string, h: ParsedHeader): AcarsInterpretation | null {
  // Matches POS[NS]ddmmm[EW]dddmmm,waypoint,hhmmss,fl,... (ARINC 620 / FMC POS)
  const match = body.match(
    /^POS([NS])(\d{5})([EW])(\d{6}),([^,]*),(\d{6}),(\d{2,3})/,
  );
  if (!match) return null;
  const [, ns, latRaw, ew, lonRaw, wp, hms, flRaw] = match;
  const latDeg = Number(latRaw.slice(0, 2));
  const latMinTenth = Number(latRaw.slice(2, 5));
  const lonDeg = Number(lonRaw.slice(0, 3));
  const lonMinTenth = Number(lonRaw.slice(3, 6));
  if (latDeg > 90 || lonDeg > 180 || latMinTenth >= 600 || lonMinTenth >= 600 || !validHms(hms)) {
    return null;
  }
  const latMilli = latDeg * 1000 + Math.round((latMinTenth * 1000) / 600);
  const lonMilli = lonDeg * 1000 + Math.round((lonMinTenth * 1000) / 600);
  const latStr = fmtCoord(ns, latMilli);
  const lonStr = fmtCoord(ew, lonMilli);
  const when = fmtHms(hms);
  const fl = Number(flRaw);
  const altFt = fl * 100;
  const lines: string[] = [];
  const hl = headerLine(h);
  if (hl) lines.push(hl);
  lines.push(`Position ${latStr} ${lonStr}   Reported ${when}`);
  lines.push(
    `Flight level FL${String(fl).padStart(3, '0')} (${altFt.toLocaleString('en-US')} ft)${wp ? `   Waypoint ${wp}` : ''}`,
  );
  return {
    recognised: true,
    decoded: true,
    headline: 'FMC POSITION REPORT',
    summary: `Pos ${latStr} ${lonStr} FL${String(fl).padStart(3, '0')}`,
    lines: lines.slice(0, 4),
  };
}

function interpretSquitter(text: string): AcarsInterpretation | null {
  // Ground station squitter e.g. "02XSEAKS136975V4745N12231W" or "02XPDXKP131550A"
  if (text.length < 7) return null;
  const ver = text.slice(0, 2);
  const net = text[2];
  const iata = text.slice(3, 6);
  if (!/^\d{2}$/.test(ver) || !isUpper(net) || !/^[A-Z0-9]{3}$/.test(iata)) return null;
  const freqMatch = text.match(/(1\d{5})([AV])/);
  const lines: string[] = [];
  lines.push(`Ground station ${iata}   Network code ${net}   Version ${ver}`);
  let freqSummary = '';
  if (freqMatch) {
    const hz = Number(freqMatch[1]) * 1000;
    const modeLabel = freqMatch[2] === 'V' ? 'VDL Mode 2' : 'ACARS';
    lines.push(`Advertised channel ${fmtMhz(hz)} MHz (${modeLabel})`);
    freqSummary = ` ${fmtMhz(hz)} MHz`;
  }
  const coordMatch = text.match(/(\d{4})([NS])(\d{5})([EW])/);
  if (coordMatch) {
    const latDeg = Number(coordMatch[1].slice(0, 2));
    const latMin = Number(coordMatch[1].slice(2, 4));
    const lonDeg = Number(coordMatch[3].slice(0, 3));
    const lonMin = Number(coordMatch[3].slice(3, 5));
    if (latDeg <= 90 && lonDeg <= 180 && latMin < 60 && lonMin < 60) {
      const latStr = fmtCoord(coordMatch[2], latDeg * 1000 + Math.round((latMin * 1000) / 60));
      const lonStr = fmtCoord(coordMatch[4], lonDeg * 1000 + Math.round((lonMin * 1000) / 60));
      lines.push(`Station site ${latStr} ${lonStr}`);
    }
  }
  return {
    recognised: true,
    decoded: true,
    headline: 'GROUND STATION SQUITTER',
    summary: `Station ${iata} squitter${freqSummary}`,
    lines: lines.slice(0, 4),
  };
}

function interpretAutotune(text: string): AcarsInterpretation | null {
  const m = text.trim().match(/^(\d{3})(\d{3})/);
  if (!m) return null;
  const hz = Number(m[1]) * 1_000_000 + Number(m[2]) * 1000;
  if (hz < ACARS_MIN_HZ || hz > ACARS_MAX_HZ) return null;
  return {
    recognised: true,
    decoded: true,
    headline: 'FREQUENCY AUTOTUNE COMMAND',
    summary: `Tune to ${fmtMhz(hz)} MHz`,
    lines: [
      `Ground station instructs aircraft radio to switch to ${fmtMhz(hz)} MHz.`,
      isVdl2Channel(hz) ? 'Target lies in the VDL Mode 2 sub-band.' : 'Target lies in the VHF ACARS band.',
    ],
  };
}

function interpretArinc622(body: string, h: ParsedHeader): AcarsInterpretation | null {
  // "/BA USADCXA.AT1.N926WN6082D826032E1F"
  if (body.length < 24 || body[0] !== '/' || body[3] !== ' ') return null;
  const dir = body[1];
  const ga = body.slice(4, 11);
  if (body[11] !== '.' || body[15] !== '.') return null;
  if (!/^[A-Z0-9]{7}$/.test(ga)) return null;
  const imi = body.slice(12, 15);
  if (!/^[A-Z]{2}[A-Z0-9]$/.test(imi)) return null;
  const crcHex = body.slice(-4);
  if (!/^[0-9A-F]{4}$/.test(crcHex)) return null;
  const want = parseInt(crcHex, 16);
  const rest = body.slice(16, -4);
  for (let regLen = 4; regLen <= 9 && regLen < rest.length; regLen++) {
    const regRaw = rest.slice(0, regLen);
    const dataHex = rest.slice(regLen);
    if (dataHex.length === 0 || dataHex.length > 64 || !/^[0-9A-F]+$/.test(dataHex)) continue;
    const bytes: number[] = [];
    for (const ch of `${imi}.${regRaw}`) bytes.push(ch.charCodeAt(0));
    for (let i = 0; i < dataHex.length; i += 2) {
      const hi = parseInt(dataHex[i], 16);
      const lo = i + 1 < dataHex.length ? parseInt(dataHex[i + 1], 16) : 0;
      bytes.push((hi << 4) | lo);
    }
    if (crc16Arinc(bytes) !== want) continue;
    const reg = regRaw.replace(/^\.+/, '') || regRaw;
    let appName = imi;
    if (imi.startsWith('AT')) appName = 'ATC data';
    else if (imi.startsWith('CR')) appName = 'ATC connect request';
    else if (imi.startsWith('CC')) appName = 'ATC connect confirm';
    else if (imi.startsWith('DR')) appName = 'ATC disconnect';
    else if (imi === 'ADS') appName = 'surveillance report (ADS)';
    else if (imi === 'AFN') appName = 'logon (AFN)';
    else if (imi === 'DIS') appName = 'disconnect';
    const dataBytes = Math.ceil(dataHex.length / 2);
    const dirLabel = dir === 'B' ? 'Downlink' : dir === 'A' ? 'Uplink' : 'Message';
    const lines: string[] = [];
    const hl = headerLine(h);
    if (hl) lines.push(hl);
    lines.push(`${dirLabel}   Ground address ${ga}   ${appName}`);
    lines.push(`Aircraft ${reg}   ${dataBytes} data byte${dataBytes === 1 ? '' : 's'}   checksum OK`);
    lines.push(`Content as received: ${dataHex} (needs the ATC message table)`);
    return {
      recognised: true,
      decoded: true,
      headline: 'ATC DATA LINK MESSAGE (ARINC 622)',
      summary: `ATC ${imi} ${dir === 'B' ? 'down' : dir === 'A' ? 'up' : ''} ${reg}`.trim(),
      lines: lines.slice(0, 4),
    };
  }
  return null;
}

function interpretAtisRequest(text: string, h: ParsedHeader): AcarsInterpretation | null {
  // "/KSEA.TI2/024KSEAA3BC3" after 10-char header
  const m = text.slice(10).match(/^\/([A-Z0-9]{4,7})\.(TI\d\/)(\d{3})([A-Z]{4})([ADCET])([0-9A-F]{4})$/);
  if (!m) return null;
  const [, station, tiPrefix, width, airport, kind, crcHex] = m;
  const payload = `${tiPrefix}${width}${airport}${kind}`;
  const bytes = Array.from(payload, (c) => c.charCodeAt(0));
  if (crc16Arinc(bytes) !== parseInt(crcHex, 16)) return null;
  const kindMap: Record<string, string> = {
    A: 'arrival ATIS',
    D: 'departure ATIS',
    C: 'arrival ATIS, automatic updates',
    E: 'en-route weather broadcast',
    T: 'stop automatic updates',
  };
  const lines: string[] = [];
  const hl = headerLine(h);
  if (hl) lines.push(hl);
  lines.push(`Aircraft asks station ${station} for ${airport} ${kindMap[kind]}`);
  lines.push(`Display width ${width} characters   checksum OK`);
  return {
    recognised: true,
    decoded: true,
    headline: 'AIRPORT WEATHER (ATIS) REQUEST',
    summary: `ATIS request ${airport}`,
    lines: lines.slice(0, 4),
  };
}

function interpretInrange(text: string, h: ParsedHeader): AcarsInterpretation | null {
  const idx = text.indexOf('INRANG ', 10);
  if (idx < 0 || idx > 30) return null;
  const tokens = text.slice(idx + 7).trim().split(/\s+/);
  if (tokens.length < 5) return null;
  const [fltDay, route, tailTok, etaTag, etaTime] = tokens;
  if (!/^\d{4}\/\d{2}$/.test(fltDay)) return null;
  const day = Number(fltDay.slice(5, 7));
  if (day < 1 || day > 31) return null;
  if (!/^[A-Z]{4}\/[A-Z]{4}$/.test(route)) return null;
  if (etaTag !== '/ETA' || !validHhmm(etaTime.slice(0, 4))) return null;
  const tail = tailTok.replace(/^\.+/, '');
  const lines: string[] = [];
  const hl = headerLine(h);
  if (hl) lines.push(hl);
  lines.push(`Day ${fltDay.slice(5, 7)}   Route ${route.slice(0, 4)} to ${route.slice(5, 9)}`);
  lines.push(`Aircraft ${tail}   Expected arrival ${etaTime.slice(0, 2)}:${etaTime.slice(2, 4)}Z`);
  return {
    recognised: true,
    decoded: true,
    headline: 'IN-RANGE REPORT',
    summary: `In range ${route.slice(0, 4)} to ${route.slice(5, 9)} ETA ${etaTime.slice(0, 2)}:${etaTime.slice(2, 4)}Z`,
    lines: lines.slice(0, 4),
  };
}

function interpretLabel10Ldr(text: string, h: ParsedHeader): AcarsInterpretation | null {
  if (!text.slice(10).startsWith('LDR')) return null;
  const fields = text.slice(10).split(',');
  if (fields.length < 11) return null;
  const latM = fields[5].trim().match(/^([NS])\s*(\d{1,2})\.(\d{3})$/);
  const lonM = fields[6].trim().match(/^([EW])\s*(\d{1,3})\.(\d{3})$/);
  if (!latM || !lonM) return null;
  const latStr = `${Number(latM[2])}.${latM[3]}${latM[1]}`;
  const lonStr = `${Number(lonM[2])}.${lonM[3]}${lonM[1]}`;
  const alt = /^\d{4,5}$/.test(fields[7].trim()) ? fields[7].trim() : null;
  const airports = /^[A-Z]{4}$/.test(fields[9]) && /^[A-Z]{4}$/.test(fields[10]);
  const lines: string[] = [];
  const hl = headerLine(h);
  if (hl) lines.push(hl);
  lines.push(`Position ${latStr} ${lonStr}${alt ? `   Altitude ${alt} ft (probable)` : ''}`);
  if (airports) lines.push(`Airports listed: ${fields[9]} and ${fields[10]}`);
  return {
    recognised: true,
    decoded: true,
    headline: 'POSITION REPORT',
    summary: `Position ${latStr} ${lonStr}`,
    lines: lines.slice(0, 4),
  };
}

function interpretCf(body: string, h: ParsedHeader): AcarsInterpretation | null {
  if (!body.startsWith('FDE') || !validHms(body.slice(3, 9))) return null;
  const when = fmtHms(body.slice(3, 9));
  const tokens = body.slice(9).trim().split(/\s+/);
  if (tokens.length < 4) return null;
  const tag = tokens[0];
  const entries: Array<{ hh: string; code: string }> = [];
  for (let i = 1; i + 2 < tokens.length; i += 3) {
    if (!/^\d{11}$/.test(tokens[i]) || !validHms(tokens[i].slice(0, 6))) return null;
    if (!/^\d{1,6}$/.test(tokens[i + 1]) || !/^\d{1,6}$/.test(tokens[i + 2])) return null;
    const t6 = tokens[i].slice(0, 6);
    entries.push({
      hh: `${t6.slice(0, 2)}:${t6.slice(2, 4)}:${t6.slice(4, 6)}`,
      code: tokens[i].slice(6, 11),
    });
  }
  if (entries.length === 0) return null;
  const lines: string[] = [];
  const hl = headerLine(h);
  if (hl) lines.push(hl);
  lines.push(
    `Report ${when}, tag ${tag}: ${entries.length} entr${entries.length === 1 ? 'y' : 'ies'}. Codes as received.`,
  );
  lines.push(entries.slice(0, 4).map((e) => `${e.hh} ${e.code}`).join('  '));
  return {
    recognised: true,
    decoded: true,
    headline: 'FLIGHT DECK EFFECTS (FAULT DISPLAY)',
    summary: `Fault display events (${entries.length}) ${when}`,
    lines: lines.slice(0, 4),
  };
}

// Mirrors apps/orcsdr-tab5/ui/acars_interpret.cpp:1333 interpret()
export function interpretAcarsMessage(m: AcarsMessageInput): AcarsInterpretation {
  const text = m.has_text ? m.text : '';
  const l = (m.label ?? '').slice(0, 2);

  // VDL2 non-ACARS AVLC frame (acars_receiver.cpp:123-145, acars_interpret.cpp:1339-1347)
  if (l === 'AV' && m.mode === '2') {
    return {
      recognised: true,
      decoded: false,
      headline: 'VDL2 DATA FRAME',
      summary: `VDL2 data frame ${m.tail || 'UNKNOWN'}`,
      lines: [
        `Verified link-layer frame from address ${m.tail || 'UNKNOWN'}.`,
        'ATN, CPDLC and ADS-C content is not decoded; the raw bytes are shown as hex.',
      ],
    };
  }

  if (l === '_?') {
    const isNak = m.ack === 0x15;
    const lines = [
      isNak
        ? 'Negative acknowledgement (NAK) — ground/aircraft requested block retransmission.'
        : 'Positive acknowledgement with no application text.',
    ];
    if (text.trim()) {
      lines.push(`Payload: ${sanitizePreview(text, 48)}`);
    }
    return {
      recognised: true,
      decoded: true,
      headline: isNak ? 'NEGATIVE ACKNOWLEDGEMENT' : 'GENERAL ACKNOWLEDGEMENT',
      summary: isNak ? 'NAK acknowledgement' : 'General acknowledgement',
      lines,
    };
  }

  if (l === '_d') {
    return {
      recognised: true,
      decoded: true,
      headline: 'LINK PING',
      summary: 'Link ping',
      lines: ['Demand-mode ping used to keep or test the radio link.'],
    };
  }

  if (l === ':;') {
    const res = interpretAutotune(text);
    if (res) return res;
  }

  if (l === 'SQ') {
    const res = interpretSquitter(text);
    if (res) return res;
  }

  if (l === 'Q0') {
    const h = parseHeader(m, text);
    const lines = ['Routine radio link test between aircraft and ground.'];
    if (h.ok) lines.push(`Message ${h.msn}   Flight ${h.flight}`);
    return {
      recognised: true,
      decoded: h.ok,
      headline: 'LINK TEST',
      summary: h.ok ? `Link test ${h.flight}` : 'Link test',
      lines,
    };
  }

  if (l === 'H1') {
    const h = parseHeader(m, text);
    if (h.ok && text[10] === '#' && text.length >= 13) {
      const sub = text.slice(11, 13);
      const unit = H1_SUBLABELS[sub] ?? null;
      const bodyStart = text[13] === 'B' ? 14 : 13;
      const body = text.slice(bodyStart);

      if (body.startsWith('/')) {
        const a622 = interpretArinc622(body, h);
        if (a622) return a622;
      }
      if (sub === 'M1' || sub === 'M2' || sub === 'M3' || sub === 'MD') {
        const fmc = interpretFmcPosition(body, h);
        if (fmc) return fmc;
      }
      if (sub === 'CF') {
        const cf = interpretCf(body, h);
        if (cf) return cf;
      }

      const headline = unit ? `MESSAGE FOR/FROM ${unit.toUpperCase()}` : `H1 MESSAGE, SUB-LABEL ${sub}`;
      const lines: string[] = [];
      const hl = headerLine(h);
      if (hl) lines.push(hl);
      lines.push(`Layout of this ${unit ?? 'sub-label'} message is not decoded; raw text is shown above.`);
      return {
        recognised: true,
        decoded: false,
        headline,
        summary: `${unit ?? 'H1'} ${h.flight}`,
        lines,
      };
    }
  }

  if (l === '28' || l === '80') {
    const h = parseHeader(m, text);
    if (h.ok) {
      const res = interpretInrange(text, h);
      if (res) return res;
    }
  }

  if (l === '10') {
    const h = parseHeader(m, text);
    if (h.ok) {
      const res = interpretLabel10Ldr(text, h);
      if (res) return res;
    }
  }

  if (l === 'B9') {
    const h = parseHeader(m, text);
    if (h.ok) {
      const res = interpretAtisRequest(text, h);
      if (res) return res;
    }
  }

  // Fallback: known label name only (decoded=false), or unknown label (recognised=false)
  const known = labelName(l);
  if (known) {
    const h = parseHeader(m, text);
    const lines: string[] = [];
    const hl = headerLine(h);
    if (hl) lines.push(hl);
    lines.push(`Label ${l}. The text layout is not decoded; raw text is shown above.`);
    return {
      recognised: true,
      decoded: false,
      headline: known.toUpperCase(),
      summary: known,
      lines,
    };
  }

  return {
    recognised: false,
    decoded: false,
    headline: 'NOT SUPPLIED',
    summary: '',
    lines: [
      'This label or text layout is not understood yet, so the text above is shown exactly as received.',
    ],
  };
}

export interface AcarsFilterCriteria {
  tail?: string;
  label?: string;
  flight?: string;
  frequency?: string;
  search?: string;
  repairedOnly?: boolean;
}

export interface AcarsFilterableRecord {
  tail: string;
  flight: string;
  label: string;
  frequency_hz: number;
  corrections: number;
  preview: string;
  text: string;
  summary: string;
}

export function filterAcarsMessages<T extends AcarsFilterableRecord>(
  records: T[],
  criteria: AcarsFilterCriteria,
): T[] {
  const tailQ = (criteria.tail ?? '').trim().toUpperCase();
  const labelQ = (criteria.label ?? '').trim().toUpperCase();
  const flightQ = (criteria.flight ?? '').trim().toUpperCase();
  const freqQ = (criteria.frequency ?? '').trim();
  const searchQ = (criteria.search ?? '').trim().toUpperCase();
  const repairedOnly = Boolean(criteria.repairedOnly);

  return records.filter((rec) => {
    if (repairedOnly && rec.corrections <= 0) return false;
    if (tailQ && rec.tail.toUpperCase() !== tailQ) return false;
    if (labelQ && rec.label.toUpperCase() !== labelQ) return false;
    if (flightQ && !rec.flight.toUpperCase().includes(flightQ)) return false;
    if (freqQ) {
      const mhz = fmtMhz(rec.frequency_hz);
      if (!mhz.includes(freqQ) && String(rec.frequency_hz) !== freqQ) return false;
    }
    if (searchQ) {
      const hay = `${rec.tail} ${rec.flight} ${rec.label} ${rec.preview} ${rec.text} ${rec.summary}`.toUpperCase();
      if (!hay.includes(searchQ)) return false;
    }
    return true;
  });
}

// Re-export crc16Arinc for unit tests verifying ARINC 622 / 623 test vectors.
export { crc16Arinc };
