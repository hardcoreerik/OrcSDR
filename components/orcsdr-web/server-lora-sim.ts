// Simulated LoRa / Meshtastic LongFast passive RX backend for AI Studio preview.
// Faithfully mirrors:
//   - apps/orcsdr-tab5/ui/lora_channel_control.hpp / .cpp (exact 24 regions + slot math)
//   - apps/orcsdr-tab5/ui/lora_dashboard.hpp / .cpp (nodes, events, survey, IQ capture, RF health)
//   - apps/orcsdr-tab5/ui/lora_packet_log.cpp (exact 18-column CSV export + formula neutralization)
//
// Protocol honesty: Meshtastic LongFast (SF11, BW 250 kHz) passive RX ONLY.
// No MeshCore support exists in firmware and no transmit (TX) path exists.

export interface LoraRegionPlan {
  code: string;
  start_hz: number;
  end_hz: number;
}

export const LORA_LONGFAST_BW_HZ = 250000;
export const LORA_BAND_SCAN_SPANS = 14;
export const LORA_BAND_SCAN_DWELL_MS = 750;
export const LORA_MAX_NODES = 16;
export const LORA_MAX_EVENTS = 16;

// Verbatim from apps/orcsdr-tab5/ui/lora_channel_control.cpp lines 15-28
export const LORA_REGIONS: LoraRegionPlan[] = [
  { code: 'US', start_hz: 902000000, end_hz: 928000000 },
  { code: 'EU_433', start_hz: 433000000, end_hz: 434000000 },
  { code: 'EU_868', start_hz: 869400000, end_hz: 869650000 },
  { code: 'CN', start_hz: 470000000, end_hz: 510000000 },
  { code: 'JP', start_hz: 920500000, end_hz: 923500000 },
  { code: 'ANZ', start_hz: 915000000, end_hz: 928000000 },
  { code: 'ANZ_433', start_hz: 433050000, end_hz: 434790000 },
  { code: 'RU', start_hz: 868700000, end_hz: 869200000 },
  { code: 'KR', start_hz: 920000000, end_hz: 923000000 },
  { code: 'TW', start_hz: 920000000, end_hz: 925000000 },
  { code: 'IN', start_hz: 865000000, end_hz: 867000000 },
  { code: 'NZ_865', start_hz: 864000000, end_hz: 868000000 },
  { code: 'TH', start_hz: 920000000, end_hz: 925000000 },
  { code: 'UA_433', start_hz: 433000000, end_hz: 434700000 },
  { code: 'MY_433', start_hz: 433000000, end_hz: 435000000 },
  { code: 'MY_919', start_hz: 919000000, end_hz: 924000000 },
  { code: 'SG_923', start_hz: 917000000, end_hz: 925000000 },
  { code: 'PH_433', start_hz: 433000000, end_hz: 434700000 },
  { code: 'PH_868', start_hz: 868000000, end_hz: 869400000 },
  { code: 'PH_915', start_hz: 915000000, end_hz: 918000000 },
  { code: 'KZ_433', start_hz: 433075000, end_hz: 434775000 },
  { code: 'KZ_863', start_hz: 863000000, end_hz: 868000000 },
  { code: 'NP_865', start_hz: 865000000, end_hz: 868000000 },
  { code: 'BR_902', start_hz: 902000000, end_hz: 907500000 },
];

function djb2LongFast(): number {
  let hash = 5381 >>> 0;
  const s = 'LongFast';
  for (let i = 0; i < s.length; i++) {
    hash = (Math.imul(hash, 33) + s.charCodeAt(i)) >>> 0;
  }
  return hash >>> 0;
}

const LONGFAST_HASH = djb2LongFast();

export function loraSlotCount(regionIndex: number): number {
  const plan = LORA_REGIONS[Math.max(0, Math.min(regionIndex, LORA_REGIONS.length - 1))];
  return Math.floor((plan.end_hz - plan.start_hz) / LORA_LONGFAST_BW_HZ);
}

export function loraDefaultSlot(regionIndex: number): number {
  const count = loraSlotCount(regionIndex);
  return count === 0 ? 0 : (LONGFAST_HASH % count) + 1;
}

export function loraFrequencyHz(regionIndex: number, slot: number): number {
  const plan = LORA_REGIONS[Math.max(0, Math.min(regionIndex, LORA_REGIONS.length - 1))];
  const count = loraSlotCount(regionIndex);
  const clamped = Math.max(1, Math.min(slot, count));
  return plan.start_hz + Math.floor(LORA_LONGFAST_BW_HZ / 2) + (clamped - 1) * LORA_LONGFAST_BW_HZ;
}

