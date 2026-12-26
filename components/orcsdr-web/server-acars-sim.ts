// Preview-only ACARS simulator mirroring native OrcSDR ACARS dashboard model & demo data.
// Authority sources:
// - apps/orcsdr-tab5/ui/acars_dashboard_model.{hpp,cpp}
// - apps/orcsdr-tab5/ui/acars_demo_data.{hpp,cpp}
// - apps/orcsdr-tab5/ui/acars_receiver.{hpp,cpp}
//
// Strictly preview-only and clearly labeled SYNTHETIC - NOT RF.
// Real Tab5/P4 firmware currently exposes no /api/acars or open=acars HTTP endpoint.

import {
  ACARS_AIRCRAFT_HISTORY,
  ACARS_AIRCRAFT_TABLE,
  ACARS_DEMO_SCENARIOS,
  ACARS_HISTORY_CAPACITY,
  ACARS_MAX_HZ,
  ACARS_MIN_HZ,
  ACARS_REGIONS,
  ACARS_STEP_HZ,
  clampAcarsFrequencyHz,
  endMarkerName,
  getAcarsRegion,
  interpretAcarsMessage,
  isVdl2Channel,
  normaliseTail,
  sanitizePreview,
  type AcarsAircraftSort,
  type AcarsDemoScenario,
  type AcarsMessageFilter,
  type AcarsReceiverState,
  type AcarsRegionId,
  type AcarsSource,
  type AcarsTextFormat,
  type AcarsTuneState,
} from './web/src/utils/acarsFormat.ts';

export interface AcarsMessageRecord {
  sequence: number;
  frequency_hz: number;
  received_ms: number;
  received_utc: number;
  mode: string;
  tail: string;
  flight: string;
  label: string;
  block_id: string;
  ack: number;
  end_marker: number;
  end_marker_name: 'ETX' | 'ETB' | 'UNKNOWN';
  corrections: number;
  has_text: boolean;
  text: string;
  preview: string;
  raw_bytes: number;
  source: AcarsSource;
  vdl2: boolean;
  interpretation: {
    recognised: boolean;
    decoded: boolean;
    headline: string;
    summary: string;
    lines: string[];
  };
}

export interface AcarsAircraftSummary {
  tail: string;
  last_flight: string;
  message_count: number;
  corrected_count: number;
  last_label: string;
  last_frequency_hz: number;
  last_seen_ms: number;
  last_seen_utc: number;
  recent_sequences: number[];
}

export interface AcarsDecoderStats {
  sync_candidates: number;
  crc_ok: number;
  corrected: number;
  crc_rejected: number;
  framing_rejected: number;
  overflows: number;
  bits: number;
  queue_drops: number;
}

export interface AcarsPreviewState {
  simulated: true;
  receive_only: true;
  demo_mode: boolean;
  demo_scenario: AcarsDemoScenario;
  receiver_state: AcarsReceiverState;
  tune_state: AcarsTuneState;
  capabilities: {
    live_reception: boolean;
    multi_channel: boolean;
    archive_http: boolean;
    signal_diagnostics: boolean;
    vdl2_acars: boolean;
    cpdlc_decoded: boolean;
    hfdl_supported: boolean;
    adsb_correlation: boolean;
  };
  region: AcarsRegionId;
  preset_index: number;
  custom_frequency_active: boolean;
  custom_frequency_hz: number;
  requested_hz: number;
  tuned_hz: number;
  vdl2_active: boolean;
  preferences: {
    region: AcarsRegionId;
    text_format: AcarsTextFormat;
    show_raw_text: boolean;
    highlight_corrected: boolean;
    filter: AcarsMessageFilter;
    aircraft_sort: AcarsAircraftSort;
  };
  history_capacity: number;
  aircraft_capacity: number;
  messages_total: number;
  evictions: number;
  stats: AcarsDecoderStats;
  channel_counts: Record<string, number>;
  messages: AcarsMessageRecord[];
  aircraft: AcarsAircraftSummary[];
  available_tails: string[];
  available_labels: string[];
}

interface SeedRow {
  freqHz: number;
  mode: string;
  tail: string;
  flight: string;
  label: string;
  blockId: string;
  ack: number;
  endMarker: number;
  corrections: number;
  text: string;
  ageOffsetSec: number;
}

