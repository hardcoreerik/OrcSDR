// Pure LoRa / Meshtastic LongFast radio math, formatting, waterfall palettes, and CSV export.
// Directly ported from:
//   - apps/orcsdr-tab5/ui/lora_channel_control.cpp (24 regions, LongFast djb2 slot math)
//   - apps/orcsdr-tab5/ui/waterfall_style.cpp (7 exact palettes + 3 scroll speeds)
//   - apps/orcsdr-tab5/ui/lora_dashboard.cpp (supported ports, timestamps, packet detail strings)
//   - apps/orcsdr-tab5/ui/lora_packet_log.cpp (18-column CSV + formula neutralization)

import type { LoraEvent } from '../types/orcsdr';

export interface LoraRegionPlan {
  code: string;
  startHz: number;
  endHz: number;
}

export const LORA_LONGFAST_BW_HZ = 250000;
export const LORA_DEFAULT_WATERFALL_PALETTE = 6; // TURBO (waterfall_style.cpp:96)

export const LORA_REGIONS: LoraRegionPlan[] = [
  { code: 'US', startHz: 902000000, endHz: 928000000 },
  { code: 'EU_433', startHz: 433000000, endHz: 434000000 },
  { code: 'EU_868', startHz: 869400000, endHz: 869650000 },
  { code: 'CN', startHz: 470000000, endHz: 510000000 },
  { code: 'JP', startHz: 920500000, endHz: 923500000 },
  { code: 'ANZ', startHz: 915000000, endHz: 928000000 },
  { code: 'ANZ_433', startHz: 433050000, endHz: 434790000 },
  { code: 'RU', startHz: 868700000, endHz: 869200000 },
  { code: 'KR', startHz: 920000000, endHz: 923000000 },
  { code: 'TW', startHz: 920000000, endHz: 925000000 },
  { code: 'IN', startHz: 865000000, endHz: 867000000 },
  { code: 'NZ_865', startHz: 864000000, endHz: 868000000 },
  { code: 'TH', startHz: 920000000, endHz: 925000000 },
  { code: 'UA_433', startHz: 433000000, endHz: 434700000 },
  { code: 'MY_433', startHz: 433000000, endHz: 435000000 },
  { code: 'MY_919', startHz: 919000000, endHz: 924000000 },
  { code: 'SG_923', startHz: 917000000, endHz: 925000000 },
  { code: 'PH_433', startHz: 433000000, endHz: 434700000 },
  { code: 'PH_868', startHz: 868000000, endHz: 869400000 },
  { code: 'PH_915', startHz: 915000000, endHz: 918000000 },
  { code: 'KZ_433', startHz: 433075000, endHz: 434775000 },
  { code: 'KZ_863', startHz: 863000000, endHz: 868000000 },
  { code: 'NP_865', startHz: 865000000, endHz: 868000000 },
  { code: 'BR_902', startHz: 902000000, endHz: 907500000 },
];

function computeLongFastHash(): number {
  let hash = 5381 >>> 0;
  const s = 'LongFast';
  for (let i = 0; i < s.length; i++) {
    hash = (Math.imul(hash, 33) + s.charCodeAt(i)) >>> 0;
  }
  return hash >>> 0;
}

const LONGFAST_HASH = computeLongFastHash();

export function findLoraRegionIndex(code: string): number {
  return LORA_REGIONS.findIndex((r) => r.code === code);
}

export function loraSlotCount(regionIndex: number): number {
  const plan = LORA_REGIONS[Math.max(0, Math.min(regionIndex, LORA_REGIONS.length - 1))];
  return Math.floor((plan.endHz - plan.startHz) / LORA_LONGFAST_BW_HZ);
}

export function loraDefaultSlot(regionIndex: number): number {
  const count = loraSlotCount(regionIndex);
  return count === 0 ? 0 : (LONGFAST_HASH % count) + 1;
}

export function loraFrequencyHz(regionIndex: number, slot: number): number {
  const plan = LORA_REGIONS[Math.max(0, Math.min(regionIndex, LORA_REGIONS.length - 1))];
  const count = loraSlotCount(regionIndex);
  const clamped = Math.max(1, Math.min(slot, count));
  return plan.startHz + Math.floor(LORA_LONGFAST_BW_HZ / 2) + (clamped - 1) * LORA_LONGFAST_BW_HZ;
}

export function loraSlotForFrequency(regionIndex: number, freqHz: number): number {
  const first = loraFrequencyHz(regionIndex, 1);
  if (freqHz < first) return 0;
  const offset = freqHz - first;
  if (offset % LORA_LONGFAST_BW_HZ !== 0) return 0;
  const slot = Math.floor(offset / LORA_LONGFAST_BW_HZ) + 1;
  return slot <= loraSlotCount(regionIndex) ? slot : 0;
}