export function loraSlotForFrequency(regionIndex: number, frequencyHz: number): number {
  const first = loraFrequencyHz(regionIndex, 1);
  if (frequencyHz < first) return 0;
  const offset = frequencyHz - first;
  if (offset % LORA_LONGFAST_BW_HZ !== 0) return 0;
  const slot = Math.floor(offset / LORA_LONGFAST_BW_HZ) + 1;
  return slot <= loraSlotCount(regionIndex) ? slot : 0;
}

export interface LoraSimNode {
  id: number;
  name: string;
  short_name: string;
  long_name: string;
  role: string;
  latitude: number;
  longitude: number;
  altitude_m: number;
  has_position: boolean;
  has_hops: boolean;
  hops: number;
  has_battery: boolean;
  battery_percent: number;
  signal_dbfs: number;
  snr_db: number;
  last_seen_ms: number;
  from_history: boolean;
  favorite: boolean;
}

export interface LoraSimEvent {
  uid: number;
  sender_id: number;
  destination_id: number;
  packet_id: number;
  port: number;
  sender: string;
  short_name: string;
  long_name: string;
  text: string;
  frequency_hz: number;
  latitude_e7: number;
  longitude_e7: number;
  signal_dbfs: number;
  snr_db: number;
  received_ms: number;
  received_utc: number;
  encrypted: boolean;
  verified: boolean;
  from_host: boolean;
}

export interface LoraSurveyReading {
  frequency_hz: number;
  level_dbfs: number;
}

export type LoraIqCaptureState = 'idle' | 'recording' | 'decoding' | 'ready';

const SIM_MESSAGES: Array<{
  nodeId: number;
  port: number;
  text: string;
  encrypted?: boolean;
  snr?: number;
  rssi?: number;
}> = [
  {
    nodeId: 0x9e7b1120,
    port: 1,
    text: 'Ridge solar bank 13.4V — Eugene valley LongFast slot 20 nominal [SIM]',
    snr: 9.2,
    rssi: -68.4,
  },
  {
    nodeId: 0xa4c20f88,
    port: 67,
    text: 'BAT 88% 4.09V CH 11.4% AIR 2.1%',
    snr: 7.5,
    rssi: -74.2,
  },
  {
    nodeId: 0x3d88e214,
    port: 1,
    text: 'Copy Skinner Butte, mobile heading south along River Rd [SIM]',
    snr: 4.8,
    rssi: -82.5,
  },
  {
    nodeId: 0x71f04c9a,
    port: 3,
    text: 'GPS 44.07250, -123.11800',
    snr: 2.1,
    rssi: -88.9,
  },
  {
    nodeId: 0x55b42e09,
    port: 4,
    text: 'NODEINFO',
    snr: 6.4,
    rssi: -78.1,
  },
  {
    nodeId: 0xc0129a55,
    port: 5,
    text: 'ROUTING',
    snr: 5.5,
    rssi: -79.8,
  },
  {
    nodeId: 0x3d88e214,
    port: 70,
    text: 'PORT 70',
    snr: 3.0,
    rssi: -86.2,
  },
  {
    nodeId: 0x4b9912fe,
    port: 0,
    text: 'ENCRYPTED FRAME',
    encrypted: true,
    snr: -1.8,
    rssi: -96.4,
  },
  {
    nodeId: 0x88a07f31,
    port: 1,
    text: 'Handheld check-in, no GPS fix indoors yet [SIM]',
    snr: 1.4,
    rssi: -91.3,
  },
];

// Exact formula-injection neutralization from apps/orcsdr-tab5/ui/lora_packet_log.cpp:89-99
function escapeCsvText(value: string): string {
  const needsPrefix = value.length > 0 && '=+-@\t\r'.includes(value[0]);
  const safe = needsPrefix ? `'${value}` : value;
  return `"${safe.replace(/"/g, '""')}"`;
}

export class LoraPreviewSimulator {
  private readonly startMs: number;
  private readonly onTune: (hz: number) => void;

  private regionIndex = 0; // US
  private slot: number;
  private frequencyHz: number;
  private persisted = false;

  private monitoring = true;
  private nativeDecoderReady = true;
  private keyLoaded = true;
  private loggingEnabled = false;
  private logStatus = 'EXPORTS RECENT EVENTS';

