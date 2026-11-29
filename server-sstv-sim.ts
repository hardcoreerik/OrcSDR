// Preview-only SSTV 14-mode receive simulator mirroring:
// - apps/orcsdr-tab5/ui/sstv_dashboard.hpp & sstv_dashboard.cpp
// - apps/orcsdr-tab5/ui/sstv_app.cpp & sstv_receiver.hpp
// - apps/orcsdr-tab5/ui/sstv_modes.cpp, sstv_status.cpp, sstv_tune.cpp
// - apps/orcsdr-tab5/ui/sstv_export.hpp & sstv_export.cpp (64-px 24-bit BMP & JSON)
// - apps/orcsdr-tab5/ui/sstv_archive.hpp & sstv_audio_scope.hpp
//
// NOTE: Strictly for AI Studio preview simulation. Never represented as live RF reception.

import fs from 'node:fs';
import path from 'node:path';

export interface SstvModeSpecPayload {
  ordinal: number;
  id: string;
  name: string;
  vis: number;
  width: number;
  height: number;
  line_ms: number;
  family: 'Robot' | 'Martin' | 'Scottie' | 'PD';
}

export const SSTV_MODES: SstvModeSpecPayload[] = [
  { ordinal: 1, id: 'robot36', name: 'ROBOT 36', vis: 8, width: 320, height: 240, line_ms: 150.0, family: 'Robot' },
  { ordinal: 2, id: 'robot72', name: 'ROBOT 72', vis: 12, width: 320, height: 240, line_ms: 300.0, family: 'Robot' },
  { ordinal: 3, id: 'martin_m1', name: 'MARTIN M1', vis: 44, width: 320, height: 256, line_ms: 446.4, family: 'Martin' },
  { ordinal: 4, id: 'martin_m2', name: 'MARTIN M2', vis: 40, width: 320, height: 256, line_ms: 226.8, family: 'Martin' },
  { ordinal: 5, id: 'scottie_s1', name: 'SCOTTIE S1', vis: 60, width: 320, height: 256, line_ms: 428.2, family: 'Scottie' },
  { ordinal: 6, id: 'scottie_s2', name: 'SCOTTIE S2', vis: 56, width: 320, height: 256, line_ms: 277.7, family: 'Scottie' },
  { ordinal: 7, id: 'scottie_dx', name: 'SCOTTIE DX', vis: 76, width: 320, height: 256, line_ms: 1050.3, family: 'Scottie' },
  { ordinal: 8, id: 'pd50', name: 'PD 50', vis: 93, width: 320, height: 256, line_ms: 388.2, family: 'PD' },
  { ordinal: 9, id: 'pd90', name: 'PD 90', vis: 99, width: 320, height: 256, line_ms: 703.0, family: 'PD' },
  { ordinal: 10, id: 'pd120', name: 'PD 120', vis: 95, width: 640, height: 496, line_ms: 508.5, family: 'PD' },
  { ordinal: 11, id: 'pd160', name: 'PD 160', vis: 98, width: 512, height: 400, line_ms: 804.4, family: 'PD' },
  { ordinal: 12, id: 'pd180', name: 'PD 180', vis: 96, width: 640, height: 496, line_ms: 754.2, family: 'PD' },
  { ordinal: 13, id: 'pd240', name: 'PD 240', vis: 97, width: 640, height: 496, line_ms: 1000.0, family: 'PD' },
  { ordinal: 14, id: 'pd290', name: 'PD 290', vis: 94, width: 800, height: 616, line_ms: 937.3, family: 'PD' },
];

export interface SstvProfilePayload {
  index: number;
  name: string;
  hz: number;
  usb: boolean;
  description: string;
}

// Exact kProfiles from apps/orcsdr-tab5/ui/sstv_receiver.hpp:32-37
export const SSTV_PROFILES: SstvProfilePayload[] = [
  { index: 0, name: 'HF SSTV', hz: 14_230_000, usb: true, description: '14.230 MHz USB - general amateur SSTV' },
  { index: 1, name: 'ISS SSTV', hz: 145_800_000, usb: false, description: 'ISS event only - verify current ARISS plan' },
  { index: 2, name: 'OREGON NET', hz: 145_290_000, usb: false, description: 'Salem-area SSTV repeater - confirm active net' },
  { index: 3, name: 'ISS UHF', hz: 437_550_000, usb: false, description: 'ARISS UHF SSTV when scheduled - verify before reception' },
  { index: 4, name: 'LAB 145.500', hz: 145_500_000, usb: false, description: 'Bench test: cabled Robot36 source at 145.500 MHz' },
];

// Exact kSteps from apps/orcsdr-tab5/ui/sstv_tune.cpp:9
export const SSTV_STEPS_HZ = [10, 100, 500, 1000, 5000, 12500, 25000] as const;
// Exact kIfWidths from apps/orcsdr-tab5/ui/sstv_app.cpp:50 (0 = radio default 25 kHz)
export const SSTV_IF_WIDTHS_HZ = [0, 100000, 50000, 25000, 16000, 12000, 8000] as const;
export const SSTV_GAIN_STEPS_TENTH_DB = [
  0, 9, 14, 27, 37, 77, 87, 125, 144, 157, 166, 197, 207, 229, 254, 280,
  297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496,
];

export const SSTV_MIN_HZ = 100_000;
export const SSTV_MAX_HZ = 1_700_000_000;
export const SSTV_AUDIO_LOW_HZ = 700;
export const SSTV_AUDIO_HIGH_HZ = 2700;
export const SSTV_AUDIO_BINS = 86;
export const SSTV_AUDIO_ROWS = 48;

export type SstvDemod = 'NFM' | 'USB' | 'LSB';
export type SstvDetection = 'automatic' | 'vis_only' | 'manual';
export type SstvSessionState =
  | 'searching'
  | 'vis_acquisition'
  | 'sync_analysis'
  | 'provisional_lock'
  | 'receiving'
  | 'loss_recovery'
  | 'finalizing'
  | 'ready';
export type SstvIdentification = 'none' | 'vis' | 'sync' | 'manual';
export type SstvEndReason = 'none' | 'complete' | 'sync_lost' | 'new_vis' | 'retune' | 'aborted' | 'captured';
export type SstvSaveState = 'none' | 'pending' | 'saving' | 'saved' | 'failed' | 'skipped';

export interface SstvExportJson {
  none: boolean;
  serial?: number;
  session_id?: number;
  frequency_hz?: number;
  utc_epoch?: number;
  mode?: string;
  width?: number;
  height?: number;
  rows?: number;
  partial?: boolean;
  start_unknown?: boolean;
  vis_code?: number;
  sync_locked?: number;
  sync_missed?: number;
  identification?: string;
  end?: string;
  filename?: string;
  preview_width?: number;
  preview_height?: number;
}