// Deterministic synthetic ACARS frames closely mirroring apps/orcsdr-tab5/ui/acars_demo_data.cpp.
// Clearly labeled DEMO DATA / SYNTHETIC - NOT RF.
const DEMO_SEED_ROWS: SeedRow[] = [
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '.N789OR',
    flight: 'AS1204',
    label: 'H1',
    blockId: '4',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: 'M12AAS1204#M1BPOSN44052W123089,EUG,174210,350,M49,28045',
    ageOffsetSec: 720,
  },
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '..N412A',
    flight: 'UA0842',
    label: 'Q0',
    blockId: '2',
    ack: 0x31,
    endMarker: 0x03,
    corrections: 0,
    text: 'S01AUA0842',
    ageOffsetSec: 640,
  },
  {
    freqHz: 130_025_000,
    mode: '2',
    tail: '.N926WN',
    flight: 'WN2600',
    label: '10',
    blockId: '7',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 1,
    text: 'S14AWN2600LDR01,189,D,SWA-2600-019,0,N 43.779,W122.100,38000, 11.2,KSMF,KSEA,KSEA',
    ageOffsetSec: 590,
  },
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '.N253AK',
    flight: 'AS1358',
    label: '80',
    blockId: '5',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: 'M42AAS13583701 INRANG 1358/29 KSMF/KSEA .N253AK /ETA 1830',
    ageOffsetSec: 530,
  },
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '.N808DL',
    flight: 'DL0519',
    label: 'B9',
    blockId: '1',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: 'M07ADL0519/KSEA.TI2/024KSEAA3BC3',
    ageOffsetSec: 475,
  },
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '',
    flight: '',
    label: 'SQ',
    blockId: '0',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: '02XSEAKS131550A4745N12231W',
    ageOffsetSec: 410,
  },
  {
    freqHz: 130_450_000,
    mode: '2',
    tail: '.N614QX',
    flight: 'QX2410',
    label: 'H1',
    blockId: '8',
    ack: 0x15,
    endMarker: 0x17,
    corrections: 2,
    text: 'F21AQX2410#CFBFDE1748101029ABZ 17461207301 0 0 17470407308 0 0',
    ageOffsetSec: 360,
  },
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '.N37257',
    flight: 'UA1241',
    label: 'H1',
    blockId: '3',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: 'M18AUA1241#DFBENGINE CRUISE REPORT\r\nN1 84.2  EGT 712\x01OK',
    ageOffsetSec: 310,
  },
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '.N926WN',
    flight: 'WN2600',
    label: '_?',
    blockId: '9',
    ack: 0x32,
    endMarker: 0x03,
    corrections: 0,
    text: '',
    ageOffsetSec: 260,
  },
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '.N505FX',
    flight: 'FX0114',
    label: ':;',
    blockId: '0',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: '130025',
    ageOffsetSec: 215,
  },
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '.N789OR',
    flight: 'AS1204',
    label: 'QA',
    blockId: '6',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 1,
    text: 'M13AAS1204OUT 1721Z KEUG\r\nFOB 14.8',
    ageOffsetSec: 170,
  },
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '.N188AA',
    flight: 'AA0391',
    label: '5Z',
    blockId: '4',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: 'M90AAA0391/C3 GATE B12 ASSIGNED\tCONN PAX 4',
    ageOffsetSec: 120,
  },
  {
    freqHz: 136_975_000,
    mode: '2',
    tail: 'A1C4E92',
    flight: '',
    label: 'AV',
    blockId: '0',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: '46A1C4E92108200041C240148300F19A7C2D00',
    ageOffsetSec: 75,
  },
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '.N789OR',
    flight: 'AS1204',
    label: '_d',
    blockId: '7',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: '',
    ageOffsetSec: 30,
  },
];

const EXTRA_BURST_POOL: SeedRow[] = [
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '.N441DL',
    flight: 'DL0914',
    label: 'H1',
    blockId: '2',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: 'M31ADL0914#M1BPOSN45354W122358,PDX,181022,330,M46,27550',
    ageOffsetSec: 0,
  },
  {
    freqHz: 130_025_000,
    mode: '2',
    tail: '.N612UA',
    flight: 'UA0418',
    label: '80',
    blockId: '5',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 1,
    text: 'M55AUA04183701 INRANG 0418/29 KSFO/KPDX .N612UA /ETA 1905',
    ageOffsetSec: 0,
  },
  {
    freqHz: 131_550_000,
    mode: '2',
    tail: '.N229AS',
    flight: 'AS0702',
    label: 'Q0',
    blockId: '1',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: 'S04AAS0702',
    ageOffsetSec: 0,
  },
  {
    freqHz: 136_975_000,
    mode: '2',
    tail: 'A5B9014',
    flight: '',
    label: 'AV',
    blockId: '0',
    ack: 0x15,
    endMarker: 0x03,
    corrections: 0,
    text: '46A5B9014108200043D019002488AA7109E412',
    ageOffsetSec: 0,
  },
];