  private receiverLocationValid = true;
  private receiverLatitude = 44.0521;
  private receiverLongitude = -123.0868;

  private selectedNodeId = 0x9e7b1120;
  private nextEventUid = 1;
  private nextPacketId = 0x3a910001;
  private messageCursor = 0;

  // Counters mirroring lora_dashboard.hpp & lora_native_decoder.hpp
  private decodedFrames = 0;
  private crcOk = 0;
  private encryptedFrames = 0;
  private preamblesDetected = 0;
  private headerFailures = 1;
  private crcFailures = 2;
  private lastCfoHz = 412;
  private usbOverruns = 0;
  private consumerDrops = 0;
  private logDrops = 0;

  // Band survey state mirroring lora_channel_control.cpp
  private scanning = false;
  private surveyNextSpan = 0;
  private surveyTotalSpans = LORA_BAND_SCAN_SPANS;
  private surveyRestoreHz = 0;
  private surveyResults: LoraSurveyReading[] = [];
  private surveyTimer: ReturnType<typeof setTimeout> | null = null;

  // IQ capture state mirroring lora_dashboard.cpp:837-843
  private iqState: LoraIqCaptureState = 'idle';
  private iqTimer: ReturnType<typeof setTimeout> | null = null;
  private iqSampleCount = 0;
  private iqLastStatus = '';

  // Active burst timestamp so /api/spectrum can render realistic LoRa chirp bursts
  private lastBurstMs = 0;

  private nodes: LoraSimNode[] = [];
  private events: LoraSimEvent[] = [];
  private exportBuffer: LoraSimEvent[] = [];

  constructor(onTune: (hz: number) => void) {
    this.startMs = Date.now() - 420_000; // simulate 7 minutes of uptime
    this.onTune = onTune;
    this.slot = loraDefaultSlot(this.regionIndex);
    this.frequencyHz = loraFrequencyHz(this.regionIndex, this.slot);

    this.seedInitialState();

    // Emit periodic simulated Meshtastic packets every 11s while monitoring
    setInterval(() => {
      if (!this.monitoring || this.scanning) return;
      this.emitNextSimulatedPacket();
    }, 11_000);
  }

  private uptimeMs(): number {
    return Math.max(0, Date.now() - this.startMs);
  }