export interface SstvGalleryEntryPayload {
  slot: number;
  serial: number;
  session_id: number;
  frequency_hz: number;
  utc_epoch: number;
  mode_ordinal: number;
  mode_name: string;
  width: number;
  height: number;
  decoded_rows: number;
  partial: boolean;
  start_unknown: boolean;
  identification: SstvIdentification;
  identification_label: string;
  identification_score: number;
  completeness_label: string;
  origin_label: string;
  end_reason: SstvEndReason;
  end_label: string;
  vis_code: number;
  sync_locked: number;
  sync_missed: number;
  save_state: SstvSaveState;
  save_label: string;
  filename: string;
  simulated: true;
}

interface InternalImage {
  serial: number;
  session_id: number;
  frequency_hz: number;
  utc_epoch: number;
  mode: SstvModeSpecPayload;
  width: number;
  height: number;
  decoded_rows: number;
  partial: boolean;
  start_unknown: boolean;
  identification: SstvIdentification;
  identification_score: number;
  end_reason: SstvEndReason;
  vis_code: number;
  sync_locked: number;
  sync_missed: number;
  save_state: SstvSaveState;
  save_error: string;
  filename: string;
  rgb24: Uint8Array;
}

function clamp(v: number, min: number, max: number): number {
  return v < min ? min : v > max ? max : v;
}

export function defaultDemodForHz(hz: number): SstvDemod {
  if (hz < 10_000_000) return 'LSB';
  if (hz < 30_000_000) return 'USB';
  return 'NFM';
}

export function previewHeight(width: number, decodedRows: number): number {
  if (width === 0 || decodedRows === 0) return 0;
  const h = Math.floor((decodedRows * 64 + Math.floor(width / 2)) / width);
  return clamp(h, 1, 64);
}

// Exact 64-pixel-wide 24-bit bottom-up BMP encoder mirroring apps/orcsdr-tab5/ui/sstv_export.cpp:76-124
export function encodePreviewBmp24(
  rgb24: Uint8Array,
  width: number,
  height: number,
  decodedRows: number,
): { bmp: Buffer; previewHeight: number } | null {
  if (width <= 0 || height <= 0 || decodedRows <= 0) return null;
  const rows = Math.min(decodedRows, height);
  const ph = previewHeight(width, rows);
  if (ph === 0) return null;
  const pw = 64;
  const stride = pw * 3; // 192 bytes, exact multiple of 4
  const total = 54 + stride * ph;
  const buf = Buffer.alloc(total);
  buf.write('BM', 0, 'ascii');
  buf.writeUInt32LE(total, 2);
  buf.writeUInt32LE(54, 10);
  buf.writeUInt32LE(40, 14);
  buf.writeUInt32LE(pw, 18);
  buf.writeUInt32LE(ph, 22);
  buf.writeUInt16LE(1, 26);
  buf.writeUInt16LE(24, 28);
  buf.writeUInt32LE(stride * ph, 34);
  buf.writeUInt32LE(2835, 38);
  buf.writeUInt32LE(2835, 42);

  for (let y = 0; y < ph; y++) {
    const y0 = Math.floor((y * rows) / ph);
    const y1 = Math.max(y0 + 1, Math.floor(((y + 1) * rows) / ph));
    const dstRow = 54 + stride * (ph - 1 - y);
    for (let x = 0; x < pw; x++) {
      const x0 = Math.floor((x * width) / pw);
      const x1 = Math.max(x0 + 1, Math.floor(((x + 1) * width) / pw));
      let sr = 0;
      let sg = 0;
      let sb = 0;
      let n = 0;
      for (let sy = y0; sy < y1 && sy < rows; sy++) {
        for (let sx = x0; sx < x1 && sx < width; sx++) {
          const idx = (sy * width + sx) * 3;
          sr += rgb24[idx];
          sg += rgb24[idx + 1];
          sb += rgb24[idx + 2];
          n++;
        }
      }
      if (n === 0) n = 1;
      buf[dstRow + x * 3 + 0] = Math.floor(sb / n);
      buf[dstRow + x * 3 + 1] = Math.floor(sg / n);
      buf[dstRow + x * 3 + 2] = Math.floor(sr / n);
    }
  }
  return { bmp: buf, previewHeight: ph };
}

// Full-resolution 24-bit bottom-up BMP for preview-only canvas & gallery display
export function encodeFullBmp24(
  rgb24: Uint8Array,
  width: number,
  height: number,
  decodedRows: number,
): Buffer {
  const rowBytes = width * 3;
  const stride = (rowBytes + 3) & ~3;
  const total = 54 + stride * height;
  const buf = Buffer.alloc(total);
  buf.write('BM', 0, 'ascii');
  buf.writeUInt32LE(total, 2);
  buf.writeUInt32LE(54, 10);
  buf.writeUInt32LE(40, 14);
  buf.writeUInt32LE(width, 18);
  buf.writeUInt32LE(height, 22);
  buf.writeUInt16LE(1, 26);
  buf.writeUInt16LE(24, 28);
  buf.writeUInt32LE(stride * height, 34);
  buf.writeUInt32LE(2835, 38);
  buf.writeUInt32LE(2835, 42);

  const visibleRows = Math.min(decodedRows, height);
  for (let y = 0; y < visibleRows; y++) {
    const dstRow = 54 + stride * (height - 1 - y);
    const srcRow = y * width * 3;
    for (let x = 0; x < width; x++) {
      buf[dstRow + x * 3 + 0] = rgb24[srcRow + x * 3 + 2]; // B
      buf[dstRow + x * 3 + 1] = rgb24[srcRow + x * 3 + 1]; // G
      buf[dstRow + x * 3 + 2] = rgb24[srcRow + x * 3 + 0]; // R
    }
  }
  return buf;
}