export class AcarsPreviewSimulator {
  private demoMode = true;
  private demoScenario: AcarsDemoScenario = 'mixed';
  private receiverState: AcarsReceiverState = 'running';
  private tuneState: AcarsTuneState = 'tuned';

  private region: AcarsRegionId = 'north_america';
  private presetIndex = 0;
  private customFrequencyActive = false;
  private customFrequencyHz = 131_550_000;
  private requestedHz = 131_550_000;
  private tunedHz = 131_550_000;

  private textFormat: AcarsTextFormat = 'escaped';
  private showRawText = true;
  private highlightCorrected = true;
  private filter: AcarsMessageFilter = 'all';
  private aircraftSort: AcarsAircraftSort = 'recent';

  private nextSequence = 1;
  private messagesTotal = 0;
  private evictions = 0;
  private messages: AcarsMessageRecord[] = [];
  private aircraftMap = new Map<string, AcarsAircraftSummary>();
  private channelCounts = new Map<number, number>();
  private stats: AcarsDecoderStats = {
    sync_candidates: 0,
    crc_ok: 0,
    corrected: 0,
    crc_rejected: 0,
    framing_rejected: 0,
    overflows: 0,
    bits: 0,
    queue_drops: 0,
  };
  private burstCursor = 0;
  private bootMs = Date.now() - 420_000;

  constructor() {
    this.loadDemoScenario('mixed');
  }

  private clearData(): void {
    this.nextSequence = 1;
    this.messagesTotal = 0;
    this.evictions = 0;
    this.messages = [];
    this.aircraftMap.clear();
    this.channelCounts.clear();
    this.stats = {
      sync_candidates: 0,
      crc_ok: 0,
      corrected: 0,
      crc_rejected: 0,
      framing_rejected: 0,
      overflows: 0,
      bits: 0,
      queue_drops: 0,
    };
  }

  private ingestMessage(row: SeedRow, receivedUtc: number, receivedMs: number, source: AcarsSource): void {
    const tail = normaliseTail(row.tail);
    const hasText = row.text.length > 0;
    const preview = sanitizePreview(row.text, 64);
    const interpretation = interpretAcarsMessage({
      mode: row.mode,
      tail,
      flight: row.flight,
      label: row.label,
      block_id: row.blockId,
      ack: row.ack,
      has_text: hasText,
      text: row.text,
    });

    const seq = this.nextSequence++;
    const rawBytes = Math.max(16, 16 + row.text.length + 3);
    const rec: AcarsMessageRecord = {
      sequence: seq,
      frequency_hz: row.freqHz,
      received_ms: receivedMs,
      received_utc: receivedUtc,
      mode: row.mode,
      tail,
      flight: row.flight,
      label: row.label,
      block_id: row.blockId,
      ack: row.ack,
      end_marker: row.endMarker,
      end_marker_name: endMarkerName(row.endMarker),
      corrections: row.corrections,
      has_text: hasText,
      text: row.text,
      preview,
      raw_bytes: rawBytes,
      source,
      vdl2: isVdl2Channel(row.freqHz),
      interpretation,
    };

    this.messages.unshift(rec);
    this.messagesTotal += 1;
    if (this.messages.length > ACARS_HISTORY_CAPACITY) {
      this.messages.pop();
      this.evictions += 1;
    }

    this.channelCounts.set(row.freqHz, (this.channelCounts.get(row.freqHz) ?? 0) + 1);

    // Bounded 16-aircraft LRU table (acars_dashboard_model.cpp:259-297)
    if (tail) {
      const existing = this.aircraftMap.get(tail);
      if (existing) {
        existing.message_count += 1;
        if (row.corrections > 0) existing.corrected_count += 1;
        if (row.flight) existing.last_flight = row.flight;
        existing.last_label = row.label;
        existing.last_frequency_hz = row.freqHz;
        existing.last_seen_ms = receivedMs;
        existing.last_seen_utc = receivedUtc;
        existing.recent_sequences = [seq, ...existing.recent_sequences].slice(0, ACARS_AIRCRAFT_HISTORY);
      } else {
        if (this.aircraftMap.size >= ACARS_AIRCRAFT_TABLE) {
          // Evict least recently seen aircraft
          let oldestKey: string | null = null;
          let oldestMs = Infinity;
          for (const [k, v] of this.aircraftMap.entries()) {
            if (v.last_seen_ms < oldestMs) {
              oldestMs = v.last_seen_ms;
              oldestKey = k;
            }
          }
          if (oldestKey) this.aircraftMap.delete(oldestKey);
        }
        this.aircraftMap.set(tail, {
          tail,
          last_flight: row.flight,
          message_count: 1,
          corrected_count: row.corrections > 0 ? 1 : 0,
          last_label: row.label,
          last_frequency_hz: row.freqHz,
          last_seen_ms: receivedMs,
          last_seen_utc: receivedUtc,
          recent_sequences: [seq],
        });
      }
    }

    this.stats.sync_candidates += row.corrections > 0 ? 3 : 2;
    this.stats.crc_ok += 1;
    if (row.corrections > 0) this.stats.corrected += 1;
    this.stats.bits += rawBytes * 8 + 192;
  }