  private seedInitialState(): void {
    const nowUptime = this.uptimeMs();
    const nowUtc = Math.floor(Date.now() / 1000);

    this.nodes = [
      {
        id: 0x9e7b1120,
        name: 'SKNR',
        short_name: 'SKNR',
        long_name: 'Skinner Butte Ridge',
        role: 'ROUTER',
        latitude: 44.0578,
        longitude: -123.0915,
        altitude_m: 210,
        has_position: true,
        has_hops: true,
        hops: 0,
        has_battery: true,
        battery_percent: 96,
        signal_dbfs: -68.4,
        snr_db: 9.2,
        last_seen_ms: nowUptime - 14_000,
        from_history: false,
        favorite: true,
      },
      {
        id: 0xa4c20f88,
        name: 'SPNC',
        short_name: 'SPNC',
        long_name: 'Spencer Butte Relay',
        role: 'ROUTER',
        latitude: 43.9834,
        longitude: -123.0972,
        altitude_m: 626,
        has_position: true,
        has_hops: true,
        hops: 0,
        has_battery: true,
        battery_percent: 88,
        signal_dbfs: -74.2,
        snr_db: 7.5,
        last_seen_ms: nowUptime - 38_000,
        from_history: false,
        favorite: true,
      },
      {
        id: 0x3d88e214,
        name: 'WLMT',
        short_name: 'WLMT',
        long_name: 'Willamette Mobile',
        role: 'CLIENT',
        latitude: 44.0462,
        longitude: -123.0714,
        altitude_m: 132,
        has_position: true,
        has_hops: true,
        hops: 1,
        has_battery: true,
        battery_percent: 74,
        signal_dbfs: -82.5,
        snr_db: 4.8,
        last_seen_ms: nowUptime - 72_000,
        from_history: false,
        favorite: false,
      },
      {
        id: 0x71f04c9a,
        name: 'CASC',
        short_name: 'CASC',
        long_name: 'Cascadia Field',
        role: 'TRACKER',
        latitude: 44.0725,
        longitude: -123.118,
        altitude_m: 145,
        has_position: true,
        has_hops: true,
        hops: 2,
        has_battery: true,
        battery_percent: 61,
        signal_dbfs: -88.9,
        snr_db: 2.1,
        last_seen_ms: nowUptime - 115_000,
        from_history: false,
        favorite: false,
      },
      {
        id: 0xc0129a55,
        name: 'EMRL',
        short_name: 'EMRL',
        long_name: 'Emerald Base',
        role: 'CLIENT',
        latitude: 44.0348,
        longitude: -123.1244,
        altitude_m: 138,
        has_position: true,
        has_hops: true,
        hops: 1,
        has_battery: true,
        battery_percent: 100,
        signal_dbfs: -79.8,
        snr_db: 5.5,
        last_seen_ms: nowUptime - 165_000,
        from_history: false,
        favorite: false,
      },
      {
        id: 0x55b42e09,
        name: 'COBG',
        short_name: 'COBG',
        long_name: 'Coburg Hills',
        role: 'ROUTER',
        latitude: 44.119,
        longitude: -123.049,
        altitude_m: 340,
        has_position: true,
        has_hops: true,
        hops: 1,
        has_battery: true,
        battery_percent: 83,
        signal_dbfs: -78.1,
        snr_db: 6.4,
        last_seen_ms: nowUptime - 210_000,
        from_history: false,
        favorite: false,
      },
      {
        id: 0x88a07f31,
        name: 'ORCP',
        short_name: 'ORCP',
        long_name: 'Orc Field Portable',
        role: 'CLIENT_MUTE',
        latitude: 0,
        longitude: 0,
        altitude_m: 0,
        has_position: false,
        has_hops: true,
        hops: 2,
        has_battery: true,
        battery_percent: 42,
        signal_dbfs: -91.3,
        snr_db: 1.4,
        last_seen_ms: nowUptime - 260_000,
        from_history: false,
        favorite: false,
      },
      {
        id: 0x1f44b8d0,
        name: 'P4BX',
        short_name: 'P4BX',
        long_name: 'Saved Archive Node',
        role: 'CLIENT',
        latitude: 44.0912,
        longitude: -123.164,
        altitude_m: 128,
        has_position: true,
        has_hops: true,
        hops: 3,
        has_battery: true,
        battery_percent: 54,
        signal_dbfs: -94.0,
        snr_db: -0.5,
        last_seen_ms: 0,
        from_history: true,
        favorite: false,
      },
    ];

    const seedEvents: Array<{
      ageSec: number;
      senderId: number;
      destId: number;
      port: number;
      text: string;
      encrypted: boolean;
      verified: boolean;
      rssi: number;
      snr: number;
    }> = [
      {
        ageSec: 14,
        senderId: 0x9e7b1120,
        destId: 0xffffffff,
        port: 1,
        text: 'Radio check from Skinner Butte ridge — LongFast slot 20 clear [SIM]',
        encrypted: false,
        verified: true,
        rssi: -68.4,
        snr: 9.2,
      },
      {
        ageSec: 38,
        senderId: 0xa4c20f88,
        destId: 0xffffffff,
        port: 67,
        text: 'BAT 88% 4.09V CH 11.4% AIR 2.1%',
        encrypted: false,
        verified: true,
        rssi: -74.2,
        snr: 7.5,
      },
      {
        ageSec: 65,
        senderId: 0x4b9912fe,
        destId: 0xffffffff,
        port: 0,
        text: 'ENCRYPTED FRAME',
        encrypted: true,
        verified: false,
        rssi: -96.4,
        snr: -1.8,
      },
      {
        ageSec: 72,
        senderId: 0x3d88e214,
        destId: 0xffffffff,
        port: 1,
        text: 'Mobile copy from Willamette path, heading north [SIM]',
        encrypted: false,
        verified: true,
        rssi: -82.5,
        snr: 4.8,
      },
      {
        ageSec: 115,
        senderId: 0x71f04c9a,
        destId: 0xffffffff,
        port: 3,
        text: 'GPS 44.07250, -123.11800',
        encrypted: false,
        verified: true,
        rssi: -88.9,
        snr: 2.1,
      },
      {
        ageSec: 142,
        senderId: 0x3d88e214,
        destId: 0x9e7b1120,
        port: 70,
        text: 'PORT 70',
        encrypted: false,
        verified: true,
        rssi: -85.4,
        snr: 3.1,
      },
      {
        ageSec: 165,
        senderId: 0xc0129a55,
        destId: 0x9e7b1120,
        port: 5,
        text: 'ROUTING',
        encrypted: false,
        verified: true,
        rssi: -79.8,
        snr: 5.5,
      },
      {
        ageSec: 210,
        senderId: 0x55b42e09,
        destId: 0xffffffff,
        port: 4,
        text: 'NODEINFO',
        encrypted: false,
        verified: true,
        rssi: -78.1,
        snr: 6.4,
      },
    ];

    this.events = [];
    this.exportBuffer = [];
    for (const s of seedEvents) {
      const node = this.nodes.find((n) => n.id === s.senderId);
      const senderLabel = node ? node.name : `!${s.senderId.toString(16).padStart(8, '0')}`;
      const ev: LoraSimEvent = {
        uid: this.nextEventUid++,
        sender_id: s.senderId,
        destination_id: s.destId,
        packet_id: this.nextPacketId++,
        port: s.port,
        sender: senderLabel,
        short_name: node?.short_name ?? '',
        long_name: node?.long_name ?? '',
        text: s.text,
        frequency_hz: this.frequencyHz,
        latitude_e7: node && node.has_position ? Math.round(node.latitude * 1e7) : 0,
        longitude_e7: node && node.has_position ? Math.round(node.longitude * 1e7) : 0,
        signal_dbfs: s.rssi,
        snr_db: s.snr,
        received_ms: Math.max(1000, nowUptime - s.ageSec * 1000),
        received_utc: nowUtc - s.ageSec,
        encrypted: s.encrypted,
        verified: s.verified,
        from_host: false,
      };
      this.events.push(ev);
      this.exportBuffer.push(ev);
      this.decodedFrames++;
      this.crcOk++;
      this.preamblesDetected++;
      if (s.encrypted) this.encryptedFrames++;
    }
    this.preamblesDetected += 4;
    this.lastBurstMs = Date.now() - 4000;
  }

