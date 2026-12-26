import fs from 'node:fs/promises';
import path from 'node:path';

export type Ft8DigitalMode =
  | 'ft8'
  | 'ft4'
  | 'js8_normal'
  | 'js8_fast'
  | 'js8_40'
  | 'js8_slow'
  | 'js8_60_experimental';

export type Ft8DecoderState =
  | 'unbound'
  | 'armed'
  | 'listening'
  | 'decoding'
  | 'ready'
  | 'error'
  | 'no_memory';

export type Ft8ClockSyncLevel =
  | 'unsynced'
  | 'syncing'
  | 'synced'
  | 'stale'
  | 'failed'
  | 'no_wifi'
  | 'signal';

export type Ft8DecodeKind = 'cq' | 'qso' | 'free_text' | 'unknown';
export type Ft8HunterMode = 'fast' | 'decode';
export type Ft8HunterPhase =
  | 'idle'
  | 'tuning'
  | 'waiting_slot'
  | 'observing'
  | 'decoding'
  | 'complete'
  | 'stopped'
  | 'error';
export type Ft8HunterEvidence = 'quiet' | 'energy' | 'signature' | 'decoded';

const FLAG_SNR_UNAVAILABLE = 1 << 3;
const FLAG_NEW_STATION = 1 << 4;
const FLAG_HEARD_BEFORE = 1 << 5;
const FLAG_WORKED = 1 << 6;

// Matches main.cpp:12820 -> decoder_cap_ft8 | decoder_cap_ft4 | decoder_cap_js8_normal
const DECODER_CAPS_ACTIVE = (1 << 0) | (1 << 1) | (1 << 5);

const GAIN_STEPS = [
  0, 9, 14, 27, 37, 77, 87, 125, 144, 157, 166, 197, 207, 229, 254, 280,
  297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496,
];

interface BandDef {
  label: string;
  ft8: number;
  ft4: number;
  js8: number;
  common: boolean;
  activity: 'high' | 'medium' | 'low' | 'quiet';
}

const BANDS: BandDef[] = [
  { label: '160m', ft8: 1840000, ft4: 1840000, js8: 1842000, common: true, activity: 'quiet' },
  { label: '80m', ft8: 3573000, ft4: 3575000, js8: 3578000, common: true, activity: 'low' },
  { label: '60m', ft8: 5357000, ft4: 5357000, js8: 5357000, common: false, activity: 'quiet' },
  { label: '40m', ft8: 7074000, ft4: 7047500, js8: 7078000, common: true, activity: 'medium' },
  { label: '30m', ft8: 10136000, ft4: 10140000, js8: 10130000, common: true, activity: 'medium' },
  { label: '20m', ft8: 14074000, ft4: 14080000, js8: 14078000, common: true, activity: 'high' },
  { label: '17m', ft8: 18100000, ft4: 18104000, js8: 18104000, common: true, activity: 'medium' },
  { label: '15m', ft8: 21074000, ft4: 21140000, js8: 21078000, common: true, activity: 'high' },
  { label: '12m', ft8: 24915000, ft4: 24919000, js8: 24922000, common: true, activity: 'low' },
  { label: '10m', ft8: 28074000, ft4: 28180000, js8: 28078000, common: true, activity: 'medium' },
  { label: '6m', ft8: 50313000, ft4: 50318000, js8: 50318000, common: true, activity: 'quiet' },
  { label: '2m', ft8: 144174000, ft4: 144170000, js8: 144174000, common: false, activity: 'quiet' },
];

export interface Ft8DecodeRecord {
  id: number;
  utc_epoch: number;
  snr_db: number;
  dt_ms: number;
  audio_hz: number;
  sync_score: number;
  message: string;
  callsign: string;
  grid: string;
  kind: Ft8DecodeKind;
  mode: Ft8DigitalMode;
  flags: number;
  dial_hz: number;
  band_index: number;
}

export interface Ft8HeardRecord {
  callsign: string;
  grid: string;
  first_utc: number;
  last_utc: number;
  count: number;
  band_mask: number;
  mode_mask: number;
  best_snr: number;
  last_snr: number;
  snr_known: boolean;
  worked: boolean;
}

interface HunterBandResult {
  enabled: boolean;
  visited: boolean;
  evidence: Ft8HunterEvidence;
  slots_observed: number;
  sync_candidates: number;
  valid_decodes: number;
  best_snr_db: number;
  peak_dbfs: number;
}

interface SimStationSeed {
  call: string;
  grid: string;
  partner?: string;
  bands: number[];
  baseSnr: number;
  audioHz: number;
  worked?: boolean;
  priorHeard?: boolean;
}