// Synthetic procedural SSTV test cards (clearly synthetic RF-style test imagery)
function generateSyntheticCard(
  width: number,
  height: number,
  variant: 'smpte_horizon' | 'orbital_telemetry' | 'partial_hf' | 'pd_wide',
): Uint8Array {
  const out = new Uint8Array(width * height * 3);
  const bars: Array<[number, number, number]> = [
    [220, 220, 220],
    [224, 210, 32],
    [34, 212, 224],
    [46, 210, 62],
    [214, 52, 214],
    [224, 48, 48],
    [42, 76, 228],
  ];

  for (let y = 0; y < height; y++) {
    const ny = y / Math.max(1, height - 1);
    const scanRipple = Math.sin(y * 0.45) * 6;
    for (let x = 0; x < width; x++) {
      const nx = x / Math.max(1, width - 1);
      const idx = (y * width + x) * 3;
      let r = 10;
      let g = 18;
      let b = 26;

      if (variant === 'smpte_horizon') {
        if (ny < 0.22) {
          const bi = Math.min(bars.length - 1, Math.floor(nx * bars.length));
          [r, g, b] = bars[bi];
        } else if (ny < 0.68) {
          // Synthetic twilight gradient + subtle grid horizon
          const sky = (ny - 0.22) / 0.46;
          r = 18 + sky * 168;
          g = 46 + sky * 92 - Math.abs(nx - 0.5) * 40;
          b = 110 + (1 - sky) * 95;
          const distSun = Math.hypot((nx - 0.52) * 1.4, ny - 0.52);
          if (distSun < 0.11) {
            r = 250;
            g = 215;
            b = 120;
          }
        } else {
          // Synthetic terrain / dark reference band with grayscale ramp
          const ramp = Math.floor(nx * 255);
          if (ny > 0.84) {
            r = ramp;
            g = ramp;
            b = ramp;
          } else {
            const ridge = 0.72 + 0.04 * Math.sin(nx * 14) + 0.025 * Math.cos(nx * 29);
            if (ny < ridge) {
              r = 24;
              g = 62;
              b = 88;
            } else {
              r = 14;
              g = 34;
              b = 26;
            }
          }
        }
      } else if (variant === 'orbital_telemetry') {
        // Synthetic Earth-limb curvature card (ISS SSTV style geometry)
        const limbDist = Math.hypot((nx - 0.5) * 1.35, ny - 1.32);
        if (limbDist < 0.92) {
          // Earth atmosphere & cloud swirls
          const cloud = Math.sin(nx * 18 + ny * 11) * Math.cos(nx * 9 - ny * 14);
          const atmos = clamp((0.92 - limbDist) * 14, 0, 1);
          r = 26 + (cloud > 0.25 ? 165 : 18) * atmos;
          g = 96 + (cloud > 0.25 ? 120 : 54) * atmos;
          b = 175 + (cloud > 0.25 ? 60 : 58) * atmos;
        } else if (limbDist < 0.97) {
          // Thin cyan limb glow
          r = 38;
          g = 175;
          b = 235;
        } else {
          // Deep orbital black with calibration ticks
          r = 6;
          g = 10;
          b = 16;
          if (Math.abs(nx - 0.12) < 0.004 || Math.abs(nx - 0.88) < 0.004) {
            r = 35;
            g = 110;
            b = 140;
          }
        }
        // Top calibration strip
        if (ny < 0.1) {
          const bi = Math.min(bars.length - 1, Math.floor(nx * bars.length));
          [r, g, b] = bars[bi];
        }
      } else if (variant === 'partial_hf') {
        // HF SSTV faded reception with realistic QRN static lines
        const band = Math.floor(nx * 6);
        const qrn = Math.sin(y * 1.7 + x * 0.23) * Math.cos(y * 0.8 - x * 0.11);
        const fade = 0.65 + 0.35 * Math.sin(ny * 9.5);
        r = (40 + band * 34) * fade + (qrn > 0.78 ? 110 : 0);
        g = (110 + Math.sin(nx * 6.28) * 70) * fade + (qrn > 0.78 ? 110 : 0);
        b = (180 - band * 24) * fade + (qrn > 0.78 ? 110 : 0);
      } else {
        // PD 120 high-res color calibration + circular zone plate
        if (ny < 0.16) {
          const bi = Math.min(bars.length - 1, Math.floor(nx * bars.length));
          [r, g, b] = bars[bi];
        } else {
          const cx = nx - 0.5;
          const cy = (ny - 0.56) * (height / width);
          const rad = Math.hypot(cx, cy);
          const ring = 0.5 + 0.5 * Math.cos(rad * 68);
          r = 25 + ring * 90 + nx * 105;
          g = 40 + ring * 130;
          b = 65 + (1 - nx) * 145;
        }
      }

      // Add subtle SSTV demodulation texture
      const grain = ((x * 37 + y * 17) % 11) - 5;
      out[idx] = clamp(Math.round(r + scanRipple * 0.4 + grain), 0, 255);
      out[idx + 1] = clamp(Math.round(g + scanRipple * 0.3 + grain), 0, 255);
      out[idx + 2] = clamp(Math.round(b + grain), 0, 255);
    }
  }
  return out;
}

function endReasonLabel(reason: SstvEndReason): string {
  switch (reason) {
    case 'complete': return 'COMPLETE';
    case 'sync_lost': return 'SYNC LOST';
    case 'new_vis': return 'NEW TRANSMISSION';
    case 'retune': return 'RETUNED';
    case 'aborted': return 'ABORTED';
    case 'captured': return 'CAPTURED LIVE';
    default: return '';
  }
}

function identificationLabel(id: SstvIdentification, vis: number, score: number): string {
  switch (id) {
    case 'vis': return `VIS ${vis}`;
    case 'sync': return `SYNC LIKELY (${score})`;
    case 'manual': return 'MANUAL';
    default: return 'UNIDENTIFIED';
  }
}

function stateName(s: SstvSessionState): string {
  switch (s) {
    case 'searching': return 'SEARCHING';
    case 'vis_acquisition': return 'VIS ACQUISITION';
    case 'sync_analysis': return 'SYNC ANALYSIS';
    case 'provisional_lock': return 'PROVISIONAL LOCK';
    case 'receiving': return 'RECEIVING';
    case 'loss_recovery': return 'LOSS RECOVERY';
    case 'finalizing': return 'FINALIZING';
    case 'ready': return 'READY';
  }
}

function saveStateLabel(im: InternalImage, autosave: boolean): string {
  switch (im.save_state) {
    case 'saved': return 'SAVED TO SD';
    case 'saving': return 'SAVING...';
    case 'pending': return 'QUEUED FOR SD';
    case 'failed': return im.save_error || 'WRITE ERROR';
    case 'skipped': return 'TOO SHORT TO SAVE';
    default: return autosave ? 'WAITING' : 'NOT SAVED (AUTO-SAVE OFF)';
  }
}

export interface SstvPreviewStatePayload {
  simulated: true;
  receiver_ready: boolean;
  streaming: boolean;
  sd_ready: boolean;
  notice: string;
  notice_until_ms: number;
  frequency_hz: number;
  rf_dbfs: number;
  revision: number;
  metrics: {
    state: SstvSessionState;
    state_label: string;
    headline: string;
    headline_tone: 'idle' | 'info' | 'good' | 'warn';
    receiving: boolean;
    active: boolean;
    signal: boolean;
    mode_ordinal: number;
    mode_name: string;
    width: number;
    height: number;
    row: number;
    rows: number;
    vis: number;
    good_vis: number;
    bad_vis: number;
    identification: SstvIdentification;
    identification_score: number;
    start_unknown: boolean;
    tone_hz: number;
    audio_peak: number;
    audio_gaps: number;
    audio_overruns: number;
    sync_pulse_ms: number;
    sync_tone_hz: number;
    sync_tone_pulses: number;
    sync_interval_ms: number;
    line_error_ms: number;
    session_sync_locked: number;
    session_sync_missed: number;
    service_us_avg: number;
    service_us_max: number;
    service_cpu_pct: number;
    ring_fill_max: number;
    frames_alive: number;
    frame_bytes_kb: number;
    candidates: Array<{ mode_name: string; score: number }>;
  };
  settings: {
    detection: SstvDetection;
    manual_mode_ordinal: number;
    manual_mode_name: string;
    autosave: boolean;
  };
  tune: {
    step_index: number;
    step_hz: number;
    demod: SstvDemod;
    demod_auto: boolean;
    rails: boolean;
    gain_available: boolean;
    gain_auto: boolean;
    gain_tenth_db: number;
    rate_sps: number;
    if_hz: number;
    if_auto: boolean;
    sync_error_valid: boolean;
    sync_correction_hz: number;
  };
  archive: {
    saved: number;
    pending: number;
    failed: number;
    last_write_ms: number;
    max_write_ms: number;
    last_error: string;
  };
  live_image: {
    active: boolean;
    width: number;
    height: number;
    decoded_rows: number;
    mode_name: string;
    partial: boolean;
    start_unknown: boolean;
    revision: number;
  };
  gallery: SstvGalleryEntryPayload[];
  profiles: SstvProfilePayload[];
  modes: SstvModeSpecPayload[];
  steps_hz: readonly number[];
}