  public getFrequencyHz(): number {
    return this.frequencyHz;
  }

  public isBurstActive(nowMs: number): boolean {
    return this.monitoring && nowMs - this.lastBurstMs < 1800;
  }

  public syncExternalFrequency(hz: number): void {
    // If user tunes via /api/action tune=<hz>, check if it matches a slot in current region
    const matchedSlot = loraSlotForFrequency(this.regionIndex, hz);
    if (matchedSlot > 0) {
      this.slot = matchedSlot;
    }
    this.frequencyHz = hz;
  }

  private pushEvent(ev: LoraSimEvent): void {
    this.events.unshift(ev);
    if (this.events.length > LORA_MAX_EVENTS) {
      this.events.length = LORA_MAX_EVENTS;
    }
    this.exportBuffer.unshift(ev);
    if (this.exportBuffer.length > 64) {
      this.exportBuffer.length = 64;
    }
    this.lastBurstMs = Date.now();
  }

  private emitNextSimulatedPacket(forceEncrypted = false): void {
    const sample = forceEncrypted
      ? {
          nodeId: 0x4b9912fe,
          port: 0,
          text: 'ENCRYPTED FRAME',
          encrypted: true,
          snr: Number((-2.5 + Math.random() * 2.2).toFixed(1)),
          rssi: Number((-97.5 + Math.random() * 5).toFixed(1)),
        }
      : SIM_MESSAGES[this.messageCursor++ % SIM_MESSAGES.length];

    const isEncrypted = Boolean(sample.encrypted) || !this.keyLoaded;
    const node = this.nodes.find((n) => n.id === sample.nodeId);
    const nowUptime = this.uptimeMs();
    const nowUtc = Math.floor(Date.now() / 1000);
    const rssi = Number(((sample.rssi ?? -82) + (Math.random() - 0.5) * 2.4).toFixed(1));
    const snr = Number(((sample.snr ?? 4.5) + (Math.random() - 0.5) * 1.2).toFixed(1));

    if (node && !isEncrypted) {
      node.last_seen_ms = nowUptime;
      node.from_history = false;
      node.signal_dbfs = rssi;
      node.snr_db = snr;
      // Gently drift mobile/tracker nodes slightly within Eugene
      if (node.role === 'TRACKER' || node.id === 0x3d88e214) {
        node.latitude = Number((node.latitude + (Math.random() - 0.5) * 0.0018).toFixed(5));
        node.longitude = Number((node.longitude + (Math.random() - 0.5) * 0.0022).toFixed(5));
      }
      // Re-sort active nodes by recency while preserving favorites clarity
      this.nodes.sort((a, b) => {
        if (a.from_history !== b.from_history) return a.from_history ? 1 : -1;
        return b.last_seen_ms - a.last_seen_ms;
      });
    }

    const senderLabel = node
      ? node.name
      : `!${sample.nodeId.toString(16).padStart(8, '0')}`;

    const text = isEncrypted
      ? 'ENCRYPTED FRAME'
      : sample.port === 3 && node && node.has_position
        ? `GPS ${node.latitude.toFixed(5)}, ${node.longitude.toFixed(5)}`
        : sample.text;

    const ev: LoraSimEvent = {
      uid: this.nextEventUid++,
      sender_id: sample.nodeId,
      destination_id: sample.port === 5 || sample.port === 70 ? 0x9e7b1120 : 0xffffffff,
      packet_id: this.nextPacketId++,
      port: isEncrypted ? 0 : sample.port,
      sender: senderLabel,
      short_name: node?.short_name ?? '',
      long_name: node?.long_name ?? '',
      text,
      frequency_hz: this.frequencyHz,
      latitude_e7: node && node.has_position ? Math.round(node.latitude * 1e7) : 0,
      longitude_e7: node && node.has_position ? Math.round(node.longitude * 1e7) : 0,
      signal_dbfs: rssi,
      snr_db: snr,
      received_ms: nowUptime,
      received_utc: nowUtc,
      encrypted: isEncrypted,
      verified: !isEncrypted,
      from_host: false,
    };

    this.pushEvent(ev);
    this.decodedFrames++;
    this.crcOk++;
    this.preamblesDetected++;
    this.lastCfoHz = Math.round(280 + (Math.random() - 0.5) * 420);
    if (isEncrypted) {
      this.encryptedFrames++;
    }
    if (this.loggingEnabled) {
      this.logStatus = `LOGGED ${this.exportBuffer.length} PKTS (SIM)`;
    }
  }