const SIM_STATIONS: SimStationSeed[] = [
  { call: 'JA1XPM', grid: 'PM95', partner: 'W7OR', bands: [5, 7, 9], baseSnr: -14, audioHz: 712, priorHeard: true },
  { call: 'W6KLP', grid: 'CM87', partner: 'N7TR', bands: [3, 4, 5, 6], baseSnr: -2, audioHz: 1124, worked: true },
  { call: 'K0RVA', grid: 'EN34', partner: 'W7ABC', bands: [3, 5, 7], baseSnr: -7, audioHz: 1468, priorHeard: true },
  { call: 'VA7BKN', grid: 'CN89', partner: 'K7MNO', bands: [1, 3, 5, 10], baseSnr: 4, audioHz: 534, worked: true },
  { call: 'DL2NRT', grid: 'JO62', partner: 'K1TTT', bands: [5, 6, 7], baseSnr: -17, audioHz: 1842 },
  { call: 'VK2BKM', grid: 'QF56', partner: 'W6KLP', bands: [5, 7, 9], baseSnr: -19, audioHz: 2156 },
  { call: 'KH6U', grid: 'BL11', partner: 'N6Z', bands: [3, 4, 5, 7, 9], baseSnr: -6, audioHz: 946, priorHeard: true },
  { call: 'N1JKL', grid: 'FN42', partner: 'K9XY', bands: [4, 5, 6, 7], baseSnr: -11, audioHz: 1620 },
  { call: 'LU8EOT', grid: 'GF05', partner: 'W5PQR', bands: [5, 7, 8, 9], baseSnr: -15, audioHz: 2394 },
  { call: 'G4ZPQ', grid: 'IO91', partner: 'W1AW', bands: [5, 6, 7], baseSnr: -16, audioHz: 1295, priorHeard: true },
  { call: 'K5MTR', grid: 'EM12', partner: 'W0EFG', bands: [3, 4, 5, 9], baseSnr: -4, audioHz: 842, worked: true },
  { call: 'AL7KC', grid: 'BP51', partner: 'KL7X', bands: [1, 3, 5, 6], baseSnr: -8, audioHz: 2018 },
  { call: 'XE1R', grid: 'EK09', partner: 'N5TUV', bands: [3, 5, 7, 9], baseSnr: -9, audioHz: 1732 },
  { call: 'ZL2BFR', grid: 'RE78', partner: 'W7XYZ', bands: [5, 7, 9], baseSnr: -18, audioHz: 2588 },
  { call: 'KL7AA', grid: 'BP51', partner: 'VA7BKN', bands: [3, 4, 5], baseSnr: -5, audioHz: 645, priorHeard: true },
  { call: 'W4HOD', grid: 'EM73', partner: 'K4HIJ', bands: [3, 5, 7, 8], baseSnr: -10, audioHz: 1380 },
  { call: 'JH3WKE', grid: 'PM74', partner: 'N7W', bands: [5, 7, 9], baseSnr: -13, audioHz: 2280 },
  { call: 'W7EUG', grid: 'CN84', partner: 'K7OR', bands: [1, 3, 5, 10, 11], baseSnr: 9, audioHz: 1020, worked: true },
];

const MODE_INDEX_MAP: Record<Ft8DigitalMode, number> = {
  ft8: 0,
  ft4: 1,
  js8_normal: 2,
  js8_fast: 3,
  js8_40: 4,
  js8_slow: 5,
  js8_60_experimental: 6,
};

const EVIDENCE_RANK: Record<Ft8HunterEvidence, number> = {
  quiet: 0,
  energy: 1,
  signature: 2,
  decoded: 3,
};

function clamp(v: number, min: number, max: number): number {
  return Math.max(min, Math.min(max, v));
}

function modeIsJs8(mode: Ft8DigitalMode): boolean {
  return mode.startsWith('js8_');
}