  public loadDemoScenario(scenario: AcarsDemoScenario): void {
    this.demoScenario = scenario;
    this.clearData();

    if (!this.demoMode) {
      this.receiverState = 'disconnected';
      this.tuneState = 'not_tuned';
      this.tunedHz = 0;
      return;
    }

    const nowSec = Math.floor(Date.now() / 1000);
    const nowUptimeMs = Math.max(10_000, Date.now() - this.bootMs);

    if (scenario === 'empty') {
      this.receiverState = 'running';
      this.tuneState = 'tuned';
      this.tunedHz = this.requestedHz;
      this.stats = {
        sync_candidates: 7,
        crc_ok: 0,
        corrected: 0,
        crc_rejected: 2,
        framing_rejected: 5,
        overflows: 0,
        bits: 48_200,
        queue_drops: 0,
      };
      return;
    }

    if (scenario === 'disconnected') {
      this.receiverState = 'disconnected';
      this.tuneState = 'not_tuned';
      this.tunedHz = 0;
      return;
    }

    if (scenario === 'paused') {
      this.receiverState = 'paused';
      this.tuneState = 'tuned';
      this.tunedHz = this.requestedHz;
      // Populate first 6 rows paused
      for (let i = 0; i < 6; i++) {
        const row = DEMO_SEED_ROWS[i];
        this.ingestMessage(row, nowSec - row.ageOffsetSec, nowUptimeMs - row.ageOffsetSec * 1000, 'demo');
      }
      this.stats.crc_rejected = 2;
      this.stats.framing_rejected = 4;
      return;
    }

    this.receiverState = 'running';
    this.tuneState = 'tuned';
    this.tunedHz = this.requestedHz;

    if (scenario === 'full') {
      // Inject 60 messages to exercise 48-slot ring eviction and 16-aircraft LRU (acars_demo_data.cpp)
      const tailPool = [
        '.N789OR', '.N412AA', '.N926WN', '.N253AK', '.N808DL', '.N614QX',
        '.N37257', '.N505FX', '.N188AA', '.N441DL', '.N612UA', '.N229AS',
        '.N701JB', '.N832NK', '.N904WS', '.N319AC', '.N777BA', '.N540LH',
      ];
      for (let i = 0; i < 60; i++) {
        const base = DEMO_SEED_ROWS[i % DEMO_SEED_ROWS.length];
        const tail = base.tail ? tailPool[i % tailPool.length] : '';
        const ageSec = (60 - i) * 18;
        this.ingestMessage(
          {
            ...base,
            tail,
            corrections: i % 5 === 0 ? 1 : i % 11 === 0 ? 2 : 0,
          },
          nowSec - ageSec,
          Math.max(5_000, nowUptimeMs - ageSec * 1000),
          'demo',
        );
      }
      this.stats.crc_rejected = 14;
      this.stats.framing_rejected = 31;
      this.stats.overflows = 0;
      this.stats.queue_drops = 0;
      return;
    }

    const useClock = scenario !== 'no_time';
    for (const row of DEMO_SEED_ROWS) {
      const rxMs = Math.max(4_000, nowUptimeMs - row.ageOffsetSec * 1000);
      this.ingestMessage(row, useClock ? nowSec - row.ageOffsetSec : 0, rxMs, 'demo');
    }
    this.stats.crc_rejected = 4;
    this.stats.framing_rejected = 9;
    this.stats.overflows = 0;
    this.stats.queue_drops = 0;
  }