  private setRegionSlot(regionIndex: number, slot: number): void {
    const idx = ((regionIndex % LORA_REGIONS.length) + LORA_REGIONS.length) % LORA_REGIONS.length;
    const count = loraSlotCount(idx);
    const nextSlot = slot <= 0 ? loraDefaultSlot(idx) : Math.max(1, Math.min(slot, count));
    this.regionIndex = idx;
    this.slot = nextSlot;
    this.frequencyHz = loraFrequencyHz(idx, nextSlot);
    this.persisted = true;
    this.onTune(this.frequencyHz);
  }

  private cancelScan(restore: boolean): void {
    if (this.surveyTimer) {
      clearTimeout(this.surveyTimer);
      this.surveyTimer = null;
    }
    this.scanning = false;
    if (restore && this.surveyRestoreHz > 0) {
      this.frequencyHz = this.surveyRestoreHz;
      this.onTune(this.frequencyHz);
    }
  }

  private startBandScan(): void {
    const plan = LORA_REGIONS[this.regionIndex];
    const spanHz = 960000;
    const bandWidth = plan.end_hz - plan.start_hz;
    const totalSpans = Math.max(
      1,
      Math.min(LORA_BAND_SCAN_SPANS, Math.ceil(bandWidth / spanHz)),
    );

    this.scanning = true;
    this.surveyNextSpan = 0;
    this.surveyTotalSpans = totalSpans;
    this.surveyRestoreHz = this.frequencyHz;
    this.surveyResults = [];

    const defaultFreq = loraFrequencyHz(this.regionIndex, loraDefaultSlot(this.regionIndex));

    const step = () => {
      if (!this.scanning) return;
      if (this.surveyNextSpan >= this.surveyTotalSpans) {
        this.cancelScan(true);
        return;
      }

      const centerHz = Math.min(
        plan.end_hz - Math.floor(LORA_LONGFAST_BW_HZ / 2),
        plan.start_hz + Math.floor(spanHz / 2) + this.surveyNextSpan * spanHz,
      );
      this.frequencyHz = centerHz;
      this.onTune(centerHz);

      // Simulate realistic relative RF energy (strongest near Meshtastic default slot)
      const distMHz = Math.abs(centerHz - defaultFreq) / 1e6;
      const baseLevel =
        distMHz < 0.7
          ? -24.5 + (Math.random() - 0.5) * 3.0
          : distMHz < 3.0
            ? -38.0 + (Math.random() - 0.5) * 6.0
            : -48.5 + (Math.random() - 0.5) * 9.0;

      this.surveyResults.push({
        frequency_hz: centerHz,
        level_dbfs: Number(baseLevel.toFixed(1)),
      });
      this.surveyResults.sort((a, b) => b.level_dbfs - a.level_dbfs);

      this.surveyNextSpan++;
      this.surveyTimer = setTimeout(step, LORA_BAND_SCAN_DWELL_MS);
    };

    step();
  }