export class SstvPreviewSimulator {
  private readonly rootDir: string;
  private testPatternRgb: Uint8Array | null = null;

  private receiverReady = true;
  private streaming = true;
  private sdReady = true;
  private frequencyHz = 145_800_000; // Default ISS SSTV (sstv_app.cpp:32)
  private stepIndex = 3; // 1 kHz
  private demodChoice = 0; // 0 = AUTO, 1 = NFM, 2 = USB, 3 = LSB
  private rails = true;
  private ifIndex = 0; // 0 = AUTO (25 kHz)
  private gainAvailable = true;
  private gainAuto = true;
  private gainTenthDb = 280;

  private detection: SstvDetection = 'automatic';
  private manualModeOrdinal = 1; // Robot 36
  private autosave = true;

  private notice = '';
  private noticeUntilMs = 0;
  private revision = 1;
  private nextSerial = 4;
  private nextSessionId = 14;
  private goodVis = 2;
  private badVis = 0;
  private audioGaps = 0;
  private audioOverruns = 0;
  private archiveSaved = 3;
  private archivePending = 0;
  private archiveFailed = 0;
  private archiveLastWriteMs = 46;
  private archiveMaxWriteMs = 64;
  private archiveLastError = '';

  // Live reception state
  private sessionState: SstvSessionState = 'ready';
  private liveImage: InternalImage | null = null;
  private liveStartedMs = 0;
  private liveSyncOnly = false;
  private liveSyncDriftHz = 0;
  private lastTickMs = Date.now();

  // Up to 4 in-RAM gallery slots (newest at index 0, matching sstv_dashboard.cpp:318)
  private gallery: InternalImage[] = [];

  // Read-only exported snapshot mirroring sstv_export.cpp (ONLY newest finished gallery image!)
  private exportMeta: SstvExportJson = { none: true };
  private exportBmp: Buffer | null = null;

  constructor(rootDir: string) {
    this.rootDir = rootDir;
    this.loadRepoTestPattern();
    this.seedInitialGallery();
    this.refreshExportSnapshot();
  }

  private loadRepoTestPattern(): void {
    try {
      const p = path.join(this.rootDir, 'apps/orcsdr-tab5/main/sstv_testpattern_320x240.rgb');
      const buf = fs.readFileSync(p);
      if (buf.length === 320 * 240 * 3) {
        this.testPatternRgb = new Uint8Array(buf.buffer, buf.byteOffset, buf.byteLength);
      }
    } catch {
      this.testPatternRgb = null;
    }
  }

  private seedInitialGallery(): void {
    const nowSec = Math.floor(Date.now() / 1000);
    const robot36 = SSTV_MODES[0];
    const martinM1 = SSTV_MODES[2];
    const scottieS1 = SSTV_MODES[4];

    // Newest (#3): Official OrcSDR 320x240 RGB test pattern (or fallback synthetic card)
    const img3: InternalImage = {
      serial: 3,
      session_id: 13,
      frequency_hz: 145_500_000,
      utc_epoch: nowSec - 180,
      mode: robot36,
      width: robot36.width,
      height: robot36.height,
      decoded_rows: robot36.height,
      partial: false,
      start_unknown: false,
      identification: 'vis',
      identification_score: 100,
      end_reason: 'complete',
      vis_code: robot36.vis,
      sync_locked: 240,
      sync_missed: 0,
      save_state: 'saved',
      save_error: '',
      filename: 'sstv_0003_robot36_sim.bmp',
      rgb24: this.testPatternRgb
        ? new Uint8Array(this.testPatternRgb)
        : generateSyntheticCard(320, 240, 'orbital_telemetry'),
    };

    // #2: Synthetic Martin M1 HF card (320x256, complete, VIS 44)
    const img2: InternalImage = {
      serial: 2,
      session_id: 12,
      frequency_hz: 14_230_000,
      utc_epoch: nowSec - 540,
      mode: martinM1,
      width: martinM1.width,
      height: martinM1.height,
      decoded_rows: martinM1.height,
      partial: false,
      start_unknown: false,
      identification: 'vis',
      identification_score: 100,
      end_reason: 'complete',
      vis_code: martinM1.vis,
      sync_locked: 254,
      sync_missed: 2,
      save_state: 'saved',
      save_error: '',
      filename: 'sstv_0002_martin_m1_sim.bmp',
      rgb24: generateSyntheticCard(martinM1.width, martinM1.height, 'smpte_horizon'),
    };

    // #1: Synthetic Scottie S1 partial sync-recovered frame (joined in progress, start row unknown)
    const img1: InternalImage = {
      serial: 1,
      session_id: 11,
      frequency_hz: 14_230_000,
      utc_epoch: nowSec - 920,
      mode: scottieS1,
      width: scottieS1.width,
      height: scottieS1.height,
      decoded_rows: 176,
      partial: true,
      start_unknown: true,
      identification: 'sync',
      identification_score: 86,
      end_reason: 'sync_lost',
      vis_code: 0,
      sync_locked: 168,
      sync_missed: 8,
      save_state: 'saved',
      save_error: '',
      filename: 'sstv_0001_scottie_s1_sim.bmp',
      rgb24: generateSyntheticCard(scottieS1.width, scottieS1.height, 'partial_hf'),
    };

    this.gallery = [img3, img2, img1];
  }

  private setNotice(text: string): void {
    this.notice = text;
    this.noticeUntilMs = Date.now() + 4500;
  }

  private currentDemod(): SstvDemod {
    if (this.demodChoice === 1) return 'NFM';
    if (this.demodChoice === 2) return 'USB';
    if (this.demodChoice === 3) return 'LSB';
    return defaultDemodForHz(this.frequencyHz);
  }