  public applyCommand(action: string, value?: number | string | boolean): boolean {
    switch (action) {
      case 'set_region': {
        const valid = ACARS_REGIONS.find((r) => r.id === value);
        if (!valid) return false;
        this.region = valid.id;
        this.presetIndex = 0;
        this.customFrequencyActive = false;
        this.requestedHz = valid.presets[0].frequency_hz;
        this.syncTuneForDemo();
        return true;
      }
      case 'cycle_region': {
        const idx = ACARS_REGIONS.findIndex((r) => r.id === this.region);
        const next = ACARS_REGIONS[(idx + 1) % ACARS_REGIONS.length];
        this.region = next.id;
        this.presetIndex = 0;
        this.customFrequencyActive = false;
        this.requestedHz = next.presets[0].frequency_hz;
        this.syncTuneForDemo();
        return true;
      }
      case 'set_preset': {
        const idx = Number(value);
        const reg = getAcarsRegion(this.region);
        if (!Number.isInteger(idx) || idx < 0 || idx >= reg.presets.length) return false;
        this.presetIndex = idx;
        this.customFrequencyActive = false;
        this.requestedHz = reg.presets[idx].frequency_hz;
        this.syncTuneForDemo();
        return true;
      }
      case 'set_custom_frequency': {
        const rawHz = Number(value);
        if (!Number.isFinite(rawHz)) return false;
        const snapped = clampAcarsFrequencyHz(rawHz);
        this.customFrequencyActive = true;
        this.customFrequencyHz = snapped;
        this.requestedHz = snapped;
        this.syncTuneForDemo();
        return true;
      }
      case 'step_custom_frequency': {
        const dir = Number(value);
        if (dir !== 1 && dir !== -1) return false;
        const base = this.customFrequencyActive ? this.customFrequencyHz : this.requestedHz;
        const next = clampAcarsFrequencyHz(base + dir * ACARS_STEP_HZ);
        this.customFrequencyActive = true;
        this.customFrequencyHz = next;
        this.requestedHz = next;
        this.syncTuneForDemo();
        return true;
      }
      case 'clear_custom_frequency': {
        this.customFrequencyActive = false;
        const reg = getAcarsRegion(this.region);
        const preset = reg.presets[this.presetIndex] ?? reg.presets[0];
        this.requestedHz = preset.frequency_hz;
        this.syncTuneForDemo();
        return true;
      }
      case 'set_text_format': {
        if (value !== 'escaped' && value !== 'plain') return false;
        this.textFormat = value;
        return true;
      }
      case 'toggle_text_format': {
        this.textFormat = this.textFormat === 'escaped' ? 'plain' : 'escaped';
        return true;
      }
      case 'set_show_raw_text': {
        this.showRawText = Boolean(value);
        return true;
      }
      case 'toggle_show_raw_text': {
        this.showRawText = !this.showRawText;
        return true;
      }
      case 'set_highlight_corrected': {
        this.highlightCorrected = Boolean(value);
        return true;
      }
      case 'toggle_highlight_corrected': {
        this.highlightCorrected = !this.highlightCorrected;
        return true;
      }
      case 'set_filter': {
        if (value !== 'all' && value !== 'repaired_only') return false;
        this.filter = value;
        return true;
      }
      case 'toggle_filter': {
        this.filter = this.filter === 'all' ? 'repaired_only' : 'all';
        return true;
      }
      case 'set_aircraft_sort': {
        if (value !== 'recent' && value !== 'most_messages') return false;
        this.aircraftSort = value;
        return true;
      }
      case 'toggle_aircraft_sort': {
        this.aircraftSort = this.aircraftSort === 'recent' ? 'most_messages' : 'recent';
        return true;
      }
      case 'set_demo_mode': {
        this.demoMode = Boolean(value);
        this.loadDemoScenario(this.demoScenario);
        return true;
      }
      case 'toggle_demo_mode': {
        this.demoMode = !this.demoMode;
        this.loadDemoScenario(this.demoScenario);
        return true;
      }
      case 'set_demo_scenario': {
        const found = ACARS_DEMO_SCENARIOS.find((s) => s.id === value);
        if (!found) return false;
        this.demoMode = true;
        this.loadDemoScenario(found.id);
        return true;
      }
      case 'cycle_demo_scenario': {
        const idx = ACARS_DEMO_SCENARIOS.findIndex((s) => s.id === this.demoScenario);
        const next = ACARS_DEMO_SCENARIOS[(idx + 1) % ACARS_DEMO_SCENARIOS.length];
        this.demoMode = true;
        this.loadDemoScenario(next.id);
        return true;
      }
      case 'inject_demo_burst': {
        if (!this.demoMode) return false;
        if (this.receiverState === 'disconnected' || this.receiverState === 'paused') return true;
        const base = EXTRA_BURST_POOL[this.burstCursor % EXTRA_BURST_POOL.length];
        this.burstCursor += 1;
        const nowSec = this.demoScenario === 'no_time' ? 0 : Math.floor(Date.now() / 1000);
        const nowMs = Math.max(10_000, Date.now() - this.bootMs);
        const useVdl2 = isVdl2Channel(this.requestedHz);
        const row: SeedRow = useVdl2
          ? {
              ...EXTRA_BURST_POOL[3],
              freqHz: this.requestedHz,
            }
          : {
              ...base,
              freqHz: isVdl2Channel(base.freqHz) ? this.requestedHz : this.requestedHz,
            };
        this.ingestMessage(row, nowSec, nowMs, 'demo');
        return true;
      }
      case 'reset_defaults': {
        this.demoMode = true;
        this.region = 'north_america';
        this.presetIndex = 0;
        this.customFrequencyActive = false;
        this.customFrequencyHz = 131_550_000;
        this.requestedHz = 131_550_000;
        this.textFormat = 'escaped';
        this.showRawText = true;
        this.highlightCorrected = true;
        this.filter = 'all';
        this.aircraftSort = 'recent';
        this.loadDemoScenario('mixed');
        return true;
      }
      default:
        return false;
    }
  }