  private handleIqToggle(): void {
    if (this.iqState === 'idle') {
      this.iqState = 'recording';
      this.iqLastStatus = 'CAPTURING 250k IQ BURST (SIM)';
      if (this.iqTimer) clearTimeout(this.iqTimer);
      this.iqTimer = setTimeout(() => {
        this.iqState = 'decoding';
        this.iqLastStatus = 'RUNNING NATIVE SF11 DEMOD (SIM)';
        this.iqTimer = setTimeout(() => {
          this.iqState = 'ready';
          this.iqSampleCount = 1_920_000;
          this.iqLastStatus = 'IQ BUFFER READY — PRESS SAVE IQ';
          this.emitNextSimulatedPacket(false);
        }, 1500);
      }, 2400);
      return;
    }
    if (this.iqState === 'ready') {
      this.iqState = 'idle';
      this.iqLastStatus = 'IQ SNAPSHOT MARKED SAVED (SIM)';
      this.logStatus = 'IQ SAVED TO /orcsdr (SIM)';
      return;
    }
    // Cancel active capture/decode if clicked mid-flight
    if (this.iqTimer) {
      clearTimeout(this.iqTimer);
      this.iqTimer = null;
    }
    this.iqState = 'idle';
    this.iqLastStatus = 'IQ CAPTURE CANCELLED';
  }

  public buildCsvExport(): string {
    const header =
      'uptime_ms,wallclock_valid,wallclock_source,received_utc,frequency_hz,from,to,packet_id,port,snr_tenths,signal_tenths,latitude_e7,longitude_e7,text,short_name,long_name,encrypted,from_host\n';
    const rows = this.exportBuffer.map((ev) => {
      const dest =
        ev.destination_id === 0xffffffff
          ? 'broadcast'
          : `!${ev.destination_id.toString(16).padStart(8, '0')}`;
      const from = `!${ev.sender_id.toString(16).padStart(8, '0')}`;
      const pid = ev.packet_id.toString(16).padStart(8, '0');
      const snrTenths = Math.round(ev.snr_db * 10);
      const sigTenths = Math.round(ev.signal_dbfs * 10);
      const wallValid = ev.received_utc > 0 ? 1 : 0;
      const wallSource = ev.received_utc > 0 ? 'rtc' : 'none';
      return (
        `${Math.round(ev.received_ms)},${wallValid},${wallSource},${Math.round(ev.received_utc)},` +
        `${Math.round(ev.frequency_hz)},${from},${dest},${pid},${ev.port},${snrTenths},${sigTenths},` +
        `${Math.round(ev.latitude_e7)},${Math.round(ev.longitude_e7)},` +
        `${escapeCsvText(ev.text)},${escapeCsvText(ev.short_name)},${escapeCsvText(ev.long_name)},` +
        `${ev.encrypted ? 1 : 0},${ev.from_host ? 1 : 0}`
      );
    });
    return header + rows.join('\n') + (rows.length > 0 ? '\n' : '');
  }