// ---- Waterfall Style (apps/orcsdr-tab5/ui/waterfall_style.cpp) ----

export const WATERFALL_PALETTE_NAMES = [
  'CLASSIC',
  'FM',
  'FIRE',
  'ICE',
  'PLASMA',
  'GRAY',
  'TURBO',
] as const;

export const WATERFALL_SPEED_NAMES = ['NORMAL', 'FAST', 'FASTER'] as const;

interface RgbStop {
  at: number;
  r: number;
  g: number;
  b: number;
}

const STOP_FIRE: RgbStop[] = [
  { at: 0.0, r: 0, g: 0, b: 0 },
  { at: 0.3, r: 120, g: 0, b: 0 },
  { at: 0.6, r: 255, g: 90, b: 0 },
  { at: 0.85, r: 255, g: 220, b: 0 },
  { at: 1.0, r: 255, g: 255, b: 255 },
];

const STOP_ICE: RgbStop[] = [
  { at: 0.0, r: 0, g: 0, b: 20 },
  { at: 0.4, r: 0, g: 60, b: 200 },
  { at: 0.75, r: 0, g: 200, b: 255 },
  { at: 1.0, r: 255, g: 255, b: 255 },
];

const STOP_PLASMA: RgbStop[] = [
  { at: 0.0, r: 20, g: 0, b: 70 },
  { at: 0.35, r: 120, g: 0, b: 160 },
  { at: 0.65, r: 230, g: 60, b: 90 },
  { at: 0.85, r: 255, g: 170, b: 0 },
  { at: 1.0, r: 255, g: 250, b: 140 },
];

const STOP_GRAY: RgbStop[] = [
  { at: 0.0, r: 0, g: 0, b: 0 },
  { at: 1.0, r: 255, g: 255, b: 255 },
];

// Exact LoRa TURBO ramp from waterfall_style.cpp:51-52
const STOP_TURBO: RgbStop[] = [
  { at: 0.0, r: 0, g: 0, b: 20 },
  { at: 0.2, r: 0, g: 0, b: 100 },
  { at: 0.5, r: 0, g: 180, b: 255 },
  { at: 0.75, r: 255, g: 255, b: 0 },
  { at: 0.9, r: 255, g: 0, b: 0 },
  { at: 1.0, r: 255, g: 255, b: 255 },
];

function evalStops(stops: RgbStop[], v: number): [number, number, number] {
  let i = 1;
  while (i + 1 < stops.length && v > stops[i].at) i++;
  const a = stops[i - 1];
  const b = stops[i];
  const t = Math.max(0, Math.min(1, (v - a.at) / (b.at - a.at)));
  return [
    Math.round(a.r + (b.r - a.r) * t),
    Math.round(a.g + (b.g - a.g) * t),
    Math.round(a.b + (b.b - a.b) * t),
  ];
}

export function waterfallColorRgb(paletteIndex: number, level: number): [number, number, number] {
  const v = Math.max(0, Math.min(1, level));
  switch (paletteIndex) {
    case 1: {
      // FM palette (waterfall_style.cpp:79-84)
      const r = v < 0.5 ? 0 : Math.min(255, Math.round((v - 0.5) * 510));
      const g = v < 0.25 ? 0 : Math.min(255, Math.round((v - 0.25) * 510));
      const b = v < 0.65 ? Math.min(255, Math.round((0.65 - v) * 390)) : 0;
      return [r, g, b];
    }
    case 2:
      return evalStops(STOP_FIRE, v);
    case 3:
      return evalStops(STOP_ICE, v);
    case 4:
      return evalStops(STOP_PLASMA, v);
    case 5:
      return evalStops(STOP_GRAY, v);
    case 6:
      return evalStops(STOP_TURBO, v);
    default: {
      // CLASSIC palette (waterfall_style.cpp:71-76)
      const r = v > 0.62 ? Math.min(255, Math.round((v - 0.62) * 670)) : 0;
      const g = v > 0.25 ? Math.min(255, Math.round((v - 0.25) * 520)) : 0;
      const b = Math.round(35 + (1 - v) * 150);
      return [r, g, b];
    }
  }
}

// ---- Formatting & Meshtastic Port Helpers (lora_dashboard.cpp) ----

// Mirrors apps/orcsdr-tab5/ui/lora_dashboard.cpp:94-97
export function isSupportedMeshtasticPort(port: number): boolean {
  return port === 1 || port === 3 || port === 4 || port === 5 || port === 7 || port === 67;
}

export function meshtasticPortLabel(port: number): string {
  switch (port) {
    case 0:
      return 'ENCRYPTED';
    case 1:
      return 'TEXT';
    case 3:
      return 'POSITION';
    case 4:
      return 'NODEINFO';
    case 5:
      return 'ROUTING';
    case 7:
      return 'TEXT_COMP';
    case 67:
      return 'TELEMETRY';
    default:
      return `PORT ${port}`;
  }
}