  // Exact sstv_app.cpp:164-216 export_service(): ONLY publishes newest finished gallery[0]
  private refreshExportSnapshot(): void {
    if (this.gallery.length === 0) {
      this.exportMeta = { none: true };
      this.exportBmp = null;
      return;
    }
    const newest = this.gallery[0];
    const encoded = encodePreviewBmp24(
      newest.rgb24,
      newest.width,
      newest.height,
      newest.decoded_rows,
    );
    if (!encoded) {
      this.exportMeta = { none: true };
      this.exportBmp = null;
      return;
    }
    this.exportBmp = encoded.bmp;
    this.exportMeta = {
      none: false,
      serial: newest.serial,
      session_id: newest.session_id,
      frequency_hz: newest.frequency_hz,
      utc_epoch: newest.utc_epoch,
      mode: newest.mode.name,
      width: newest.width,
      height: newest.height,
      rows: newest.decoded_rows,
      partial: newest.partial,
      start_unknown: newest.start_unknown,
      vis_code: newest.vis_code,
      sync_locked: newest.sync_locked,
      sync_missed: newest.sync_missed,
      identification: identificationLabel(
        newest.identification,
        newest.vis_code,
        newest.identification_score,
      ),
      end: endReasonLabel(newest.end_reason),
      filename: newest.save_state === 'saved' ? newest.filename : '',
      preview_width: 64,
      preview_height: encoded.previewHeight,
    };
  }

  private commitFinishedImage(im: InternalImage, reason: SstvEndReason): void {
    im.end_reason = reason;
    im.partial = im.decoded_rows < im.height || im.start_unknown || reason !== 'complete';
    im.utc_epoch = Math.floor(Date.now() / 1000);
    if (this.autosave) {
      if (!this.sdReady) {
        im.save_state = 'failed';
        im.save_error = 'NO SD CARD';
        this.archiveFailed += 1;
        this.archiveLastError = 'NO SD CARD';
      } else if (im.decoded_rows < 8) {
        im.save_state = 'skipped';
        im.save_error = '';
      } else {
        im.save_state = 'saved';
        im.save_error = '';
        im.filename = `sstv_${String(im.serial).padStart(4, '0')}_${im.mode.id}_sim.bmp`;
        this.archiveSaved += 1;
        this.archiveLastWriteMs = 38 + (im.serial % 19);
        this.archiveMaxWriteMs = Math.max(this.archiveMaxWriteMs, this.archiveLastWriteMs);
        this.archiveLastError = '';
      }
    } else {
      im.save_state = 'none';
      im.filename = '';
    }
    this.gallery.unshift(im);
    if (this.gallery.length > 4) {
      this.gallery.length = 4;
    }
    this.revision += 1;
    this.refreshExportSnapshot();
  }

  private advanceLiveReception(nowMs: number): void {
    if (!this.liveImage) return;
    if (!this.receiverReady || !this.streaming) return;

    const elapsedMs = nowMs - this.liveStartedMs;
    if (elapsedMs < 1400) {
      this.sessionState = this.liveSyncOnly ? 'sync_analysis' : 'vis_acquisition';
      return;
    }

    // Complete a full simulated frame in ~14 seconds so reviewers can see progressive scanlines smoothly
    const progress = clamp((elapsedMs - 1400) / 14000, 0, 1);
    const nextRows = Math.max(1, Math.floor(progress * this.liveImage.height));
    if (nextRows > this.liveImage.decoded_rows) {
      this.liveImage.decoded_rows = nextRows;
      this.liveImage.sync_locked = Math.max(1, nextRows - (this.liveSyncOnly ? 2 : 0));
      this.liveImage.sync_missed = this.liveSyncOnly ? Math.min(4, Math.floor(nextRows / 45)) : 0;
      this.revision += 1;
    }

    if (this.liveSyncOnly && this.liveImage.decoded_rows < 16) {
      this.sessionState = 'provisional_lock';
    } else {
      this.sessionState = 'receiving';
    }

    if (this.liveImage.decoded_rows >= this.liveImage.height) {
      const done = this.liveImage;
      this.liveImage = null;
      this.sessionState = 'ready';
      this.commitFinishedImage(done, 'complete');
      this.setNotice(`${done.mode.name} - IMAGE COMPLETE`);
    }
  }

  public startSimulatedReception(modeOrdinal = 1, syncOnly = false): boolean {
    if (!this.receiverReady || !this.streaming) {
      this.setNotice('RECEIVER IDLE - ENABLE RTL');
      return false;
    }
    const spec = SSTV_MODES.find((m) => m.ordinal === modeOrdinal) ?? SSTV_MODES[0];

    // Enforce native detection filter semantics from sstv_settings.hpp:6-8!
    if (this.detection === 'manual' && this.manualModeOrdinal !== spec.ordinal) {
      this.setNotice(`VIS FILTERED (MANUAL ${SSTV_MODES[this.manualModeOrdinal - 1]?.name ?? ''})`);
      return true;
    }
    if (syncOnly && (this.detection === 'vis_only' || this.detection === 'manual')) {
      this.setNotice('NO VIS - IGNORED BY VIS FILTER');
      return true;
    }

    const serial = this.nextSerial++;
    const sessionId = this.nextSessionId++;
    const variant =
      spec.width >= 512
        ? 'pd_wide'
        : syncOnly
          ? 'partial_hf'
          : spec.ordinal === 1
            ? 'orbital_telemetry'
            : 'smpte_horizon';

    if (!syncOnly) {
      this.goodVis += 1;
    }

    const demod = this.currentDemod();
    // Introduce slight realistic SSB tuning offset (+38 Hz) so users can test APPLY CORRECTION on TUNE tab
    this.liveSyncDriftHz = demod === 'NFM' ? 0 : 38;

    this.liveSyncOnly = syncOnly;
    this.liveStartedMs = Date.now();
    this.sessionState = syncOnly ? 'sync_analysis' : 'vis_acquisition';
    this.liveImage = {
      serial,
      session_id: sessionId,
      frequency_hz: this.frequencyHz,
      utc_epoch: 0,
      mode: spec,
      width: spec.width,
      height: spec.height,
      decoded_rows: 0,
      partial: true,
      start_unknown: syncOnly,
      identification: syncOnly ? 'sync' : 'vis',
      identification_score: syncOnly ? 84 : 100,
      end_reason: 'none',
      vis_code: syncOnly ? 0 : spec.vis,
      sync_locked: 0,
      sync_missed: 0,
      save_state: 'none',
      save_error: '',
      filename: '',
      rgb24: generateSyntheticCard(spec.width, spec.height, variant),
    };
    this.revision += 1;
    this.setNotice(
      syncOnly ? `SIM RX: ${spec.name} (NO VIS / SYNC)` : `SIM RX: ${spec.name} (VIS ${spec.vis})`,
    );
    return true;
  }

  public getExportJson(): SstvExportJson {
    this.advanceLiveReception(Date.now());
    return { ...this.exportMeta };
  }

  public getExportPreviewBmp(): Buffer | null {
    this.advanceLiveReception(Date.now());
    return this.exportBmp;
  }

  public getPreviewFullBmp(slotParam: string): Buffer | null {
    this.advanceLiveReception(Date.now());
    if (slotParam === 'live') {
      const target = this.liveImage ?? this.gallery[0] ?? null;
      if (!target) return null;
      return encodeFullBmp24(target.rgb24, target.width, target.height, target.decoded_rows);
    }
    const idx = Number(slotParam);
    if (!Number.isInteger(idx) || idx < 0 || idx >= this.gallery.length) return null;
    const im = this.gallery[idx];
    return encodeFullBmp24(im.rgb24, im.width, im.height, im.decoded_rows);
  }