  public applyCommand(action: string, value?: number | string | boolean): boolean {
    switch (action) {
      case 'region_prev':
        if (this.scanning) this.cancelScan(false);
        this.setRegionSlot(this.regionIndex - 1, 0);
        return true;
      case 'region_next':
        if (this.scanning) this.cancelScan(false);
        this.setRegionSlot(this.regionIndex + 1, 0);
        return true;
      case 'region_select': {
        if (this.scanning) this.cancelScan(false);
        let idx = -1;
        if (typeof value === 'number') {
          idx = value;
        } else if (typeof value === 'string') {
          idx = LORA_REGIONS.findIndex((r) => r.code === value);
        }
        if (idx < 0 || idx >= LORA_REGIONS.length) return false;
        this.setRegionSlot(idx, 0);
        return true;
      }
      case 'slot_prev': {
        if (this.scanning) this.cancelScan(false);
        const count = loraSlotCount(this.regionIndex);
        const nextSlot = this.slot <= 1 ? count : this.slot - 1;
        this.setRegionSlot(this.regionIndex, nextSlot);
        return true;
      }
      case 'slot_next': {
        if (this.scanning) this.cancelScan(false);
        const count = loraSlotCount(this.regionIndex);
        const nextSlot = this.slot >= count ? 1 : this.slot + 1;
        this.setRegionSlot(this.regionIndex, nextSlot);
        return true;
      }
      case 'slot_select': {
        if (typeof value !== 'number' || !Number.isFinite(value)) return false;
        if (this.scanning) this.cancelScan(false);
        this.setRegionSlot(this.regionIndex, Math.round(value));
        return true;
      }
      case 'slot_default':
        if (this.scanning) this.cancelScan(false);
        this.setRegionSlot(this.regionIndex, loraDefaultSlot(this.regionIndex));
        return true;
      case 'scan_toggle':
        if (this.scanning) {
          this.cancelScan(true);
        } else {
          this.startBandScan();
        }
        return true;
      case 'record_iq_toggle':
        this.handleIqToggle();
        return true;
      case 'logging_toggle':
        this.loggingEnabled = !this.loggingEnabled;
        this.logStatus = this.loggingEnabled
          ? 'SD LOG ACTIVE (SIMULATED)'
          : 'EXPORTS RECENT EVENTS';
        return true;
      case 'select_node':
        if (typeof value !== 'number') return false;
        if (this.nodes.some((n) => n.id === value)) {
          this.selectedNodeId = value;
          return true;
        }
        return false;
      case 'toggle_favorite': {
        const targetId = typeof value === 'number' ? value : this.selectedNodeId;
        const node = this.nodes.find((n) => n.id === targetId);
        if (!node) return false;
        node.favorite = !node.favorite;
        return true;
      }
      case 'clear_events':
        this.events = [];
        this.logStatus = 'EVENTS CLEARED';
        return true;
      case 'export_log':
        this.logStatus =
          this.exportBuffer.length > 0
            ? `EXPORTED ${this.exportBuffer.length} ROWS (CSV)`
            : 'NO LOG RECORDS TO EXPORT';
        return true;
      case 'toggle_monitoring':
        this.monitoring = !this.monitoring;
        return true;
      case 'toggle_key_loaded':
        this.keyLoaded = !this.keyLoaded;
        return true;
      case 'toggle_receiver_location':
        this.receiverLocationValid = !this.receiverLocationValid;
        return true;
      case 'trigger_packet':
        this.emitNextSimulatedPacket(false);
        return true;
      case 'trigger_encrypted':
        this.emitNextSimulatedPacket(true);
        return true;
      default:
        return false;
    }
  }

  public getStatePayload(): Record<string, unknown> {
    const plan = LORA_REGIONS[this.regionIndex];
    const slotCount = loraSlotCount(this.regionIndex);
    const defaultSlot = loraDefaultSlot(this.regionIndex);

    return {
      uptime_ms: this.uptimeMs(),
      region_index: this.regionIndex,
      region_code: plan.code,
      region_start_hz: plan.start_hz,
      region_end_hz: plan.end_hz,
      slot: this.slot,
      slot_count: slotCount,
      default_slot: defaultSlot,
      frequency_hz: this.frequencyHz,
      bandwidth_hz: LORA_LONGFAST_BW_HZ,
      spreading_factor: 11,
      persisted: this.persisted,
      monitoring: this.monitoring,
      native_decoder_ready: this.nativeDecoderReady,
      key_loaded: this.keyLoaded,
      logging_enabled: this.loggingEnabled,
      log_status: this.logStatus,
      iq_state: this.iqState,
      iq_sample_count: this.iqSampleCount,
      iq_last_status: this.iqLastStatus,
      scanning: this.scanning,
      survey_progress: this.surveyNextSpan,
      survey_total: this.surveyTotalSpans,
      survey_results: this.surveyResults,
      receiver_location_valid: this.receiverLocationValid,
      receiver_latitude: this.receiverLatitude,
      receiver_longitude: this.receiverLongitude,
      selected_node_id: this.selectedNodeId,
      decoded_frames: this.decodedFrames,
      crc_ok: this.crcOk,
      encrypted_frames: this.encryptedFrames,
      preambles_detected: this.preamblesDetected,
      header_failures: this.headerFailures,
      crc_failures: this.crcFailures,
      last_cfo_hz: this.lastCfoHz,
      usb_overruns: this.usbOverruns,
      consumer_drops: this.consumerDrops,
      log_drops: this.logDrops,
      nodes: this.nodes,
      events: this.events,
      export_count: this.exportBuffer.length,
    };
  }
}