function modeSlotMs(mode: Ft8DigitalMode): number {
  switch (mode) {
    case 'ft8':
    case 'js8_normal':
      return 15000;
    case 'ft4':
      return 7500;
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

export function ft8ModeDialHz(bandIndex: number, mode: Ft8DigitalMode): number {
  const b = BANDS[bandIndex];
  if (!b) return 14074000;
  if (modeIsJs8(mode)) return b.js8;
  return mode === 'ft4' ? b.ft4 : b.ft8;
}

function nearestBand(hz: number): number {
  let best = 5;
  let bestDelta = Infinity;
  for (let i = 0; i < BANDS.length; i++) {
    const d = Math.abs(hz - BANDS[i].ft8);
    if (d < bestDelta) {
      bestDelta = d;
      best = i;
    }
  }
  return best;
}

export interface Ft8WorldPayload {
  source: string;
  credit: string;
  segments: Array<{ kind: number; points: number[] }>;
}

let cachedWorldData: Ft8WorldPayload | null = null;

// Read-only parser for the unmodified C++ Natural Earth 1:110m vector data in apps/orcsdr-tab5/ui/ft8_world_data.cpp
export async function loadFt8WorldData(rootDir: string): Promise<Ft8WorldPayload> {
  if (cachedWorldData) return cachedWorldData;
  const cppPath = path.join(rootDir, 'apps/orcsdr-tab5/ui/ft8_world_data.cpp');
  const raw = await fs.readFile(cppPath, 'utf-8');

  const pointsMatch = raw.match(/kWorldPoints\[\]\s*=\s*\{([\s\S]*?)\};/);
  const segsMatch = raw.match(/kWorldSegments\[\]\s*=\s*\{([\s\S]*?)\};/);
  if (!pointsMatch || !segsMatch) {
    cachedWorldData = {
      source: 'apps/orcsdr-tab5/ui/ft8_world_data.cpp',
      credit: 'Made with Natural Earth',
      segments: [],
    };
    return cachedWorldData;
  }

  const pointNums = pointsMatch[1]
    .match(/-?\d+/g)
    ?.map((n) => Number(n)) ?? [];

  const segments: Array<{ kind: number; points: number[] }> = [];
  const segRegex = /\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\}/g;
  let m: RegExpExecArray | null;
  while ((m = segRegex.exec(segsMatch[1])) !== null) {
    const start = Number(m[1]);
    const count = Number(m[2]);
    const kind = Number(m[3]);
    const pts: number[] = [];
    for (let i = 0; i < count; i++) {
      const idx = (start + i) * 2;
      if (idx + 1 < pointNums.length) {
        pts.push(pointNums[idx] / 100, pointNums[idx + 1] / 100);
      }
    }
    if (pts.length >= 4) {
      segments.push({ kind, points: pts });
    }
  }

  cachedWorldData = {
    source: 'apps/orcsdr-tab5/ui/ft8_world_data.cpp',
    credit: 'Made with Natural Earth (1:110m offline data)',
    segments,
  };
  return cachedWorldData;
}

const WF_ROWS = 112;
const WF_BINS = 128;

export class Ft8PreviewSimulator {
  private selectedBand = 5; // 20m default (14.074 MHz)
  private mode: Ft8DigitalMode = 'ft8';
  private expertTuning = false;
  private dialOverrideHz = 0;
  private clockValid = true;
  private clockSyncLevel: Ft8ClockSyncLevel = 'synced';
  private lastClockSyncUtc = Math.floor(Date.now() / 1000) - 240;
  private decoderState: Ft8DecoderState = 'listening';
  private forcedErrorState: 'none' | 'no_memory' | 'unbound' = 'none';
  private memHolders = 'SSTV pictures 3.8 MB';

  private gainAuto = true;
  private gainTenthDb = 280;
  private rtlAgc = false;
  private mapLabels = true;
  private stationKnown = true;
  // Receiver simulated location: Eugene, Oregon (CN84)
  private stationLatitude = 44.0521;
  private stationLongitude = -123.0868;
  private stationGrid = 'CN84';

  private candidateCount = 11;
  private lastSlotDecodes = 0;
  private nextDecodeId = 1;
  private decodes: Ft8DecodeRecord[] = [];
  private heardDb = new Map<string, Ft8HeardRecord>();
  private lastSlotIndex = -1;
  private decodingUntilMs = 0;
  private activeSlotTracks: Array<{ audioHz: number; strength: number; bandwidthHz: number }> = [];

  // Ring buffer of waterfall rows (each row is WF_BINS uint8)
  private wfRing: Uint8Array[] = [];
  private wfSequence = 0;

  // Hunter state machine
  private hunterMode: Ft8HunterMode = 'fast';
  private hunterPhase: Ft8HunterPhase = 'idle';
  private hunterCurrentBand: number | null = null;
  private hunterBestBand: number | null = null;
  private hunterSlotsPerBand = 1;
  private hunterResults: HunterBandResult[] = [];
  private hunterStepTimer: ReturnType<typeof setTimeout> | null = null;

  private onTuneCallback: (hz: number) => void;

  constructor(onTuneCallback: (hz: number) => void) {
    this.onTuneCallback = onTuneCallback;
    this.resetHunterResults();
    this.seedInitialData();
    this.initWaterfall();

    // Advance waterfall at ~4 Hz (matches Tab5 250ms audio FFT cadence) and watch UTC slots
    setInterval(() => this.tick(), 250);
  }

  private resetHunterResults(): void {
    this.hunterResults = BANDS.map((b) => ({
      enabled: b.common,
      visited: false,
      evidence: 'quiet',
      slots_observed: 0,
      sync_candidates: 0,
      valid_decodes: 0,
      best_snr_db: -99,
      peak_dbfs: -120,
    }));
  }

  private seedInitialData(): void {
    const nowSec = Math.floor(Date.now() / 1000);
    const slotBase = Math.floor(nowSec / 15) * 15;

    // Pre-populate persistent HeardDb with earlier observations (so Heard Before / Worked colors show authentically)
    for (const st of SIM_STATIONS) {
      if (st.worked || st.priorHeard) {
        let bandMask = 0;
        for (const b of st.bands) bandMask |= 1 << b;
        this.heardDb.set(st.call, {
          callsign: st.call,
          grid: st.grid,
          first_utc: nowSec - 86400 * (st.worked ? 9 : 3) - 1800,
          last_utc: nowSec - 3600 * (st.worked ? 4 : 2),
          count: st.worked ? 14 : 5,
          band_mask: bandMask,
          mode_mask: (1 << 0) | (st.worked ? 1 << 1 : 0),
          best_snr: st.baseSnr + 4,
          last_snr: st.baseSnr,
          snr_known: true,
          worked: Boolean(st.worked),
        });
      }
    }

    // Seed 11 realistic 20m decodes across recent 15-second slots so pagination (Page 1/2), Map, and Conditions are immediately rich
    const seedList: Array<{ stIdx: number; slotsAgo: number; isQso: boolean; dtMs: number }> = [
      { stIdx: 0, slotsAgo: 7, isQso: false, dtMs: 200 },  // JA1XPM PM95 (W)
      { stIdx: 1, slotsAgo: 6, isQso: true, dtMs: 100 },   // W6KLP CM87 (S, worked)
      { stIdx: 2, slotsAgo: 5, isQso: false, dtMs: -100 }, // K0RVA EN34 (E)
      { stIdx: 3, slotsAgo: 5, isQso: false, dtMs: 100 },  // VA7BKN CN89 (N, worked)
      { stIdx: 4, slotsAgo: 4, isQso: false, dtMs: 300 },  // DL2NRT JO62 (NE, new)
      { stIdx: 5, slotsAgo: 3, isQso: false, dtMs: 400 },  // VK2BKM QF56 (SW, new)
      { stIdx: 6, slotsAgo: 3, isQso: false, dtMs: 200 },  // KH6U BL11 (SW)
      { stIdx: 7, slotsAgo: 2, isQso: false, dtMs: 100 },  // N1JKL FN42 (E, new)
      { stIdx: 8, slotsAgo: 2, isQso: false, dtMs: 200 },  // LU8EOT GF05 (SE, new)
      { stIdx: 9, slotsAgo: 1, isQso: true, dtMs: 100 },   // G4ZPQ IO91 (NE)
      { stIdx: 11, slotsAgo: 1, isQso: false, dtMs: -200 }, // AL7KC BP51 (NW, new)
    ];

    for (const item of seedList) {
      const st = SIM_STATIONS[item.stIdx];
      const utc = slotBase - item.slotsAgo * 15;
      const msg = item.isQso
        ? `${st.partner ?? 'W7OR'} ${st.call} ${st.baseSnr >= 0 ? `+${String(st.baseSnr).padStart(2, '0')}` : `-${String(Math.abs(st.baseSnr)).padStart(2, '0')}`}`
        : `CQ ${st.call} ${st.grid}`;
      this.appendDecode({
        utc_epoch: utc,
        snr_db: st.baseSnr,
        dt_ms: item.dtMs,
        audio_hz: st.audioHz,
        sync_score: 26 + Math.max(0, st.baseSnr + 20),
        message: msg,
        callsign: st.call,
        grid: item.isQso ? '' : st.grid,
        kind: item.isQso ? 'qso' : 'cq',
        mode: 'ft8',
        dial_hz: BANDS[5].ft8,
        band_index: 5,
      });
    }
    this.lastSlotDecodes = 2;
    this.refreshActiveSlotTracks();
  }

  private initWaterfall(): void {
    this.wfRing = [];
    for (let r = 0; r < WF_ROWS; r++) {
      this.wfRing.push(this.generateWaterfallRow(r * 0.25));
      this.wfSequence += 1;
    }
  }

  private refreshActiveSlotTracks(): void {
    const matching = SIM_STATIONS.filter((s) => s.bands.includes(this.selectedBand));
    const bw = this.mode === 'ft4' ? 83 : 50;
    const picked = matching.slice(0, Math.min(matching.length, 6));
    this.activeSlotTracks = picked.map((s) => ({
      audioHz: s.audioHz + Math.round((Math.random() - 0.5) * 18),
      strength: clamp((s.baseSnr + 26) / 30, 0.28, 0.96),
      bandwidthHz: bw,
    }));
  }

  private generateWaterfallRow(phaseT: number): Uint8Array {
    const row = new Uint8Array(WF_BINS);
    const gainBoost = this.gainAuto ? 0 : (this.gainTenthDb - 280) / 350;
    const span = 3000 - 200;
    const slotElapsed = Date.now() % modeSlotMs(this.mode);
    const slotMs = modeSlotMs(this.mode);
    // Signals transmit for ~12.6s of a 15s FT8 slot (or ~4.5s of a 7.5s FT4 slot)
    const txActive = slotElapsed < slotMs * 0.84;

    for (let i = 0; i < WF_BINS; i++) {
      const hz = 200 + (i / (WF_BINS - 1)) * span;
      let val = 0.09 + 0.04 * Math.random() + gainBoost * 0.14;
      // Subtle passband rolloff near 200 Hz and 3000 Hz
      if (hz < 300 || hz > 2880) val *= 0.6;
      if (txActive && this.forcedErrorState === 'none' && this.clockValid) {
        for (const tr of this.activeSlotTracks) {
          const d = Math.abs(hz - tr.audioHz);
          if (d < tr.bandwidthHz * 1.4) {
            const toneHop = 0.72 + 0.28 * Math.sin(phaseT * 17 + tr.audioHz * 0.03 + i * 1.3);
            const env = Math.exp(-0.5 * (d / (tr.bandwidthHz * 0.42)) ** 2);
            val += (tr.strength * toneHop + gainBoost * 0.25) * env;
          }
        }
      }
      row[i] = Math.round(clamp(val, 0, 1) * 255);
    }
    return row;
  }

  private appendDecode(input: Omit<Ft8DecodeRecord, 'id' | 'flags'>): void {
    const snrUnavailable = modeIsJs8(input.mode);
    const existing = input.callsign ? this.heardDb.get(input.callsign) : undefined;
    const seenInSession = this.decodes.some((d) => d.callsign && d.callsign === input.callsign);

    let flags = 0;
    if (snrUnavailable) flags |= FLAG_SNR_UNAVAILABLE;
    if (existing?.worked) {
      flags |= FLAG_WORKED | FLAG_HEARD_BEFORE;
    } else if (existing) {
      flags |= FLAG_HEARD_BEFORE;
    } else if (input.callsign && !seenInSession) {
      flags |= FLAG_NEW_STATION;
    }

    const record: Ft8DecodeRecord = {
      ...input,
      id: this.nextDecodeId++,
      flags,
    };

    if (this.decodes.length >= 64) {
      this.decodes.shift();
    }
    this.decodes.push(record);

    // Update persistent HeardDb
    if (input.callsign) {
      const modeBit = 1 << MODE_INDEX_MAP[input.mode];
      const bandBit = 1 << input.band_index;
      if (existing) {
        existing.last_utc = Math.max(existing.last_utc, input.utc_epoch);
        existing.count += 1;
        existing.band_mask |= bandBit;
        existing.mode_mask |= modeBit;
        if (input.grid) existing.grid = input.grid;
        if (!snrUnavailable) {
          existing.last_snr = input.snr_db;
          existing.best_snr = existing.snr_known
            ? Math.max(existing.best_snr, input.snr_db)
            : input.snr_db;
          existing.snr_known = true;
        }
      } else {
        this.heardDb.set(input.callsign, {
          callsign: input.callsign,
          grid: input.grid,
          first_utc: input.utc_epoch,
          last_utc: input.utc_epoch,
          count: 1,
          band_mask: bandBit,
          mode_mask: modeBit,
          best_snr: snrUnavailable ? 0 : input.snr_db,
          last_snr: snrUnavailable ? 0 : input.snr_db,
          snr_known: !snrUnavailable,
          worked: false,
        });
      }
    }
  }

  private generateSlotDecodes(slotEpochSec: number): void {
    const pool = SIM_STATIONS.filter((s) => s.bands.includes(this.selectedBand));
    if (pool.length === 0) {
      this.candidateCount = 2;
      this.lastSlotDecodes = 0;
      return;
    }

    // Overloaded gain degrades decode yield realistically
    const clip = this.computeIqMetrics().clipPct;
    const count = clip >= 1.0 ? 0 : Math.min(pool.length, 1 + Math.floor(Math.random() * 3));
    const shuffled = [...pool].sort(() => Math.random() - 0.5).slice(0, count);
    const dialHz = this.currentDialHz();

    for (const st of shuffled) {
      const snr = clamp(st.baseSnr + Math.round((Math.random() - 0.5) * 6), -24, 15);
      const dtMs = Math.round((Math.random() - 0.45) * 600);
      const audioHz = clamp(st.audioHz + Math.round((Math.random() - 0.5) * 16), 240, 2900);

      let msg: string;
      let kind: Ft8DecodeKind;
      let grid = st.grid;
      if (modeIsJs8(this.mode)) {
        // Faithful to ft8_info_text.cpp:150 — JS8 Normal currently decodes heartbeat SNR replies without grids
        const snrStr = snr >= 0 ? `+${String(snr).padStart(2, '0')}` : `-${String(Math.abs(snr)).padStart(2, '0')}`;
        msg = `${st.call}: ${st.partner ?? '@ALLCALL'} HEARTBEAT SNR ${snrStr}`;
        kind = 'free_text';
        grid = '';
      } else {
        const isCq = Math.random() < 0.72;
        if (isCq) {
          const dxPrefix = Math.random() < 0.25 ? 'CQ DX ' : 'CQ ';
          msg = `${dxPrefix}${st.call} ${st.grid}`;
          kind = 'cq';
        } else {
          const rpt =
            Math.random() < 0.4
              ? 'RR73'
              : snr >= 0
                ? `R+${String(snr).padStart(2, '0')}`
                : `R-${String(Math.abs(snr)).padStart(2, '0')}`;
          msg = `${st.partner ?? 'W7OR'} ${st.call} ${rpt}`;
          kind = 'qso';
          grid = '';
        }
      }

      this.appendDecode({
        utc_epoch: slotEpochSec,
        snr_db: snr,
        dt_ms: dtMs,
        audio_hz: audioHz,
        sync_score: 22 + Math.max(0, snr + 22),
        message: msg,
        callsign: st.call,
        grid,
        kind,
        mode: this.mode,
        dial_hz: dialHz,
        band_index: this.selectedBand,
      });
    }

    this.candidateCount = count * 3 + Math.floor(Math.random() * 5);
    this.lastSlotDecodes = count;
  }

  private tick(): void {
    const nowMs = Date.now();
    // Push waterfall row when active
    if (this.forcedErrorState === 'none' && this.clockValid) {
      const row = this.generateWaterfallRow(nowMs / 1000);
      this.wfRing.unshift(row);
      if (this.wfRing.length > WF_ROWS) this.wfRing.pop();
      this.wfSequence += 1;
    }

    if (this.forcedErrorState === 'no_memory') {
      this.decoderState = 'no_memory';
      return;
    }
    if (this.forcedErrorState === 'unbound') {
      this.decoderState = 'unbound';
      return;
    }
    if (!this.clockValid) {
      this.decoderState = 'armed';
      return;
    }

    const periodMs = modeSlotMs(this.mode);
    const slotIndex = Math.floor(nowMs / periodMs);
    if (this.lastSlotIndex === -1) {
      this.lastSlotIndex = slotIndex;
    } else if (slotIndex !== this.lastSlotIndex) {
      const completedEpoch = Math.floor((this.lastSlotIndex * periodMs) / 1000);
      this.lastSlotIndex = slotIndex;
      this.decoderState = 'decoding';
      this.decodingUntilMs = nowMs + 1200;
      this.generateSlotDecodes(completedEpoch);
      this.refreshActiveSlotTracks();
    } else if (nowMs < this.decodingUntilMs) {
      this.decoderState = 'decoding';
    } else if (nowMs < this.decodingUntilMs + 1500) {
      this.decoderState = 'ready';
    } else {
      this.decoderState = 'listening';
    }
  }

  public currentDialHz(): number {
    return this.dialOverrideHz !== 0
      ? this.dialOverrideHz
      : ft8ModeDialHz(this.selectedBand, this.mode);
  }

  private computeIqMetrics(): { iqDbfs: number; clipPct: number } {
    const t = Date.now() / 1000;
    const gainDb = this.gainAuto ? 28.0 : this.gainTenthDb / 10;
    const base = -26.5 + (gainDb - 28.0) * 0.72 + (this.rtlAgc ? 4.5 : 0);
    const iqDbfs = Number(clamp(base + Math.sin(t * 1.9) * 1.1, -44, -0.3).toFixed(1));
    let clipPct = 0;
    if (iqDbfs > -6) {
      clipPct = Number(clamp((iqDbfs + 6) * 0.65, 0, 8.5).toFixed(2));
    } else if (iqDbfs > -10) {
      clipPct = Number(clamp((iqDbfs + 10) * 0.05, 0, 0.25).toFixed(2));
    }
    return { iqDbfs, clipPct };
  }

  private updateHunterBest(): void {
    let best: number | null = null;
    for (let i = 0; i < this.hunterResults.length; i++) {
      const cand = this.hunterResults[i];
      if (!cand.visited) continue;
      if (best === null) {
        best = i;
        continue;
      }
      const cur = this.hunterResults[best];
      const better =
        EVIDENCE_RANK[cand.evidence] !== EVIDENCE_RANK[cur.evidence]
          ? EVIDENCE_RANK[cand.evidence] > EVIDENCE_RANK[cur.evidence]
          : cand.valid_decodes !== cur.valid_decodes
            ? cand.valid_decodes > cur.valid_decodes
            : cand.sync_candidates !== cur.sync_candidates
              ? cand.sync_candidates > cur.sync_candidates
              : cand.best_snr_db !== cur.best_snr_db
                ? cand.best_snr_db > cur.best_snr_db
                : cand.peak_dbfs !== cur.peak_dbfs
                  ? cand.peak_dbfs > cur.peak_dbfs
                  : i < best;
      if (better) best = i;
    }
    this.hunterBestBand = best;
  }

  private stopHunterTimer(): void {
    if (this.hunterStepTimer) {
      clearTimeout(this.hunterStepTimer);
      this.hunterStepTimer = null;
    }
  }

  private startHunt(mode: Ft8HunterMode): boolean {
    if (this.mode !== 'ft8') return false;
    this.stopHunterTimer();
    this.hunterMode = mode;
    this.hunterSlotsPerBand = mode === 'decode' ? 2 : 1;
    this.hunterBestBand = null;
    this.resetHunterResults();

    const first = this.hunterResults.findIndex((r) => r.enabled);
    if (first < 0) {
      this.hunterPhase = 'error';
      return false;
    }
    this.hunterCurrentBand = first;
    this.hunterPhase = 'tuning';
    this.scheduleHunterStep();
    return true;
  }

  private scheduleHunterStep(): void {
    this.stopHunterTimer();
    const delayMs = this.hunterMode === 'fast' ? 650 : 950;
    this.hunterStepTimer = setTimeout(() => {
      if (this.hunterCurrentBand === null) return;
      const idx = this.hunterCurrentBand;
      const bandDef = BANDS[idx];

      if (this.hunterPhase === 'tuning') {
        this.selectedBand = idx;
        this.dialOverrideHz = 0;
        this.onTuneCallback(this.currentDialHz());
        this.hunterPhase = 'waiting_slot';
        this.scheduleHunterStep();
        return;
      }
      if (this.hunterPhase === 'waiting_slot') {
        this.hunterPhase = 'observing';
        this.scheduleHunterStep();
        return;
      }
      if (this.hunterPhase === 'observing' && this.hunterMode === 'decode') {
        this.hunterPhase = 'decoding';
        this.scheduleHunterStep();
        return;
      }

      // Finish slot observation for current band
      const res = this.hunterResults[idx];
      res.visited = true;
      res.slots_observed += 1;

      if (bandDef.activity === 'high') {
        res.sync_candidates += 7 + Math.floor(Math.random() * 6);
        if (this.hunterMode === 'decode') {
          const decs = 3 + Math.floor(Math.random() * 4);
          res.valid_decodes += decs;
          res.evidence = 'decoded';
          res.best_snr_db = Math.max(res.best_snr_db, -3 + Math.floor(Math.random() * 8));
        } else {
          res.evidence = 'signature';
        }
        res.peak_dbfs = Math.max(res.peak_dbfs, -18 + Math.random() * 4);
      } else if (bandDef.activity === 'medium') {
        res.sync_candidates += 3 + Math.floor(Math.random() * 4);
        if (this.hunterMode === 'decode') {
          const decs = 1 + Math.floor(Math.random() * 3);
          res.valid_decodes += decs;
          res.evidence = 'decoded';
          res.best_snr_db = Math.max(res.best_snr_db, -11 + Math.floor(Math.random() * 6));
        } else {
          res.evidence = 'signature';
        }
        res.peak_dbfs = Math.max(res.peak_dbfs, -26 + Math.random() * 5);
      } else if (bandDef.activity === 'low') {
        res.evidence = EVIDENCE_RANK[res.evidence] < EVIDENCE_RANK.energy ? 'energy' : res.evidence;
        res.peak_dbfs = Math.max(res.peak_dbfs, -35 + Math.random() * 4);
      } else {
        res.peak_dbfs = Math.max(res.peak_dbfs, -54 + Math.random() * 4);
      }

      this.updateHunterBest();

      if (res.slots_observed < this.hunterSlotsPerBand) {
        this.hunterPhase = 'waiting_slot';
        this.scheduleHunterStep();
        return;
      }

      // Advance to next enabled band
      let nextIdx: number | null = null;
      for (let i = idx + 1; i < this.hunterResults.length; i++) {
        if (this.hunterResults[i].enabled) {
          nextIdx = i;
          break;
        }
      }
      if (nextIdx !== null) {
        this.hunterCurrentBand = nextIdx;
        this.hunterPhase = 'tuning';
        this.scheduleHunterStep();
      } else {
        this.hunterCurrentBand = null;
        this.hunterPhase = 'complete';
      }
    }, delayMs);
  }

  public applyCommand(action: string, value?: number | string | boolean): boolean {
    switch (action) {
      case 'tune_band': {
        const idx = typeof value === 'number' ? value : -1;
        if (idx < 0 || idx >= BANDS.length) return false;
        this.selectedBand = idx;
        this.dialOverrideHz = 0;
        this.refreshActiveSlotTracks();
        this.onTuneCallback(this.currentDialHz());
        return true;
      }
      case 'tune_dial': {
        const hz = typeof value === 'number' ? Math.round(value) : 0;
        if (hz < 500000 || hz > 1766000000) return false;
        const near = nearestBand(hz);
        this.selectedBand = near;
        this.dialOverrideHz = ft8ModeDialHz(near, this.mode) === hz ? 0 : hz;
        this.refreshActiveSlotTracks();
        this.onTuneCallback(this.currentDialHz());
        return true;
      }
      case 'tune_auto': {
        this.dialOverrideHz = 0;
        this.refreshActiveSlotTracks();
        this.onTuneCallback(this.currentDialHz());
        return true;
      }
      case 'set_expert': {
        const on = Boolean(value);
        this.expertTuning = on;
        if (!on) {
          this.dialOverrideHz = 0;
          this.onTuneCallback(this.currentDialHz());
        }
        return true;
      }
      case 'select_mode': {
        if (value !== 'ft8' && value !== 'ft4' && value !== 'js8_normal') return false;
        this.mode = value;
        this.dialOverrideHz = 0;
        this.lastSlotIndex = Math.floor(Date.now() / modeSlotMs(this.mode));
        if (this.mode !== 'ft8') {
          this.stopHunterTimer();
          if (
            this.hunterPhase === 'tuning' ||
            this.hunterPhase === 'waiting_slot' ||
            this.hunterPhase === 'observing' ||
            this.hunterPhase === 'decoding'
          ) {
            this.hunterPhase = 'stopped';
          }
        }
        this.refreshActiveSlotTracks();
        this.onTuneCallback(this.currentDialHz());
        return true;
      }
      case 'gain_auto': {
        this.gainAuto = true;
        this.gainTenthDb = 280;
        return true;
      }
      case 'gain_manual': {
        if (typeof value !== 'number' || !Number.isFinite(value)) return false;
        let nearest = GAIN_STEPS[0];
        let bestDiff = Infinity;
        for (const step of GAIN_STEPS) {
          const d = Math.abs(step - value);
          if (d < bestDiff) {
            bestDiff = d;
            nearest = step;
          }
        }
        this.gainAuto = false;
        this.gainTenthDb = nearest;
        return true;
      }
      case 'rtl_agc': {
        this.rtlAgc = Boolean(value);
        return true;
      }
      case 'clear_decodes': {
        this.decodes = [];
        this.lastSlotDecodes = 0;
        return true;
      }
      case 'start_hunt_fast':
        return this.startHunt('fast');
      case 'start_hunt_decode':
        return this.startHunt('decode');
      case 'stop_hunt': {
        this.stopHunterTimer();
        if (
          this.hunterPhase === 'tuning' ||
          this.hunterPhase === 'waiting_slot' ||
          this.hunterPhase === 'observing' ||
          this.hunterPhase === 'decoding'
        ) {
          this.hunterPhase = 'stopped';
          this.hunterCurrentBand = null;
        }
        return true;
      }
      case 'lock_hunter_best': {
        if (this.hunterBestBand === null) return false;
        this.selectedBand = this.hunterBestBand;
        this.dialOverrideHz = 0;
        this.refreshActiveSlotTracks();
        this.onTuneCallback(this.currentDialHz());
        return true;
      }
      case 'sync_clock': {
        this.clockValid = true;
        this.clockSyncLevel = 'syncing';
        setTimeout(() => {
          this.clockSyncLevel = 'synced';
          this.lastClockSyncUtc = Math.floor(Date.now() / 1000);
        }, 700);
        return true;
      }
      case 'set_clock_sim': {
        if (value === 'synced') {
          this.clockValid = true;
          this.clockSyncLevel = 'synced';
          this.lastClockSyncUtc = Math.floor(Date.now() / 1000);
        } else if (value === 'signal') {
          this.clockValid = true;
          this.clockSyncLevel = 'signal';
          this.lastClockSyncUtc = Math.floor(Date.now() / 1000) - 90;
        } else if (value === 'stale') {
          this.clockValid = true;
          this.clockSyncLevel = 'stale';
          this.lastClockSyncUtc = Math.floor(Date.now() / 1000) - 25200;
        } else if (value === 'unsynced') {
          this.clockValid = false;
          this.clockSyncLevel = 'unsynced';
        } else {
          return false;
        }
        return true;
      }
      case 'toggle_map_labels': {
        this.mapLabels = !this.mapLabels;
        return true;
      }
      case 'toggle_station_location': {
        this.stationKnown = !this.stationKnown;
        return true;
      }
      case 'free_memory': {
        this.forcedErrorState = 'none';
        this.memHolders = '';
        this.decoderState = 'listening';
        return true;
      }
      case 'set_decoder_sim_state': {
        if (value === 'normal') {
          this.forcedErrorState = 'none';
          this.decoderState = 'listening';
          return true;
        }
        if (value === 'no_memory') {
          this.forcedErrorState = 'no_memory';
          this.memHolders = 'SSTV pictures 3.8 MB';
          this.decoderState = 'no_memory';
          return true;
        }
        if (value === 'unbound') {
          this.forcedErrorState = 'unbound';
          this.decoderState = 'unbound';
          return true;
        }
        return false;
      }
      case 'trigger_slot': {
        if (this.forcedErrorState !== 'none' || !this.clockValid) return false;
        const nowMs = Date.now();
        this.decoderState = 'decoding';
        this.decodingUntilMs = nowMs + 900;
        this.generateSlotDecodes(Math.floor(nowMs / 1000));
        this.refreshActiveSlotTracks();
        return true;
      }
      default:
        return false;
    }
  }

  public getStatePayload() {
    const nowMs = Date.now();
    const nowSec = Math.floor(nowMs / 1000);
    const { iqDbfs, clipPct } = this.computeIqMetrics();
    const heardObj: Record<string, Ft8HeardRecord> = {};
    for (const [k, v] of this.heardDb.entries()) {
      heardObj[k] = v;
    }

    return {
      utc_ms: nowMs,
      clock_valid: this.clockValid,
      clock_sync_level: this.clockSyncLevel,
      clock_sync_age_s: this.clockValid ? Math.max(0, nowSec - this.lastClockSyncUtc) : 0,
      receiver_running: true,
      gain_auto: this.gainAuto,
      gain_tenth_db: this.gainTenthDb,
      gain_available: true,
      gain_steps_tenth_db: GAIN_STEPS,
      rtl_agc_available: true,
      rtl_agc: this.rtlAgc,
      iq_dbfs: iqDbfs,
      iq_clip_pct: clipPct,
      candidate_count: this.candidateCount,
      last_slot_decodes: this.lastSlotDecodes,
      selected_band: this.selectedBand,
      mode: this.mode,
      decoder_capabilities: this.forcedErrorState === 'unbound' ? 0 : DECODER_CAPS_ACTIVE,
      decoder_state: this.decoderState,
      mem_free: 1887436,
      mem_largest: 786432,
      mem_needed: 4194304,
      mem_holders: this.memHolders,
      expert_tuning: this.expertTuning,
      dial_custom: this.dialOverrideHz !== 0,
      dial_hz: this.currentDialHz(),
      station_known: this.stationKnown,
      station_latitude: this.stationLatitude,
      station_longitude: this.stationLongitude,
      station_grid: this.stationGrid,
      map_labels: this.mapLabels,
      hunter: {
        mode: this.hunterMode,
        phase: this.hunterPhase,
        current_band: this.hunterCurrentBand,
        best_band: this.hunterBestBand,
        slots_per_band: this.hunterSlotsPerBand,
        results: this.hunterResults,
      },
      decodes: this.decodes,
      heard_db: heardObj,
      wf_sequence: this.wfSequence,
      wf_rows: WF_ROWS,
      wf_bins: WF_BINS,
    };
  }

  public getWaterfallPayload() {
    const flat = new Uint8Array(WF_ROWS * WF_BINS);
    for (let r = 0; r < WF_ROWS; r++) {
      const row = this.wfRing[r];
      if (row) flat.set(row, r * WF_BINS);
    }
    return {
      sequence: this.wfSequence,
      rows: WF_ROWS,
      bins: WF_BINS,
      audio_low_hz: 200,
      audio_high_hz: 3000,
      data_b64: Buffer.from(flat).toString('base64'),
    };
  }
}