  public getAudioCombPayload(): {
    low_hz: number;
    high_hz: number;
    bins: number;
    rows: number;
    sequence: number;
    sync_tone_hz: number;
    data: number[][];
  } {
    const now = Date.now();
    this.advanceLiveReception(now);
    const t = now / 1000;
    const rows: number[][] = [];
    const span = SSTV_AUDIO_HIGH_HZ - SSTV_AUDIO_LOW_HZ;
    const syncHz = 1200 + this.liveSyncDriftHz;
    const isActiveRx = this.liveImage !== null && this.streaming && this.receiverReady;

    for (let r = 0; r < SSTV_AUDIO_ROWS; r++) {
      const rowTime = t - r * 0.043;
      const row = new Array<number>(SSTV_AUDIO_BINS);
      for (let b = 0; b < SSTV_AUDIO_BINS; b++) {
        const hz = SSTV_AUDIO_LOW_HZ + ((b + 0.5) * span) / SSTV_AUDIO_BINS;
        let level = 14 + Math.sin(b * 0.6 + rowTime * 5) * 6 + Math.cos(r * 0.9 - b * 0.3) * 5;
        if (isActiveRx) {
          if (this.sessionState === 'vis_acquisition') {
            // 1900 Hz VIS leader + 1100/1300 Hz VIS bits
            const leader = Math.exp(-0.5 * ((hz - (1900 + this.liveSyncDriftHz)) / 42) ** 2) * 215;
            const visBit =
              Math.exp(-0.5 * ((hz - ((r % 2 === 0 ? 1100 : 1300) + this.liveSyncDriftHz)) / 36) ** 2) *
              140;
            level += leader + visBit;
          } else {
            // 1200 Hz sync rail + 1500..2300 Hz image luminance modulation
            const syncPulse = Math.exp(-0.5 * ((hz - syncHz) / 34) ** 2) * 220;
            const lumaCenter =
              1900 + this.liveSyncDriftHz + 340 * Math.sin(rowTime * 3.1 + Math.sin(r * 0.25));
            const luma = Math.exp(-0.5 * ((hz - lumaCenter) / 68) ** 2) * 185;
            const blackFloor = Math.exp(-0.5 * ((hz - (1500 + this.liveSyncDriftHz)) / 90) ** 2) * 45;
            level += syncPulse + luma + blackFloor;
          }
        } else if (this.streaming && this.receiverReady) {
          // Subtle idle noise floor with occasional weak carrier
          level += Math.exp(-0.5 * ((hz - 1900) / 140) ** 2) * 22;
        }
        row[b] = clamp(Math.round(level), 0, 255);
      }
      rows.push(row);
    }

    return {
      low_hz: SSTV_AUDIO_LOW_HZ,
      high_hz: SSTV_AUDIO_HIGH_HZ,
      bins: SSTV_AUDIO_BINS,
      rows: SSTV_AUDIO_ROWS,
      sequence: Math.floor(now / 120),
      sync_tone_hz: isActiveRx ? syncHz : 0,
      data: rows,
    };
  }

  public applyCommand(
    action: string,
    payload: { value?: number | string | boolean },
  ): boolean {
    const val = payload.value;
    this.advanceLiveReception(Date.now());

    switch (action) {
      case 'start_sim_rx': {
        const ord = typeof val === 'number' ? val : 1;
        return this.startSimulatedReception(ord, false);
      }
      case 'start_sim_sync_rx': {
        const ord = typeof val === 'number' ? val : 5; // Scottie S1 sync-only
        return this.startSimulatedReception(ord, true);
      }
      case 'abort_rx': {
        if (this.liveImage) {
          const aborted = this.liveImage;
          this.liveImage = null;
          this.sessionState = 'searching';
          if (aborted.decoded_rows > 0) {
            this.commitFinishedImage(aborted, 'aborted');
          }
        }
        this.setNotice('IMAGE ABORTED / SEARCHING');
        this.revision += 1;
        return true;
      }
      case 'save_image': {
        const which = typeof val === 'number' ? val : 0;
        if (!this.sdReady) {
          this.setNotice('NO SD CARD - INSERT ONE');
          this.archiveFailed += 1;
          this.archiveLastError = 'NO SD CARD';
          return true;
        }
        if (which < 0) {
          // CAPTURE IMAGE button on RECEIVE tab snapshots in-progress frame (sstv_app.cpp:278)
          if (!this.liveImage || this.liveImage.decoded_rows === 0) {
            this.setNotice('NOTHING TO SAVE YET');
            return true;
          }
          const copy: InternalImage = {
            ...this.liveImage,
            serial: this.nextSerial++,
            session_id: this.nextSessionId++,
            rgb24: new Uint8Array(this.liveImage.rgb24),
          };
          this.commitFinishedImage(copy, 'captured');
          this.setNotice('QUEUED FOR SD - SEE IMAGES TAB');
          return true;
        }
        const target = this.gallery[which];
        if (!target) {
          this.setNotice('NOTHING TO SAVE YET');
          return true;
        }
        target.save_state = 'saved';
        target.save_error = '';
        target.filename = `sstv_${String(target.serial).padStart(4, '0')}_${target.mode.id}_sim.bmp`;
        this.archiveSaved += 1;
        this.archiveLastError = '';
        this.revision += 1;
        this.refreshExportSnapshot();
        this.setNotice('QUEUED FOR SD - SEE IMAGES TAB');
        return true;
      }
      case 'clear_gallery': {
        this.gallery = [];
        this.revision += 1;
        this.refreshExportSnapshot();
        this.setNotice('RAM GALLERY CLEARED');
        return true;
      }
      case 'restore_sample_gallery': {
        this.seedInitialGallery();
        this.revision += 1;
        this.refreshExportSnapshot();
        this.setNotice('SIMULATED GALLERY RESTORED');
        return true;
      }
      case 'tune_profile': {
        if (typeof val !== 'number' || val < 0 || val >= SSTV_PROFILES.length) return false;
        this.tuneToHz(SSTV_PROFILES[val].hz);
        return true;
      }
      case 'tune_hz': {
        if (typeof val !== 'number' || !Number.isFinite(val)) return false;
        const hz = Math.round(val);
        if (hz < SSTV_MIN_HZ || hz > SSTV_MAX_HZ) {
          this.setNotice('FREQUENCY OUT OF RANGE');
          return false;
        }
        this.tuneToHz(hz);
        return true;
      }
      case 'nudge': {
        const dir = typeof val === 'number' && val < 0 ? -1 : 1;
        const step = SSTV_STEPS_HZ[this.stepIndex];
        const grid = Math.floor(this.frequencyHz / step);
        const next =
          dir > 0 ? grid + 1 : this.frequencyHz % step === 0 ? Math.max(0, grid - 1) : grid;
        this.tuneToHz(clamp(next * step, SSTV_MIN_HZ, SSTV_MAX_HZ));
        return true;
      }
      case 'set_step': {
        if (typeof val === 'number' && val >= 0 && val < SSTV_STEPS_HZ.length) {
          this.stepIndex = val;
        } else {
          this.stepIndex = (this.stepIndex + 1) % SSTV_STEPS_HZ.length;
        }
        this.revision += 1;
        return true;
      }
      case 'cycle_demod': {
        this.demodChoice = (this.demodChoice + 1) % 4;
        this.liveSyncDriftHz = this.currentDemod() === 'NFM' ? 0 : this.liveSyncDriftHz || 38;
        this.revision += 1;
        return true;
      }
      case 'gain_toggle': {
        this.gainAuto = !this.gainAuto;
        this.revision += 1;
        return true;
      }
      case 'gain_step': {
        const dir = typeof val === 'number' && val < 0 ? -1 : 1;
        let nearest = 0;
        for (let i = 1; i < SSTV_GAIN_STEPS_TENTH_DB.length; i++) {
          if (
            Math.abs(SSTV_GAIN_STEPS_TENTH_DB[i] - this.gainTenthDb) <
            Math.abs(SSTV_GAIN_STEPS_TENTH_DB[nearest] - this.gainTenthDb)
          ) {
            nearest = i;
          }
        }
        const nextIdx = clamp(nearest + dir, 0, SSTV_GAIN_STEPS_TENTH_DB.length - 1);
        this.gainAuto = false;
        this.gainTenthDb = SSTV_GAIN_STEPS_TENTH_DB[nextIdx];
        this.revision += 1;
        return true;
      }
      case 'toggle_rails': {
        this.rails = !this.rails;
        this.revision += 1;
        return true;
      }
      case 'cycle_if': {
        this.ifIndex = (this.ifIndex + 1) % SSTV_IF_WIDTHS_HZ.length;
        this.revision += 1;
        return true;
      }
      case 'apply_correction': {
        const demod = this.currentDemod();
        if (demod === 'NFM' || !this.liveImage || Math.abs(this.liveSyncDriftHz) < 5) {
          return false;
        }
        const corr = demod === 'USB' ? this.liveSyncDriftHz : -this.liveSyncDriftHz;
        this.frequencyHz = clamp(this.frequencyHz + corr, SSTV_MIN_HZ, SSTV_MAX_HZ);
        this.liveSyncDriftHz = 0;
        this.setNotice(`APPLIED ${corr >= 0 ? '+' : ''}${corr} Hz CORRECTION`);
        this.revision += 1;
        return true;
      }
      case 'set_detection': {
        if (val !== 'automatic' && val !== 'vis_only' && val !== 'manual') return false;
        this.detection = val;
        this.revision += 1;
        return true;
      }
      case 'select_mode': {
        if (typeof val !== 'number' || val < 1 || val > 14) return false;
        this.manualModeOrdinal = val;
        this.detection = 'manual';
        this.revision += 1;
        return true;
      }
      case 'toggle_autosave': {
        this.autosave = !this.autosave;
        this.revision += 1;
        return true;
      }
      case 'toggle_sd_ready': {
        this.sdReady = typeof val === 'boolean' ? val : !this.sdReady;
        this.setNotice(this.sdReady ? 'SD CARD MOUNTED (SIM)' : 'SD CARD REMOVED (SIM)');
        this.revision += 1;
        return true;
      }
      case 'toggle_rtl_ready': {
        this.receiverReady = typeof val === 'boolean' ? val : !this.receiverReady;
        this.streaming = this.receiverReady;
        this.setNotice(this.receiverReady ? 'RTL RECEIVER READY (SIM)' : 'NO RTL RECEIVER (SIM)');
        this.revision += 1;
        return true;
      }
      default:
        return false;
    }
  }