  private syncTuneForDemo(): void {
    if (!this.demoMode || this.demoScenario === 'disconnected') {
      this.tuneState = 'not_tuned';
      this.tunedHz = 0;
    } else {
      this.tuneState = 'tuned';
      this.tunedHz = this.requestedHz;
    }
  }

  public getStatePayload(): AcarsPreviewState {
    const aircraft = Array.from(this.aircraftMap.values()).sort((a, b) => {
      if (this.aircraftSort === 'most_messages') {
        if (b.message_count !== a.message_count) return b.message_count - a.message_count;
      }
      return b.last_seen_ms - a.last_seen_ms;
    });

    const channelCountsObj: Record<string, number> = {};
    for (const [hz, count] of this.channelCounts.entries()) {
      channelCountsObj[String(hz)] = count;
    }

    const tailSet = new Set<string>();
    const labelSet = new Set<string>();
    for (const m of this.messages) {
      if (m.tail) tailSet.add(m.tail);
      if (m.label) labelSet.add(m.label);
    }

    return {
      simulated: true,
      receive_only: true,
      demo_mode: this.demoMode,
      demo_scenario: this.demoScenario,
      receiver_state: this.receiverState,
      tune_state: this.tuneState,
      capabilities: {
        live_reception: false, // Preview server has no RTL-SDR ACARS hardware runtime
        multi_channel: false,
        archive_http: false,
        signal_diagnostics: false,
        vdl2_acars: true, // Native Tab5 acars_receiver.cpp supports VDL2 AVLC ACARS extraction on 136.725-136.975 MHz
        cpdlc_decoded: false,
        hfdl_supported: false,
        adsb_correlation: false,
      },
      region: this.region,
      preset_index: this.presetIndex,
      custom_frequency_active: this.customFrequencyActive,
      custom_frequency_hz: this.customFrequencyHz,
      requested_hz: this.requestedHz,
      tuned_hz: this.tunedHz,
      vdl2_active: isVdl2Channel(this.requestedHz),
      preferences: {
        region: this.region,
        text_format: this.textFormat,
        show_raw_text: this.showRawText,
        highlight_corrected: this.highlightCorrected,
        filter: this.filter,
        aircraft_sort: this.aircraftSort,
      },
      history_capacity: ACARS_HISTORY_CAPACITY,
      aircraft_capacity: ACARS_AIRCRAFT_TABLE,
      messages_total: this.messagesTotal,
      evictions: this.evictions,
      stats: { ...this.stats },
      channel_counts: channelCountsObj,
      messages: this.messages,
      aircraft,
      available_tails: Array.from(tailSet).sort(),
      available_labels: Array.from(labelSet).sort(),
    };
  }
}

export { ACARS_MIN_HZ, ACARS_MAX_HZ, ACARS_STEP_HZ };