export function formatNodeId(id: number): string {
  return `!${(id >>> 0).toString(16).padStart(8, '0')}`;
}

export function formatLoraMhz(hz: number): string {
  return `${(hz / 1_000_000).toFixed(3)} MHz`;
}

export function formatLoraCoord(value: number): string {
  return value.toFixed(5);
}

export function formatLoraAge(lastSeenMs: number, uptimeMs: number, fromHistory: boolean): string {
  if (fromHistory || lastSeenMs <= 0) return 'SAVED';
  const ageSec = Math.max(0, Math.floor((uptimeMs - lastSeenMs) / 1000));
  if (ageSec < 60) return `${ageSec}s`;
  const min = Math.floor(ageSec / 60);
  if (min < 60) return `${min}m`;
  return `${Math.floor(min / 60)}h`;
}

// Mirrors apps/orcsdr-tab5/ui/lora_dashboard.cpp:102-117
export function formatLoraEventTime(
  ev: LoraEvent,
  uptimeMs: number,
  includeAge: boolean,
): string {
  let timePart = 'TIME NOT SET';
  if (ev.received_utc > 0) {
    const d = new Date(ev.received_utc * 1000);
    const hh = String(d.getUTCHours()).padStart(2, '0');
    const mm = String(d.getUTCMinutes()).padStart(2, '0');
    const ss = String(d.getUTCSeconds()).padStart(2, '0');
    timePart = `${hh}:${mm}:${ss}Z`;
  }
  if (!includeAge) return timePart;
  const ageSec = Math.max(0, Math.floor((uptimeMs - ev.received_ms) / 1000));
  return `${timePart} | ${ageSec}s`;
}

// Mirrors apps/orcsdr-tab5/ui/lora_dashboard.cpp:524-527
export function formatLoraPacketDetails(ev: LoraEvent): string {
  const dest =
    ev.destination_id === 0xffffffff
      ? '!FFFFFFFF'
      : `!${(ev.destination_id >>> 0).toString(16).toUpperCase().padStart(8, '0')}`;
  const pid = (ev.packet_id >>> 0).toString(16).toUpperCase().padStart(8, '0');
  return `TO ${dest}  ID ${pid}  PORT ${ev.port}  RSSI ${ev.signal_dbfs.toFixed(1)}  SNR ${ev.snr_db.toFixed(1)}`;
}

// Exact client-side fallback for CSV export matching lora_packet_log.cpp:11 & 67-113
function escapeCsvCell(value: string): string {
  const safe = value.length > 0 && '=+-@\t\r'.includes(value[0]) ? `'${value}` : value;
  return `"${safe.replace(/"/g, '""')}"`;
}

export function buildLoraCsv(events: LoraEvent[]): string {
  const header =
    'uptime_ms,wallclock_valid,wallclock_source,received_utc,frequency_hz,from,to,packet_id,port,snr_tenths,signal_tenths,latitude_e7,longitude_e7,text,short_name,long_name,encrypted,from_host\n';
  const rows = events.map((ev) => {
    const dest =
      ev.destination_id === 0xffffffff ? 'broadcast' : formatNodeId(ev.destination_id);
    const from = formatNodeId(ev.sender_id);
    const pid = (ev.packet_id >>> 0).toString(16).padStart(8, '0');
    const wallValid = ev.received_utc > 0 ? 1 : 0;
    const wallSource = ev.received_utc > 0 ? 'rtc' : 'none';
    return (
      `${Math.round(ev.received_ms)},${wallValid},${wallSource},${Math.round(ev.received_utc)},` +
      `${Math.round(ev.frequency_hz)},${from},${dest},${pid},${ev.port},` +
      `${Math.round(ev.snr_db * 10)},${Math.round(ev.signal_dbfs * 10)},` +
      `${Math.round(ev.latitude_e7)},${Math.round(ev.longitude_e7)},` +
      `${escapeCsvCell(ev.text)},${escapeCsvCell(ev.short_name)},${escapeCsvCell(ev.long_name)},` +
      `${ev.encrypted ? 1 : 0},${ev.from_host ? 1 : 0}`
    );
  });
  return header + rows.join('\n') + (rows.length > 0 ? '\n' : '');
}

export function downloadLoraCsv(csvContent: string, filename = 'orcsdr_lora_log.csv'): void {
  const blob = new Blob([csvContent], { type: 'text/csv;charset=utf-8' });
  const url = URL.createObjectURL(blob);
  const link = document.createElement('a');
  link.href = url;
  link.download = filename;
  document.body.appendChild(link);
  link.click();
  document.body.removeChild(link);
  URL.revokeObjectURL(url);
}