  private tuneToHz(hz: number): void {
    if (this.liveImage) {
      const partial = this.liveImage;
      this.liveImage = null;
      this.sessionState = 'searching';
      if (partial.decoded_rows > 0) {
        this.commitFinishedImage(partial, 'retune');
      }
    }
    this.frequencyHz = clamp(hz, SSTV_MIN_HZ, SSTV_MAX_HZ);
    this.revision += 1;
  }

  private computeHeadline(): { text: string; tone: 'idle' | 'info' | 'good' | 'warn' } {
    if (!this.receiverReady || !this.streaming) {
      return { text: 'RECEIVER IDLE', tone: 'idle' };
    }
    if (this.liveImage) {
      const mode = this.liveImage.mode.name;
      if (this.sessionState === 'vis_acquisition') {
        return { text: 'VIS HEADER - ANALYZING', tone: 'info' };
      }
      if (this.sessionState === 'sync_analysis') {
        return { text: 'UNKNOWN MODE - ANALYZING', tone: 'info' };
      }
      if (this.sessionState === 'provisional_lock') {
        return { text: `${mode} - SYNC LIKELY - PARTIAL`, tone: 'warn' };
      }
      if (this.sessionState === 'loss_recovery') {
        return { text: `${mode} - SYNC LOSS - HOLDING`, tone: 'warn' };
      }
      if (this.liveImage.identification === 'vis') {
        return { text: `${mode} - VIS CONFIRMED`, tone: 'good' };
      }
      return { text: `${mode} - SYNC LOCKED - PARTIAL`, tone: 'warn' };
    }
    const last = this.gallery[0];
    if (last) {
      if (last.partial && last.end_reason === 'sync_lost') {
        return { text: 'SYNC LOST - PARTIAL IMAGE SAVED', tone: 'warn' };
      }
      if (last.partial) {
        return { text: `${last.mode.name} - PARTIAL IMAGE SAVED`, tone: 'warn' };
      }
      return { text: `${last.mode.name} - IMAGE COMPLETE`, tone: 'good' };
    }
    return { text: 'WAITING FOR SSTV', tone: 'idle' };
  }

  public getStatePayload(): SstvPreviewStatePayload {
    const now = Date.now();
    this.advanceLiveReception(now);
    const t = now / 1000;
    const demod = this.currentDemod();
    const isReceiving = this.liveImage !== null && this.receiverReady && this.streaming;
    const headline = this.computeHeadline();

    const toneHz = isReceiving
      ? this.sessionState === 'vis_acquisition'
        ? 1900 + this.liveSyncDriftHz
        : Math.round(1780 + 360 * Math.sin(t * 2.7))
      : this.streaming && this.receiverReady
        ? Math.round(1450 + 210 * Math.sin(t * 1.4))
        : 0;
    const audioPeak = isReceiving
      ? Number((0.72 + 0.14 * Math.sin(t * 3.2)).toFixed(2))
      : this.streaming && this.receiverReady
        ? Number((0.18 + 0.06 * Math.cos(t * 2.1)).toFixed(2))
        : 0;

    const syncPulses = isReceiving ? Math.max(5, this.liveImage!.sync_locked) : 0;
    const syncToneHz = isReceiving ? 1200 + this.liveSyncDriftHz : 0;
    const syncErrorValid = demod !== 'NFM' && syncPulses >= 4 && syncToneHz > 800 && syncToneHz < 1600;
    const syncCorrectionHz = syncErrorValid
      ? demod === 'USB'
        ? Math.round(syncToneHz - 1200)
        : -Math.round(syncToneHz - 1200)
      : 0;

    const activeSpec = this.liveImage?.mode ?? null;
    const manualSpec = SSTV_MODES[this.manualModeOrdinal - 1] ?? SSTV_MODES[0];

    const candidates = isReceiving
      ? [
          { mode_name: activeSpec!.name, score: this.liveSyncOnly ? 86 : 98 },
          { mode_name: SSTV_MODES[(activeSpec!.ordinal) % SSTV_MODES.length].name, score: 34 },
          { mode_name: SSTV_MODES[(activeSpec!.ordinal + 2) % SSTV_MODES.length].name, score: 19 },
        ]
      : [];

    const totalFrameBytes =
      (this.liveImage ? this.liveImage.width * this.liveImage.height * 2 : 0) +
      this.gallery.reduce((acc, im) => acc + im.width * im.height * 2, 0);

    return {
      simulated: true,
      receiver_ready: this.receiverReady,
      streaming: this.streaming,
      sd_ready: this.sdReady,
      notice: now < this.noticeUntilMs ? this.notice : '',
      notice_until_ms: this.noticeUntilMs,
      frequency_hz: this.frequencyHz,
      rf_dbfs: this.streaming && this.receiverReady ? Number((-26.4 + 1.8 * Math.sin(t * 1.3)).toFixed(1)) : -90,
      revision: this.revision,
      metrics: {
        state: this.sessionState,
        state_label: this.streaming && this.receiverReady ? stateName(this.sessionState) : 'RECEIVER IDLE',
        headline: headline.text,
        headline_tone: headline.tone,
        receiving: isReceiving,
        active: this.receiverReady && this.streaming,
        signal: isReceiving || (this.receiverReady && this.streaming && audioPeak > 0.2),
        mode_ordinal: activeSpec ? activeSpec.ordinal : 0,
        mode_name: activeSpec ? activeSpec.name : '',
        width: activeSpec ? activeSpec.width : 0,
        height: activeSpec ? activeSpec.height : 0,
        row: this.liveImage ? this.liveImage.decoded_rows : 0,
        rows: activeSpec ? activeSpec.height : 0,
        vis: this.liveImage ? this.liveImage.vis_code : this.gallery[0]?.vis_code ?? 0,
        good_vis: this.goodVis,
        bad_vis: this.badVis,
        identification: this.liveImage ? this.liveImage.identification : 'none',
        identification_score: this.liveImage ? this.liveImage.identification_score : 0,
        start_unknown: this.liveImage ? this.liveImage.start_unknown : false,
        tone_hz: toneHz,
        audio_peak: audioPeak,
        audio_gaps: this.audioGaps,
        audio_overruns: this.audioOverruns,
        sync_pulse_ms: isReceiving ? (activeSpec!.family === 'PD' ? 20.0 : activeSpec!.family === 'Martin' ? 4.9 : 9.0) : 0,
        sync_tone_hz: syncToneHz,
        sync_tone_pulses: syncPulses,
        sync_interval_ms: isReceiving ? activeSpec!.line_ms : 0,
        line_error_ms: isReceiving ? Number((0.2 * Math.sin(t * 2.4)).toFixed(1)) : 0,
        session_sync_locked: this.liveImage ? this.liveImage.sync_locked : 0,
        session_sync_missed: this.liveImage ? this.liveImage.sync_missed : 0,
        service_us_avg: isReceiving ? 412 : 128,
        service_us_max: isReceiving ? 845 : 310,
        service_cpu_pct: isReceiving ? 11 : 3,
        ring_fill_max: isReceiving ? 512 : 128,
        frames_alive: this.gallery.length + (this.liveImage ? 1 : 0),
        frame_bytes_kb: Math.round(totalFrameBytes / 1024),
        candidates,
      },
      settings: {
        detection: this.detection,
        manual_mode_ordinal: this.manualModeOrdinal,
        manual_mode_name: manualSpec.name,
        autosave: this.autosave,
      },
      tune: {
        step_index: this.stepIndex,
        step_hz: SSTV_STEPS_HZ[this.stepIndex],
        demod,
        demod_auto: this.demodChoice === 0,
        rails: this.rails,
        gain_available: this.gainAvailable,
        gain_auto: this.gainAuto,
        gain_tenth_db: this.gainTenthDb,
        rate_sps: 240_000,
        if_hz: SSTV_IF_WIDTHS_HZ[this.ifIndex] || 25_000,
        if_auto: SSTV_IF_WIDTHS_HZ[this.ifIndex] === 0,
        sync_error_valid: syncErrorValid,
        sync_correction_hz: syncCorrectionHz,
      },
      archive: {
        saved: this.archiveSaved,
        pending: this.archivePending,
        failed: this.archiveFailed,
        last_write_ms: this.archiveLastWriteMs,
        max_write_ms: this.archiveMaxWriteMs,
        last_error: this.archiveLastError,
      },
      live_image: {
        active: this.liveImage !== null,
        width: this.liveImage ? this.liveImage.width : this.gallery[0]?.width ?? 0,
        height: this.liveImage ? this.liveImage.height : this.gallery[0]?.height ?? 0,
        decoded_rows: this.liveImage
          ? this.liveImage.decoded_rows
          : this.gallery[0]?.decoded_rows ?? 0,
        mode_name: this.liveImage ? this.liveImage.mode.name : this.gallery[0]?.mode.name ?? '',
        partial: this.liveImage ? true : this.gallery[0]?.partial ?? false,
        start_unknown: this.liveImage
          ? this.liveImage.start_unknown
          : this.gallery[0]?.start_unknown ?? false,
        revision: this.revision,
      },
      gallery: this.gallery.map((im, slot) => ({
        slot,
        serial: im.serial,
        session_id: im.session_id,
        frequency_hz: im.frequency_hz,
        utc_epoch: im.utc_epoch,
        mode_ordinal: im.mode.ordinal,
        mode_name: im.mode.name,
        width: im.width,
        height: im.height,
        decoded_rows: im.decoded_rows,
        partial: im.partial,
        start_unknown: im.start_unknown,
        identification: im.identification,
        identification_label: identificationLabel(
          im.identification,
          im.vis_code,
          im.identification_score,
        ),
        identification_score: im.identification_score,
        completeness_label:
          !im.partial && im.decoded_rows >= im.height
            ? 'COMPLETE'
            : `PARTIAL ${im.decoded_rows}/${im.height}`,
        origin_label: im.start_unknown
          ? 'JOINED IN PROGRESS - START ROW UNKNOWN'
          : 'STARTED AT TOP',
        end_reason: im.end_reason,
        end_label: endReasonLabel(im.end_reason),
        vis_code: im.vis_code,
        sync_locked: im.sync_locked,
        sync_missed: im.sync_missed,
        save_state: im.save_state,
        save_label: saveStateLabel(im, this.autosave),
        filename: im.filename,
        simulated: true,
      })),
      profiles: SSTV_PROFILES,
      modes: SSTV_MODES,
      steps_hz: SSTV_STEPS_HZ,
    };
  }
}
