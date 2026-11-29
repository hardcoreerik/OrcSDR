import express from 'express';
import http from 'node:http';
import fs from 'node:fs/promises';
import path from 'node:path';
import { WebSocketServer, WebSocket } from 'ws';
import { Ft8PreviewSimulator, loadFt8WorldData } from './server-ft8-sim.ts';
import { LoraPreviewSimulator } from './server-lora-sim.ts';
import { AmPreviewSimulator } from './server-am-sim.ts';
import { ShortwavePreviewSimulator } from './server-shortwave-sim.ts';
import { AdsbPreviewSimulator } from './server-adsb-sim.ts';
import { SstvPreviewSimulator } from './server-sstv-sim.ts';
import { AcarsPreviewSimulator } from './server-acars-sim.ts';

const PORT = Number(process.env.PORT ?? 3000);
const HOST = process.env.HOST ?? '0.0.0.0';
const IS_PROD = process.env.NODE_ENV === 'production';

const ROOT_DIR = process.cwd();
const WEB_CONSOLE_HTML = path.join(ROOT_DIR, 'apps/orcsdr-tab5/ui/web_console.html');
const WEB_AUDIO_JS = path.join(ROOT_DIR, 'apps/orcsdr-tab5/ui/web_audio.js');
const ORC_BADGE_PNG = path.join(ROOT_DIR, 'apps/orcsdr-tab5/main/orc_badge_104.png');
const DIST_DIR = path.join(ROOT_DIR, 'dist');

const SPECTRUM_BINS = 64;
const ORCA_HEADER_BYTES = 32;
const ORCA_PACKET_FRAMES = 960;
const ORCA_SAMPLE_RATE = 48000;
const WAV_SAMPLE_RATE = 16000;
const WAV_CLIP_SAMPLES = 4800;

const FM_MIN_HZ = 76000000;
const FM_MAX_HZ = 108000000;
const FM_MAX_PRESETS = 10;
const FM_STEP_OPTIONS = [50000, 100000, 200000];
const FM_FILTER_OPTIONS = [120000, 150000, 180000, 200000, 240000];
const RTL_GAIN_STEPS_TENTH_DB = [
  0, 9, 14, 27, 37, 77, 87, 125, 144, 157, 166, 197, 207, 229, 254, 280,
  297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496,
];

interface SimulatedFmStation {
  frequency_hz: number;
  ps: string;
  rt: string;
  pi: string;
  pty: string;
  stereo: boolean;
  rds: boolean;
  strengthDbfs: number;
  toneHz: number;
}

// Simulated Oregon FM dial for preview testing only (clearly flagged as simulated in UI).
const SIMULATED_FM_STATIONS: SimulatedFmStation[] = [
  {
    frequency_hz: 88100000,
    ps: 'KWVA',
    rt: 'KWVA 88.1 FM - Campus Alternative Radio (Simulated Preview)',
    pi: '3B12',
    pty: 'College',
    stereo: true,
    rds: true,
    strengthDbfs: -22.4,
    toneHz: 261.6,
  },
  {
    frequency_hz: 89700000,
    ps: 'KLCC',
    rt: 'KLCC 89.7 FM - Public Radio for Oregon (Simulated Preview)',
    pi: '2C4E',
    pty: 'Public',
    stereo: true,
    rds: true,
    strengthDbfs: -14.8,
    toneHz: 220.0,
  },
  {
    frequency_hz: 91900000,
    ps: 'KRVM',
    rt: 'KRVM 91.9 FM - Listener Supported Roots & Rock (Simulated)',
    pi: '4A88',
    pty: 'Adult Hits',
    stereo: true,
    rds: true,
    strengthDbfs: -17.5,
    toneHz: 246.9,
  },
  {
    frequency_hz: 94500000,
    ps: 'KMGE',
    rt: 'Mix 94.5 - Today & Yesterday Soft Hits (Simulated Preview)',
    pi: '51D0',
    pty: 'Soft Rock',
    stereo: true,
    rds: true,
    strengthDbfs: -19.1,
    toneHz: 293.7,
  },
  {
    frequency_hz: 96100000,
    ps: 'KEQB',
    rt: 'KEQB 96.1 FM - Regional Broadcast Test Carrier (Simulated)',
    pi: '6F04',
    pty: 'Information',
    stereo: true,
    rds: true,
    strengthDbfs: -15.4,
    toneHz: 233.1,
  },
  {
    frequency_hz: 97900000,
    ps: 'KNRQ',
    rt: '97.9 KNRQ - Alternative Signal Check (Simulated Preview)',
    pi: '72A9',
    pty: 'Rock',
    stereo: true,
    rds: true,
    strengthDbfs: -18.2,
    toneHz: 277.2,
  },
  {
    frequency_hz: 99100000,
    ps: 'KKNU',
    rt: 'New Country 99.1 - Simulated RDS Broadcast Stream',
    pi: '812C',
    pty: 'Country',
    stereo: true,
    rds: true,
    strengthDbfs: -16.6,
    toneHz: 196.0,
  },
  {
    frequency_hz: 104700000,
    ps: 'KDUK',
    rt: '104.7 KDUK - Simulated FM Stereo Transmission',
    pi: '9C31',
    pty: 'Top 40',
    stereo: true,
    rds: true,
    strengthDbfs: -20.8,
    toneHz: 311.1,
  },
];

interface ModeProfile {
  mode: string;
  firmwareMode: string;
  frequency_hz: number;
  span_hz: number;
  step_hz: number;
  filter_bandwidth_hz: number;
  effective_sps: number;
  target_sps: number;
  baseSignalDbfs: number;
  carrierWidthBins: number;
  neighbors: Array<{ offsetBin: number; strength: number; width: number }>;
}

// Firmware mode strings verified from apps/orcsdr-tab5/ui/main.cpp:2936 (rtl_mode_name)
// and home_vfo::demod_name (main.cpp:11724, 21023).
const MODE_PROFILES: Record<string, ModeProfile> = {
  fm: {
    mode: 'fm',
    firmwareMode: 'WBFM',
    frequency_hz: 89700000,
    span_hz: 960000,
    step_hz: 100000,
    filter_bandwidth_hz: 180000,
    effective_sps: 960000,
    target_sps: 960000,
    baseSignalDbfs: -14.8,
    carrierWidthBins: 4.2,
    neighbors: [],
  },
  home: {
    mode: 'home',
    firmwareMode: 'NFM',
    frequency_hz: 146520000,
    span_hz: 960000,
    step_hz: 12500,
    filter_bandwidth_hz: 12500,
    effective_sps: 1024000,
    target_sps: 1024000,
    baseSignalDbfs: -24.5,
    carrierWidthBins: 1.6,
    neighbors: [
      { offsetBin: -16, strength: 0.31, width: 1.4 },
      { offsetBin: 19, strength: 0.28, width: 1.5 },
    ],
  },
  am: {
    mode: 'am',
    firmwareMode: 'AM',
    frequency_hz: 1000000,
    span_hz: 480000,
    step_hz: 1000,
    filter_bandwidth_hz: 10000,
    effective_sps: 1024000,
    target_sps: 1024000,
    baseSignalDbfs: -23.8,
    carrierWidthBins: 1.9,
    neighbors: [
      { offsetBin: -14, strength: 0.48, width: 1.7 },
      { offsetBin: 12, strength: 0.39, width: 1.7 },
    ],
  },
  shortwave: {
    mode: 'shortwave',
    firmwareMode: 'LSB',
    frequency_hz: 7100000,
    span_hz: 480000,
    step_hz: 1000,
    filter_bandwidth_hz: 2700,
    effective_sps: 1024000,
    target_sps: 1024000,
    baseSignalDbfs: -30.5,
    carrierWidthBins: 1.5,
    neighbors: [
      { offsetBin: -18, strength: 0.25, width: 1.2 },
      { offsetBin: 9, strength: 0.34, width: 1.4 },
      { offsetBin: 21, strength: 0.22, width: 1.2 },
    ],
  },
  weather: {
    mode: 'weather',
    firmwareMode: 'NFM',
    frequency_hz: 162400000,
    span_hz: 240000,
    step_hz: 25000,
    filter_bandwidth_hz: 15000,
    effective_sps: 1024000,
    target_sps: 1024000,
    baseSignalDbfs: -18.0,
    carrierWidthBins: 2.1,
    neighbors: [
      { offsetBin: -9, strength: 0.2, width: 1.6 },
      { offsetBin: 11, strength: 0.26, width: 1.6 },
    ],
  },
  airband: {
    mode: 'airband',
    firmwareMode: 'AM',
    frequency_hz: 118900000,
    span_hz: 480000,
    step_hz: 25000,
    filter_bandwidth_hz: 10000,
    effective_sps: 1024000,
    target_sps: 1024000,
    baseSignalDbfs: -26.2,
    carrierWidthBins: 1.6,
    neighbors: [
      { offsetBin: -15, strength: 0.38, width: 1.4 },
      { offsetBin: 17, strength: 0.29, width: 1.3 },
    ],
  },
  p25: {
    mode: 'p25',
    firmwareMode: 'P25 C4FM',
    frequency_hz: 771831250,
    span_hz: 480000,
    step_hz: 6250,
    filter_bandwidth_hz: 12500,
    effective_sps: 1024000,
    target_sps: 1024000,
    baseSignalDbfs: -21.5,
    carrierWidthBins: 2.0,
    neighbors: [
      { offsetBin: -10, strength: 0.52, width: 1.8 },
      { offsetBin: 8, strength: 0.44, width: 1.8 },
    ],
  },
  adsb: {
    mode: 'adsb',
    firmwareMode: '1090',
    frequency_hz: 1090000000,
    span_hz: 2048000,
    step_hz: 100000,
    filter_bandwidth_hz: 2048000,
    effective_sps: 2048000,
    target_sps: 2048000,
    baseSignalDbfs: -23.0,
    carrierWidthBins: 6.0,
    neighbors: [],
  },
  cb: {
    mode: 'cb',
    firmwareMode: 'AM',
    frequency_hz: 27185000,
    span_hz: 240000,
    step_hz: 10000,
    filter_bandwidth_hz: 10000,
    effective_sps: 1024000,
    target_sps: 1024000,
    baseSignalDbfs: -27.5,
    carrierWidthBins: 1.7,
    neighbors: [
      { offsetBin: -12, strength: 0.35, width: 1.5 },
      { offsetBin: 15, strength: 0.3, width: 1.5 },
    ],
  },
  lora: {
    mode: 'lora',
    firmwareMode: 'CSS',
    frequency_hz: 906875000,
    span_hz: 960000,
    step_hz: 25000,
    filter_bandwidth_hz: 250000,
    effective_sps: 1024000,
    target_sps: 1024000,
    baseSignalDbfs: -26.0,
    carrierWidthBins: 5.5,
    neighbors: [{ offsetBin: 18, strength: 0.27, width: 4.5 }],
  },
  marine: {
    mode: 'marine',
    firmwareMode: 'NFM',
    frequency_hz: 156800000,
    span_hz: 480000,
    step_hz: 25000,
    filter_bandwidth_hz: 16000,
    effective_sps: 1024000,
    target_sps: 1024000,
    baseSignalDbfs: -25.1,
    carrierWidthBins: 1.8,
    neighbors: [{ offsetBin: -13, strength: 0.32, width: 1.5 }],
  },
  satellite: {
    mode: 'satellite',
    firmwareMode: 'NFM',
    frequency_hz: 137500000,
    span_hz: 480000,
    step_hz: 12500,
    filter_bandwidth_hz: 40000,
    effective_sps: 1024000,
    target_sps: 1024000,
    baseSignalDbfs: -31.2,
    carrierWidthBins: 3.0,
    neighbors: [],
  },
  rf_lab: {
    mode: 'rf_lab',
    firmwareMode: 'WBFM',
    frequency_hz: 100000000,
    span_hz: 960000,
    step_hz: 25000,
    filter_bandwidth_hz: 200000,
    effective_sps: 1024000,
    target_sps: 1024000,
    baseSignalDbfs: -20.4,
    carrierWidthBins: 3.2,
    neighbors: [
      { offsetBin: -19, strength: 0.45, width: 2.5 },
      { offsetBin: 16, strength: 0.4, width: 2.5 },
    ],
  },
  settings: {
    mode: 'settings',
    firmwareMode: 'WBFM',
    frequency_hz: 89700000,
    span_hz: 960000,
    step_hz: 100000,
    filter_bandwidth_hz: 180000,
    effective_sps: 960000,
    target_sps: 960000,
    baseSignalDbfs: -14.8,
    carrierWidthBins: 4.2,
    neighbors: [],
  },
};

const SPAN_STEPS = [240000, 480000, 960000, 1500000, 2000000];
const STEP_STEPS = [1000, 5000, 6250, 10000, 12500, 25000, 50000, 100000, 200000];

const RECENT_TITLES: Record<string, string> = {
  fm: 'FM RADIO',
  am: 'AM RADIO',
  p25: 'P25 RADIO',
  adsb: 'ADS-B',
  shortwave: 'SHORTWAVE',
  weather: 'WEATHER',
  cb: 'CB RADIO',
  lora: 'LORA / MESH',
  airband: 'AIRBAND',
  marine: 'MARINE',
  satellite: 'SATELLITE',
  rf_lab: 'RF LAB',
  settings: 'SETTINGS',
};

interface PreviewFmState {
  presets_hz: number[];
  preset_index: number;
  gain_auto: boolean;
  gain_auto_selecting: boolean;
  gain_tenth_db: number;
  graphics_enabled: boolean;
  preset_scanning: boolean;
  usb_overruns: number;
  consumer_drops: number;
  audio_underruns: number;
  dsp_percent: number;
  audio_ring_pressure_percent: number;
  last_error: string;
}

interface ReceiverState {
  wifi_ip: string;
  wifi_connected: boolean;
  usb_connected: boolean;
  rtl_ready: boolean;
  receiving: boolean;
  sound_enabled: boolean;
  recording: boolean;
  mode: string;
  frequency_hz: number;
  requested_frequency_hz: number;
  span_hz: number;
  step_hz: number;
  filter_bandwidth_hz: number;
  effective_sps: number;
  target_sps: number;
  battery_percent: number;
  volume: number;
  recent: Array<{ id: string; title: string }>;
  audioGeneration: number;
  fm: PreviewFmState;
}

const initialProfile = MODE_PROFILES.fm;

const state: ReceiverState = {
  wifi_ip: '192.168.4.1',
  wifi_connected: true,
  usb_connected: true,
  rtl_ready: true,
  receiving: true,
  sound_enabled: true,
  recording: false,
  mode: initialProfile.mode,
  frequency_hz: initialProfile.frequency_hz,
  requested_frequency_hz: initialProfile.frequency_hz,
  span_hz: initialProfile.span_hz,
  step_hz: initialProfile.step_hz,
  filter_bandwidth_hz: initialProfile.filter_bandwidth_hz,
  effective_sps: initialProfile.effective_sps,
  target_sps: initialProfile.target_sps,
  battery_percent: 94,
  volume: 128, // Mirrors main.cpp:730 kRtlVolumeDefault = 128 (0..255, step 16)
  recent: [
    { id: 'fm', title: 'FM RADIO' },
    { id: 'rf_lab', title: 'RF LAB' },
    { id: 'am', title: 'AM RADIO' },
    { id: 'p25', title: 'P25 RADIO' },
    { id: 'adsb', title: 'ADS-B' },
    { id: 'shortwave', title: 'SHORTWAVE' },
    { id: 'lora', title: 'LORA / MESH' },
    { id: 'weather', title: 'WEATHER' },
  ],
  audioGeneration: 1,
  fm: {
    presets_hz: [89700000, 91900000, 96100000, 99100000, 104700000],
    preset_index: 1,
    gain_auto: true,
    gain_auto_selecting: false,
    gain_tenth_db: 280,
    graphics_enabled: true,
    preset_scanning: false,
    usb_overruns: 0,
    consumer_drops: 0,
    audio_underruns: 0,
    dsp_percent: 42,
    audio_ring_pressure_percent: 28,
    last_error: '',
  },
};

const ft8Sim = new Ft8PreviewSimulator((hz) => {
  state.frequency_hz = hz;
  state.requested_frequency_hz = hz;
  state.audioGeneration += 1;
});

const loraSim = new LoraPreviewSimulator((hz) => {
  if (state.mode === 'lora') {
    state.frequency_hz = hz;
    state.requested_frequency_hz = hz;
  }
});

const amSim = new AmPreviewSimulator((patch) => {
  if (state.mode === 'am') {
    state.frequency_hz = patch.frequency_hz;
    state.requested_frequency_hz = patch.frequency_hz;
    state.step_hz = patch.step_hz;
    state.filter_bandwidth_hz = patch.filter_bandwidth_hz;
    state.span_hz = patch.span_hz;
  }
});

const swSim = new ShortwavePreviewSimulator((patch) => {
  if (state.mode === 'shortwave') {
    state.frequency_hz = patch.frequency_hz;
    state.requested_frequency_hz = patch.frequency_hz;
    state.step_hz = patch.step_hz;
    state.filter_bandwidth_hz = patch.filter_bandwidth_hz;
    state.span_hz = patch.span_hz;
  }
});

const adsbSim = new AdsbPreviewSimulator((listening, freqHz) => {
  if (state.mode === 'adsb') {
    state.frequency_hz = freqHz;
    state.requested_frequency_hz = freqHz;
    state.effective_sps = listening ? 1024000 : 2048000;
    state.target_sps = listening ? 1024000 : 2048000;
    state.audioGeneration += 1;
  }
});

const sstvSim = new SstvPreviewSimulator(ROOT_DIR);
const acarsSim = new AcarsPreviewSimulator();

function currentProfile(): ModeProfile {
  return MODE_PROFILES[state.mode] ?? MODE_PROFILES.fm;
}

function clamp(v: number, min: number, max: number): number {
  return v < min ? min : v > max ? max : v;
}

function gaussian(x: number, mean: number, sigma: number): number {
  const d = (x - mean) / sigma;
  return Math.exp(-0.5 * d * d);
}

function findMatchedFmStation(freqHz: number): SimulatedFmStation | null {
  let best: SimulatedFmStation | null = null;
  let bestDiff = Infinity;
  for (const station of SIMULATED_FM_STATIONS) {
    const diff = Math.abs(station.frequency_hz - freqHz);
    if (diff <= 55000 && diff < bestDiff) {
      best = station;
      bestDiff = diff;
    }
  }
  return best;
}

function syncPresetIndex(): void {
  const idx = state.fm.presets_hz.findIndex((hz) => Math.abs(hz - state.frequency_hz) < 10000);
  state.fm.preset_index = idx >= 0 ? idx + 1 : 0;
}

function recordRecent(id: string): void {
  const title = RECENT_TITLES[id];
  if (!title) return;
  const filtered = state.recent.filter((item) => item.id !== id);
  state.recent = [{ id, title }, ...filtered].slice(0, 8);
}

function computeClippingPercent(): number {
  if (state.fm.gain_auto) return 0;
  if (state.fm.gain_tenth_db <= 420) return 0;
  return Number((((state.fm.gain_tenth_db - 420) / 76) * 2.4).toFixed(2));
}

function computeSpectrumBins(nowMs: number): Uint8Array {
  const t = nowMs / 1000;
  const profile = currentProfile();
  const center = (SPECTRUM_BINS - 1) / 2;
  const out = new Uint8Array(SPECTRUM_BINS);

  const gainOffset = state.mode === 'fm' && !state.fm.gain_auto
    ? (state.fm.gain_tenth_db - 280) / 700
    : 0;

  if (state.mode === 'fm') {
    const hzPerBin = state.span_hz / SPECTRUM_BINS;
    for (let i = 0; i < SPECTRUM_BINS; i++) {
      const binFreq = state.frequency_hz + (i - center) * hzPerBin;
      let level =
        0.11 +
        gainOffset * 0.25 +
        0.025 * Math.sin(i * 0.67 + t * 2.9) +
        0.02 * Math.cos(i * 1.7 - t * 5.8) +
        (Math.random() - 0.5) * 0.05;

      for (const st of SIMULATED_FM_STATIONS) {
        const diffHz = binFreq - st.frequency_hz;
        if (Math.abs(diffHz) > 350000) continue;
        const relStrength = clamp((st.strengthDbfs + 42) / 30, 0.2, 0.92);
        const bwSigma = Math.max(45000, hzPerBin * 1.35);
        const mod = 0.88 + 0.09 * Math.sin(t * 3.1 + st.frequency_hz * 1e-6);
        const sideband =
          0.11 * (0.5 + 0.5 * Math.sin(t * 9.1 + i * 0.85)) *
          Math.exp(-0.5 * (diffHz / (bwSigma * 1.6)) ** 2);
        level +=
          (relStrength * mod + gainOffset * 0.4) *
            Math.exp(-0.5 * (diffHz / bwSigma) ** 2) +
          sideband;
      }
      out[i] = Math.round(clamp(level, 0, 1) * 255);
    }
    return out;
  }

  if (state.mode === 'lora') {
    const hzPerBin = state.span_hz / SPECTRUM_BINS;
    const halfBw = 125000; // 250 kHz LongFast channel
    const burst = loraSim.isBurstActive(nowMs);
    const periodicPulse = !burst && Math.sin(t * 0.75) > 0.88;
    const active = burst || periodicPulse;
    const burstAmp = burst ? 0.68 : periodicPulse ? 0.42 : 0.06;

    for (let i = 0; i < SPECTRUM_BINS; i++) {
      const binOffsetHz = (i - center) * hzPerBin;
      const noiseFloor =
        0.1 +
        0.024 * Math.sin(i * 0.81 + t * 3.4) +
        0.02 * Math.cos(i * 1.65 - t * 6.2) +
        (Math.random() - 0.5) * 0.055;
      // Flat-topped 250 kHz LoRa CSS burst inside ±125 kHz with steep shoulders
      const edgeNorm = Math.abs(binOffsetHz) / halfBw;
      let loraShape = 0;
      if (active) {
        if (edgeNorm <= 0.92) {
          loraShape = burstAmp * (0.9 + 0.1 * Math.sin(i * 1.9 + t * 22));
        } else if (edgeNorm < 1.35) {
          const drop = (edgeNorm - 0.92) / 0.43;
          loraShape = burstAmp * Math.max(0, 1 - drop * drop);
        }
      }
      // Occasional ISM spur off-channel
      const spur =
        0.16 *
        (0.5 + 0.5 * Math.sin(t * 2.3)) *
        gaussian(i, center + 18, 1.8);
      out[i] = Math.round(clamp(noiseFloor + loraShape + spur, 0, 1) * 255);
    }
    return out;
  }

  if (state.mode === 'am') {
    return amSim.computeSpectrumBins(nowMs, SPECTRUM_BINS);
  }

  if (state.mode === 'shortwave') {
    return swSim.computeSpectrumBins(nowMs, SPECTRUM_BINS);
  }

  const mainPulse =
    0.8 + 0.09 * Math.sin(t * 2.1) + 0.05 * Math.sin(t * 5.7 + 0.8);

  for (let i = 0; i < SPECTRUM_BINS; i++) {
    const noiseFloor =
      0.1 +
      0.03 * Math.sin(i * 0.73 + t * 3.1) +
      0.025 * Math.cos(i * 1.9 - t * 6.4) +
      (Math.random() - 0.5) * 0.055;

    const mainLobe =
      mainPulse * gaussian(i, center, profile.carrierWidthBins * 0.55);

    const sideband =
      0.14 *
      (0.5 + 0.5 * Math.sin(t * 8.3 + i * 0.9)) *
      gaussian(i, center, profile.carrierWidthBins * 1.15);

    let level = noiseFloor + mainLobe + sideband;

    for (let k = 0; k < profile.neighbors.length; k++) {
      const n = profile.neighbors[k];
      const mod = 0.85 + 0.15 * Math.sin(t * (1.7 + k * 0.9) + k * 2.1);
      level += n.strength * mod * gaussian(i, center + n.offsetBin, n.width * 0.55);
    }

    out[i] = Math.round(clamp(level, 0, 1) * 255);
  }

  return out;
}

function formatClock(date: Date): { clock: string; dateStr: string } {
  const pad = (n: number) => String(n).padStart(2, '0');
  const clock = `${pad(date.getHours())}:${pad(date.getMinutes())}:${pad(date.getSeconds())}`;
  const dateStr = `${date.getFullYear()}-${pad(date.getMonth() + 1)}-${pad(date.getDate())}`;
  return { clock, dateStr };
}

function resolveFmStationMeta() {
  if (state.mode !== 'fm') {
    return {
      stereo: false,
      rds_carrier: false,
      rds_locked: false,
      program_service: '',
      radio_text: '',
      pi_code: '',
      program_type: '',
      baseSignalDbfs: currentProfile().baseSignalDbfs,
      matched: null as SimulatedFmStation | null,
    };
  }
  const matched = findMatchedFmStation(state.frequency_hz);
  if (!matched) {
    return {
      stereo: false,
      rds_carrier: false,
      rds_locked: false,
      program_service: '',
      radio_text: '',
      pi_code: '',
      program_type: '',
      baseSignalDbfs: -42.5,
      matched: null as SimulatedFmStation | null,
    };
  }
  const detunePenalty = Math.abs(matched.frequency_hz - state.frequency_hz) / 5000;
  return {
    stereo: matched.stereo && detunePenalty < 6,
    rds_carrier: matched.rds,
    rds_locked: matched.rds && detunePenalty < 4,
    program_service: matched.ps,
    radio_text: matched.rt,
    pi_code: matched.pi,
    program_type: matched.pty,
    baseSignalDbfs: matched.strengthDbfs - detunePenalty,
    matched,
  };
}

function buildStatusPayload(): Record<string, unknown> {
  const now = Date.now();
  const t = now / 1000;
  const bins = computeSpectrumBins(now);
  const fmMeta = resolveFmStationMeta();

  const manualGainDelta =
    state.mode === 'fm' && !state.fm.gain_auto
      ? (state.fm.gain_tenth_db - 280) / 35
      : 0;

  const signalDbfs =
    state.mode === 'am'
      ? amSim.computeSignalDbfs(now)
      : state.mode === 'shortwave'
        ? swSim.computeSignalDbfs(now)
        : state.mode === 'adsb'
          ? adsbSim.computeStrongestSignalDbfs(now)
          : Number(
              clamp(
                fmMeta.baseSignalDbfs +
                  manualGainDelta +
                  1.2 * Math.sin(t * 1.3) +
                  0.5 * Math.cos(t * 3.7),
                -88,
                -2,
              ).toFixed(1),
            );

  // Pre-AGC programme levels matching fm_dashboard.cpp (-10..+20 range on active FM stations)
  const fmActiveProgram = state.mode === 'fm' && fmMeta.matched !== null;
  const audioBandActive =
    state.mode !== 'lora' &&
    state.mode !== 'p25' &&
    (state.mode !== 'adsb' || adsbSim.isAtcListening());
  const audioOn = state.sound_enabled && state.volume > 0 && audioBandActive;
  let leftDbfs = -90;
  let rightDbfs = -90;
  if (audioOn) {
    const volNorm = clamp(state.volume / 255, 0, 1);
    if (fmActiveProgram) {
      const volScale = 0.4 + volNorm * 0.6;
      leftDbfs = Number(
        (
          (8.5 + 6.5 * Math.sin(t * 3.2) + 3.2 * Math.cos(t * 7.4)) *
          volScale
        ).toFixed(1),
      );
      rightDbfs = Number(
        (
          (8.2 + 6.1 * Math.cos(t * 2.8 + 0.5) + 3.4 * Math.sin(t * 6.8)) *
          volScale
        ).toFixed(1),
      );
    } else {
      const base = -8 + volNorm * 6;
      leftDbfs = Number((base + 1.8 * Math.sin(t * 4.5)).toFixed(1));
      rightDbfs = Number((base + 1.8 * Math.cos(t * 4.1)).toFixed(1));
    }
  }

  const { clock, dateStr } = formatClock(new Date(now));

  return {
    wifi_ip: state.wifi_ip,
    wifi_connected: state.wifi_connected,
    usb_connected: state.usb_connected,
    rtl_ready: state.rtl_ready,
    receiving: state.receiving,
    sound_enabled: state.sound_enabled,
    stereo: fmMeta.stereo,
    rds_carrier: fmMeta.rds_carrier,
    rds_locked: fmMeta.rds_locked,
    program_service: fmMeta.program_service,
    radio_text: fmMeta.radio_text,
    pi_code: fmMeta.pi_code,
    recording: state.recording,
    mode:
      state.mode === 'shortwave'
        ? swSim.getEffectiveMode()
        : state.mode === 'adsb' && adsbSim.isAtcListening()
          ? 'AM'
          : currentProfile().firmwareMode,
    frequency_hz: state.frequency_hz,
    requested_frequency_hz: state.requested_frequency_hz,
    span_hz: state.span_hz,
    step_hz: state.step_hz,
    filter_bandwidth_hz: state.filter_bandwidth_hz,
    effective_sps: state.effective_sps,
    battery_percent: state.battery_percent,
    signal_dbfs: signalDbfs,
    left_dbfs: leftDbfs,
    right_dbfs: rightDbfs,
    volume: state.volume,
    clock,
    date: dateStr,
    recent: state.recent,
    spectrum: Array.from(bins),
    web: { enabled: true },
  };
}

function buildPreviewStatePayload(): Record<string, unknown> {
  const fmMeta = resolveFmStationMeta();
  const now = Date.now();
  const dspJitter = Math.round(42 + 4 * Math.sin(now / 1700));
  const ringJitter = Math.round(28 + 6 * Math.cos(now / 2100));

  return {
    simulated: true,
    hardware_attached: false,
    deployment_profile: 'preview-sim',
    notice:
      'Simulated preview backend running in AI Studio (no ESP32-P4 or RTL-SDR USB hardware attached).',
    fm: {
      presets_hz: state.fm.presets_hz,
      preset_index: state.fm.preset_index,
      preset_count: state.fm.presets_hz.length,
      gain_auto: state.fm.gain_auto,
      gain_auto_selecting: state.fm.gain_auto_selecting,
      gain_tenth_db: state.fm.gain_tenth_db,
      gain_steps_tenth_db: RTL_GAIN_STEPS_TENTH_DB,
      clipping_percent: computeClippingPercent(),
      graphics_enabled: state.fm.graphics_enabled,
      preset_scanning: state.fm.preset_scanning,
      program_type: fmMeta.program_type,
      target_sps: state.target_sps,
      usb_overruns: state.fm.usb_overruns,
      consumer_drops: state.fm.consumer_drops,
      audio_underruns: state.fm.audio_underruns,
      dsp_percent: dspJitter,
      audio_ring_pressure_percent: ringJitter,
      last_error: state.fm.last_error,
      step_options_hz: FM_STEP_OPTIONS,
      filter_options_hz: FM_FILTER_OPTIONS,
      simulated_stations: SIMULATED_FM_STATIONS.map((s) => ({
        frequency_hz: s.frequency_hz,
        ps: s.ps,
        pty: s.pty,
      })),
    },
    ft8: ft8Sim.getStatePayload(),
    lora: loraSim.getStatePayload(),
    am: amSim.getStatePayload(),
    shortwave: swSim.getStatePayload(),
    adsb: adsbSim.getStatePayload(),
    sstv: sstvSim.getStatePayload(),
    acars: acarsSim.getStatePayload(),
  };
}

// ORCA v1 binary audio packet encoder (mirrors apps/orcsdr-tab5/ui/web_audio_protocol.hpp)
function encodeOrcaPacket(
  generation: number,
  position: bigint,
  discontinuity: boolean,
  pcm: Int16Array,
): Buffer {
  const frames = pcm.length;
  const buf = Buffer.allocUnsafe(ORCA_HEADER_BYTES + frames * 2);
  buf.writeUInt32LE(0x4143524f, 0);
  buf.writeUInt16LE(1, 4);
  buf.writeUInt16LE(ORCA_HEADER_BYTES, 6);
  buf.writeUInt32LE(generation >>> 0, 8);
  buf.writeBigUInt64LE(position, 12);
  buf.writeUInt32LE(ORCA_SAMPLE_RATE, 20);
  buf.writeUInt16LE(frames, 24);
  buf.writeUInt8(1, 26);
  buf.writeUInt8(1, 27);
  buf.writeUInt32LE(discontinuity ? 1 : 0, 28);

  for (let i = 0; i < frames; i++) {
    buf.writeInt16LE(pcm[i], ORCA_HEADER_BYTES + i * 2);
  }
  return buf;
}

function synthesizeAudioBlock(
  out: Int16Array,
  sampleRate: number,
  phaseRef: { sampleIndex: number },
): void {
  // Firmware main.cpp:8428 skips demodulate_home() -> web_audio::publish() on LoRa, P25, ADS-B (unless ATC listen active).
  const audioBandActive =
    state.mode !== 'lora' &&
    state.mode !== 'p25' &&
    (state.mode !== 'adsb' || adsbSim.isAtcListening());
  const gain =
    state.sound_enabled && audioBandActive ? (clamp(state.volume, 0, 255) / 255) * 0.14 : 0;
  if (gain <= 0.0001) {
    out.fill(0);
    phaseRef.sampleIndex += out.length;
    return;
  }

  if (state.mode === 'adsb' && adsbSim.isAtcListening()) {
    for (let i = 0; i < out.length; i++) {
      const idx = phaseRef.sampleIndex + i;
      const t = idx / sampleRate;
      const burstGate = Math.sin(2 * Math.PI * 0.22 * t) > -0.15 ? 1 : 0.15;
      const voice =
        (0.45 * Math.sin(2 * Math.PI * 410 * t) +
          0.35 * Math.sin(2 * Math.PI * 860 * t) +
          0.2 * Math.sin(2 * Math.PI * 1340 * t)) *
        (0.5 + 0.5 * Math.sin(2 * Math.PI * 4.2 * t));
      const amStatic = (Math.random() * 2 - 1) * 0.24;
      const sample = clamp((voice * 0.32 * burstGate + amStatic) * gain, -0.95, 0.95);
      out[i] = Math.round(sample * 32767);
    }
    phaseRef.sampleIndex += out.length;
    return;
  }

  const fmMeta = resolveFmStationMeta();
  const amStation = state.mode === 'am' ? amSim.findMatchedStation() : null;
  const swState = state.mode === 'shortwave' ? swSim.getStatePayload() : null;
  const swSignal = state.mode === 'shortwave' ? swSim.findMatchedSignal() : null;
  if (swState && !swState.dsp_metrics.squelch_open) {
    out.fill(0);
    phaseRef.sampleIndex += out.length;
    return;
  }
  const effectiveGain =
    swState && swState.dsp.audio_boost ? Math.min(0.45, gain * 1.75) : gain;
  const hasFmStation = state.mode === 'fm' && fmMeta.matched !== null;
  const hasAmStation = state.mode === 'am' && amStation !== null;
  const hasSwSignal = state.mode === 'shortwave' && swSignal !== null;
  const baseHz = hasFmStation
    ? fmMeta.matched!.toneHz
    : hasAmStation
      ? amStation!.tone_hz
      : hasSwSignal
        ? swSignal!.tone_hz
        : state.mode === 'weather'
          ? 520
          : 220;
  const swNrFactor =
    swState?.dsp.noise_reduction === 'high'
      ? 0.45
      : swState?.dsp.noise_reduction === 'low'
        ? 0.72
        : 1.0;

  for (let i = 0; i < out.length; i++) {
    const idx = phaseRef.sampleIndex + i;
    const t = idx / sampleRate;
    if (
      (state.mode === 'fm' && !hasFmStation) ||
      (state.mode === 'am' && !hasAmStation) ||
      (state.mode === 'shortwave' && !hasSwSignal)
    ) {
      // Static inter-station noise when untuned
      const noiseAmp =
        state.mode === 'shortwave' ? 0.24 * swNrFactor : state.mode === 'am' ? 0.22 : 0.28;
      const hiss = (Math.random() * 2 - 1) * noiseAmp * effectiveGain;
      out[i] = Math.round(clamp(hiss, -0.95, 0.95) * 32767);
    } else {
      const env =
        0.65 +
        0.35 *
          Math.sin(2 * Math.PI * (state.mode === 'shortwave' ? 0.28 : state.mode === 'am' ? 0.5 : 0.35) * t);
      const clarShift = swState && swState.mode !== 'AM' ? swState.clarifier_hz * 0.08 : 0;
      const pitch = Math.max(120, baseHz + clarShift);
      let tone =
        0.55 * Math.sin(2 * Math.PI * pitch * t) +
        0.28 * Math.sin(2 * Math.PI * pitch * 1.5 * t) +
        0.17 * Math.sin(2 * Math.PI * pitch * 2.0 * t);
      if (swSignal?.heterodyne_hz && !swState?.dsp.auto_notch) {
        tone += 0.22 * Math.sin(2 * Math.PI * swSignal.heterodyne_hz * t);
      }
      const rfNoise =
        (Math.random() * 2 - 1) *
        (state.mode === 'shortwave' ? 0.14 * swNrFactor : state.mode === 'am' ? 0.12 : 0.08);
      const sample = clamp((tone * env * 0.45 + rfNoise) * effectiveGain, -0.95, 0.95);
      out[i] = Math.round(sample * 32767);
    }
  }
  phaseRef.sampleIndex += out.length;
}

function buildWavClip(): Buffer {
  const pcm = new Int16Array(WAV_CLIP_SAMPLES);
  synthesizeAudioBlock(pcm, WAV_SAMPLE_RATE, { sampleIndex: Math.floor(Date.now() * 16) });
  const dataBytes = pcm.length * 2;
  const buf = Buffer.allocUnsafe(44 + dataBytes);
  buf.write('RIFF', 0, 'ascii');
  buf.writeUInt32LE(36 + dataBytes, 4);
  buf.write('WAVEfmt ', 8, 'ascii');
  buf.writeUInt32LE(16, 16);
  buf.writeUInt16LE(1, 20);
  buf.writeUInt16LE(1, 22);
  buf.writeUInt32LE(WAV_SAMPLE_RATE, 24);
  buf.writeUInt32LE(WAV_SAMPLE_RATE * 2, 28);
  buf.writeUInt16LE(2, 32);
  buf.writeUInt16LE(16, 34);
  buf.write('data', 36, 'ascii');
  buf.writeUInt32LE(dataBytes, 40);
  for (let i = 0; i < pcm.length; i++) {
    buf.writeInt16LE(pcm[i], 44 + i * 2);
  }
  return buf;
}

// Mirrors apps/orcsdr-tab5/ui/web_command.hpp exact grammar (no whitespace tolerance)
function applyFirmwareAction(rawBody: string): boolean {
  if (!rawBody || rawBody.length >= 48) return false;
  const body = rawBody;

  switch (body) {
    case 'volume_down':
      state.volume = Math.max(0, state.volume - 16);
      return true;
    case 'volume_up':
      state.volume = Math.min(255, state.volume + 16);
      return true;
    case 'sound_toggle':
      state.sound_enabled = !state.sound_enabled;
      return true;
    case 'span_down': {
      const idx = SPAN_STEPS.findIndex((s) => s >= state.span_hz);
      state.span_hz = SPAN_STEPS[Math.max(0, (idx <= 0 ? 1 : idx) - 1)];
      if (state.mode === 'am') amSim.syncExternalSpan(state.span_hz);
      if (state.mode === 'shortwave') swSim.syncExternalSpan(state.span_hz);
      return true;
    }
    case 'span_up': {
      const idx = SPAN_STEPS.findIndex((s) => s >= state.span_hz);
      const next = idx < 0 ? SPAN_STEPS.length - 1 : Math.min(SPAN_STEPS.length - 1, idx + 1);
      state.span_hz = SPAN_STEPS[next];
      if (state.mode === 'am') amSim.syncExternalSpan(state.span_hz);
      if (state.mode === 'shortwave') swSim.syncExternalSpan(state.span_hz);
      return true;
    }
    case 'step_down': {
      const nextHz = state.frequency_hz - state.step_hz;
      const minHz = state.mode === 'fm' ? FM_MIN_HZ : 24000;
      state.frequency_hz = Math.max(minHz, nextHz);
      state.requested_frequency_hz = state.frequency_hz;
      if (state.mode === 'fm') syncPresetIndex();
      if (state.mode === 'shortwave') swSim.syncExternalFrequency(state.frequency_hz);
      return true;
    }
    case 'step_up': {
      const nextHz = state.frequency_hz + state.step_hz;
      const maxHz = state.mode === 'fm' ? FM_MAX_HZ : 1766000000;
      state.frequency_hz = Math.min(maxHz, nextHz);
      state.requested_frequency_hz = state.frequency_hz;
      if (state.mode === 'fm') syncPresetIndex();
      if (state.mode === 'shortwave') swSim.syncExternalFrequency(state.frequency_hz);
      return true;
    }
    default:
      break;
  }

  if (body.startsWith('tune=')) {
    const digits = body.slice(5);
    if (!/^\d+$/.test(digits)) return false;
    const hz = Number(digits);
    if (!Number.isSafeInteger(hz) || hz < 24000 || hz > 1766000000) return false;
    state.frequency_hz =
      state.mode === 'fm' ? clamp(hz, FM_MIN_HZ, FM_MAX_HZ) : hz;
    state.requested_frequency_hz = state.frequency_hz;
    if (state.mode === 'fm') syncPresetIndex();
    if (state.mode === 'lora') loraSim.syncExternalFrequency(state.frequency_hz);
    if (state.mode === 'shortwave') swSim.syncExternalFrequency(state.frequency_hz);
    return true;
  }

  if (body.startsWith('open=')) {
    const id = body.slice(5);
    const profile = MODE_PROFILES[id];
    if (!profile) return false;
    adsbSim.syncExternalExitAtc();
    state.mode = profile.mode;
    const freq =
      id === 'lora'
        ? loraSim.getFrequencyHz()
        : id === 'am'
          ? amSim.getFrequencyHz()
          : id === 'shortwave'
            ? swSim.getFrequencyHz()
            : profile.frequency_hz;
    state.frequency_hz = freq;
    state.requested_frequency_hz = freq;
    state.span_hz =
      id === 'am'
        ? amSim.getSpanHz()
        : id === 'shortwave'
          ? swSim.getSpanHz()
          : profile.span_hz;
    state.step_hz =
      id === 'am'
        ? amSim.getStepHz()
        : id === 'shortwave'
          ? swSim.getStepHz()
          : profile.step_hz;
    state.filter_bandwidth_hz =
      id === 'am'
        ? amSim.getFilterBandwidthHz()
        : id === 'shortwave'
          ? swSim.getEffectiveFilterBandwidthHz()
          : profile.filter_bandwidth_hz;
    state.effective_sps = profile.effective_sps;
    state.target_sps = profile.target_sps;
    state.audioGeneration += 1;
    if (id !== 'home') recordRecent(id);
    if (id === 'fm') syncPresetIndex();
    return true;
  }

  return false;
}

// Preview-only simulated FM controls (not yet in Tab5 web_command.hpp)
function applyPreviewFmCommand(action: string, value?: number): boolean {
  switch (action) {
    case 'seek_up': {
      const sorted = [...SIMULATED_FM_STATIONS].sort((a, b) => a.frequency_hz - b.frequency_hz);
      const next =
        sorted.find((s) => s.frequency_hz > state.frequency_hz + 20000) ?? sorted[0];
      state.mode = 'fm';
      state.frequency_hz = next.frequency_hz;
      state.requested_frequency_hz = next.frequency_hz;
      syncPresetIndex();
      return true;
    }
    case 'seek_down': {
      const sorted = [...SIMULATED_FM_STATIONS].sort((a, b) => b.frequency_hz - a.frequency_hz);
      const prev =
        sorted.find((s) => s.frequency_hz < state.frequency_hz - 20000) ?? sorted[0];
      state.mode = 'fm';
      state.frequency_hz = prev.frequency_hz;
      state.requested_frequency_hz = prev.frequency_hz;
      syncPresetIndex();
      return true;
    }
    case 'save_preset': {
      const exists = state.fm.presets_hz.findIndex(
        (hz) => Math.abs(hz - state.frequency_hz) < 10000,
      );
      if (exists >= 0) {
        state.fm.preset_index = exists + 1;
        return true;
      }
      if (state.fm.presets_hz.length < FM_MAX_PRESETS) {
        state.fm.presets_hz.push(state.frequency_hz);
      } else {
        state.fm.presets_hz[FM_MAX_PRESETS - 1] = state.frequency_hz;
      }
      state.fm.presets_hz.sort((a, b) => a - b);
      syncPresetIndex();
      return true;
    }
    case 'delete_preset': {
      if (typeof value !== 'number') return false;
      state.fm.presets_hz = state.fm.presets_hz.filter((hz) => hz !== value);
      syncPresetIndex();
      return true;
    }
    case 'scan_presets': {
      state.fm.preset_scanning = true;
      setTimeout(() => {
        state.fm.presets_hz = SIMULATED_FM_STATIONS.slice(0, FM_MAX_PRESETS).map(
          (s) => s.frequency_hz,
        );
        state.fm.preset_scanning = false;
        syncPresetIndex();
      }, 900);
      return true;
    }
    case 'step_cycle': {
      const idx = FM_STEP_OPTIONS.indexOf(state.step_hz);
      state.step_hz = FM_STEP_OPTIONS[(idx + 1) % FM_STEP_OPTIONS.length];
      return true;
    }
    case 'filter_down': {
      const idx = FM_FILTER_OPTIONS.findIndex((bw) => bw >= state.filter_bandwidth_hz);
      state.filter_bandwidth_hz = FM_FILTER_OPTIONS[Math.max(0, (idx <= 0 ? 1 : idx) - 1)];
      return true;
    }
    case 'filter_up': {
      const idx = FM_FILTER_OPTIONS.findIndex((bw) => bw >= state.filter_bandwidth_hz);
      const next =
        idx < 0
          ? FM_FILTER_OPTIONS.length - 1
          : Math.min(FM_FILTER_OPTIONS.length - 1, idx + 1);
      state.filter_bandwidth_hz = FM_FILTER_OPTIONS[next];
      return true;
    }
    case 'gain_auto': {
      state.fm.gain_auto = true;
      state.fm.gain_auto_selecting = true;
      setTimeout(() => {
        state.fm.gain_auto_selecting = false;
        state.fm.gain_tenth_db = 280;
      }, 450);
      return true;
    }
    case 'gain_tenth_db': {
      if (typeof value !== 'number' || !Number.isFinite(value)) return false;
      // Snap to nearest RTL-SDR gain step
      let nearest = RTL_GAIN_STEPS_TENTH_DB[0];
      let bestDiff = Infinity;
      for (const step of RTL_GAIN_STEPS_TENTH_DB) {
        const diff = Math.abs(step - value);
        if (diff < bestDiff) {
          bestDiff = diff;
          nearest = step;
        }
      }
      state.fm.gain_auto = false;
      state.fm.gain_auto_selecting = false;
      state.fm.gain_tenth_db = nearest;
      return true;
    }
    case 'graphics_toggle':
      state.fm.graphics_enabled = !state.fm.graphics_enabled;
      return true;
    case 'recording_toggle':
      state.recording = !state.recording;
      return true;
    default:
      return false;
  }
}

async function start(): Promise<void> {
  const app = express();
  app.disable('x-powered-by');

  // Legacy unmodified Mission Control TV console preserved verbatim at /legacy
  app.get('/legacy', async (_req, res) => {
    try {
      const html = await fs.readFile(WEB_CONSOLE_HTML, 'utf-8');
      res.setHeader('Content-Type', 'text/html; charset=utf-8');
      res.setHeader('Cache-Control', 'no-store');
      res.send(html);
    } catch (err) {
      console.error('Failed to read web_console.html:', err);
      res.status(500).type('text/plain').send('Web console asset missing');
    }
  });

  app.get('/badge.png', async (_req, res) => {
    try {
      const png = await fs.readFile(ORC_BADGE_PNG);
      res.setHeader('Content-Type', 'image/png');
      res.setHeader('Cache-Control', 'public, max-age=86400');
      res.send(png);
    } catch (err) {
      console.error('Failed to read orc_badge_104.png:', err);
      res.status(404).type('text/plain').send('not found');
    }
  });

  app.get('/web_audio.js', async (_req, res) => {
    try {
      const script = await fs.readFile(WEB_AUDIO_JS, 'utf-8');
      res.setHeader('Content-Type', 'application/javascript; charset=utf-8');
      res.setHeader('Cache-Control', 'no-store');
      res.send(script);
    } catch (err) {
      console.error('Failed to read web_audio.js:', err);
      res.status(404).type('text/plain').send('not found');
    }
  });

  // ---- Existing Tab5 Firmware API Surface (web_console.cpp contract) ----
  app.get('/api/status', (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    res.json(buildStatusPayload());
  });

  app.get('/api/spectrum', (_req, res) => {
    const bins = computeSpectrumBins(Date.now());
    res.setHeader('Content-Type', 'application/octet-stream');
    res.setHeader('Cache-Control', 'no-store');
    res.send(Buffer.from(bins));
  });

  app.get(['/api/audio', '/api/audio.wav'], (_req, res) => {
    const wav = buildWavClip();
    res.setHeader('Content-Type', 'audio/wav');
    res.setHeader('Cache-Control', 'no-store');
    res.setHeader('Accept-Ranges', 'none');
    res.send(wav);
  });

  app.get('/api/sstv', (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    res.json(sstvSim.getExportJson());
  });

  app.get('/api/sstv/preview', (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const bmp = sstvSim.getExportPreviewBmp();
    if (!bmp) {
      res.status(404).type('text/plain').send('none');
      return;
    }
    res.setHeader('Content-Type', 'image/bmp');
    res.send(bmp);
  });

  app.post('/api/action', express.text({ type: '*/*', limit: '64b' }), (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    res.setHeader('Content-Type', 'text/plain');

    const origin = req.headers.origin;
    const host = req.headers.host;
    if (origin && host) {
      try {
        const originHost = new URL(origin).host;
        if (originHost !== host) {
          res.status(403).send('origin rejected');
          return;
        }
      } catch {
        res.status(403).send('origin rejected');
        return;
      }
    }

    if (typeof req.body !== 'string' || req.body.length === 0 || req.body.length >= 48) {
      res.status(400).send('invalid length');
      return;
    }

    if (!applyFirmwareAction(req.body)) {
      res.status(400).send('unknown');
      return;
    }

    res.status(202).send('ok');
  });

  // ---- Preview-Only Simulation Endpoints (not present on Tab5 hardware) ----
  app.get('/api/preview/state', (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    res.json(buildPreviewStatePayload());
  });

  app.post('/api/preview/fm', express.json({ limit: '4kb' }), (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const action = typeof req.body?.action === 'string' ? req.body.action : '';
    const value = typeof req.body?.value === 'number' ? req.body.value : undefined;
    if (!applyPreviewFmCommand(action, value)) {
      res.status(400).json({ ok: false, error: 'unknown preview fm command' });
      return;
    }
    res.status(202).json({ ok: true, preview: buildPreviewStatePayload() });
  });

  app.post('/api/preview/ft8', express.json({ limit: '4kb' }), (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const action = typeof req.body?.action === 'string' ? req.body.action : '';
    const value =
      typeof req.body?.value === 'number' ||
      typeof req.body?.value === 'string' ||
      typeof req.body?.value === 'boolean'
        ? req.body.value
        : undefined;
    if (!ft8Sim.applyCommand(action, value)) {
      res.status(400).json({ ok: false, error: 'unknown preview ft8 command' });
      return;
    }
    res.status(202).json({ ok: true, preview: buildPreviewStatePayload() });
  });

  app.get('/api/preview/ft8/waterfall', (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    res.json(ft8Sim.getWaterfallPayload());
  });

  app.get('/api/preview/ft8/world', async (_req, res) => {
    try {
      const world = await loadFt8WorldData(ROOT_DIR);
      res.setHeader('Cache-Control', 'public, max-age=86400');
      res.json(world);
    } catch (err) {
      console.error('Failed to load ft8_world_data.cpp:', err);
      res.status(500).json({ error: 'failed to parse ft8_world_data.cpp' });
    }
  });

  app.post('/api/preview/lora', express.json({ limit: '4kb' }), (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const action = typeof req.body?.action === 'string' ? req.body.action : '';
    const value =
      typeof req.body?.value === 'number' ||
      typeof req.body?.value === 'string' ||
      typeof req.body?.value === 'boolean'
        ? req.body.value
        : undefined;
    if (!loraSim.applyCommand(action, value)) {
      res.status(400).json({ ok: false, error: 'unknown preview lora command' });
      return;
    }
    res.status(202).json({ ok: true, preview: buildPreviewStatePayload() });
  });

  app.get('/api/preview/lora/export.csv', (_req, res) => {
    const csv = loraSim.buildCsvExport();
    res.setHeader('Content-Type', 'text/csv; charset=utf-8');
    res.setHeader('Content-Disposition', 'attachment; filename="orcsdr_lora_preview.csv"');
    res.setHeader('Cache-Control', 'no-store');
    res.send(csv);
  });

  app.post('/api/preview/am', express.json({ limit: '4kb' }), (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const action = typeof req.body?.action === 'string' ? req.body.action : '';
    const value =
      typeof req.body?.value === 'number' ||
      typeof req.body?.value === 'string' ||
      typeof req.body?.value === 'boolean'
        ? req.body.value
        : undefined;
    if (action === 'recording_toggle') {
      state.recording = !state.recording;
      res.status(202).json({ ok: true, preview: buildPreviewStatePayload() });
      return;
    }
    if (!amSim.applyCommand(action, value)) {
      res.status(400).json({ ok: false, error: 'unknown preview am command' });
      return;
    }
    res.status(202).json({ ok: true, preview: buildPreviewStatePayload() });
  });

  app.post('/api/preview/shortwave', express.json({ limit: '8kb' }), (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const action = typeof req.body?.action === 'string' ? req.body.action : '';
    const value =
      typeof req.body?.value === 'number' ||
      typeof req.body?.value === 'string' ||
      typeof req.body?.value === 'boolean'
        ? req.body.value
        : undefined;
    const label = typeof req.body?.label === 'string' ? req.body.label : undefined;
    const notes = typeof req.body?.notes === 'string' ? req.body.notes : undefined;
    const antenna = typeof req.body?.antenna === 'string' ? req.body.antenna : undefined;
    if (!swSim.applyCommand(action, { value, label, notes, antenna })) {
      res.status(400).json({ ok: false, error: 'unknown preview shortwave command' });
      return;
    }
    res.status(202).json({ ok: true, preview: buildPreviewStatePayload() });
  });

  app.get('/api/preview/shortwave/export.csv', (_req, res) => {
    const csv = swSim.buildLogsCsv();
    res.setHeader('Content-Type', 'text/csv; charset=utf-8');
    res.setHeader(
      'Content-Disposition',
      'attachment; filename="orcsdr_shortwave_logbook.csv"',
    );
    res.setHeader('Cache-Control', 'no-store');
    res.send(csv);
  });

  app.get('/api/preview/shortwave/export.adif', (_req, res) => {
    const adif = swSim.buildLogsAdif();
    res.setHeader('Content-Type', 'text/plain; charset=utf-8');
    res.setHeader(
      'Content-Disposition',
      'attachment; filename="orcsdr_shortwave_logbook.adi"',
    );
    res.setHeader('Cache-Control', 'no-store');
    res.send(adif);
  });

  app.post('/api/preview/adsb', express.json({ limit: '4kb' }), (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const action = typeof req.body?.action === 'string' ? req.body.action : '';
    const value =
      typeof req.body?.value === 'number' ||
      typeof req.body?.value === 'string' ||
      typeof req.body?.value === 'boolean'
        ? req.body.value
        : undefined;
    const latitude = typeof req.body?.latitude === 'number' ? req.body.latitude : undefined;
    const longitude = typeof req.body?.longitude === 'number' ? req.body.longitude : undefined;
    if (!adsbSim.applyCommand(action, { value, latitude, longitude })) {
      res.status(400).json({ ok: false, error: 'unknown preview adsb command' });
      return;
    }
    res.status(202).json({ ok: true, preview: buildPreviewStatePayload() });
  });

  app.post('/api/preview/sstv', express.json({ limit: '4kb' }), (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const action = typeof req.body?.action === 'string' ? req.body.action : '';
    const value =
      typeof req.body?.value === 'number' ||
      typeof req.body?.value === 'string' ||
      typeof req.body?.value === 'boolean'
        ? req.body.value
        : undefined;
    if (!sstvSim.applyCommand(action, { value })) {
      res.status(400).json({ ok: false, error: 'unknown preview sstv command' });
      return;
    }
    res.status(202).json({ ok: true, preview: buildPreviewStatePayload() });
  });

  app.get('/api/preview/sstv/image/:slot', (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const bmp = sstvSim.getPreviewFullBmp(req.params.slot);
    if (!bmp) {
      res.status(404).type('text/plain').send('none');
      return;
    }
    res.setHeader('Content-Type', 'image/bmp');
    res.send(bmp);
  });

  app.get('/api/preview/sstv/audio-comb', (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    res.json(sstvSim.getAudioCombPayload());
  });

  app.post('/api/preview/acars', express.json({ limit: '4kb' }), (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const action = typeof req.body?.action === 'string' ? req.body.action : '';
    const value =
      typeof req.body?.value === 'number' ||
      typeof req.body?.value === 'string' ||
      typeof req.body?.value === 'boolean'
        ? req.body.value
        : undefined;
    if (!acarsSim.applyCommand(action, value)) {
      res.status(400).json({ ok: false, error: 'unknown preview acars command' });
      return;
    }
    res.status(202).json({ ok: true, preview: buildPreviewStatePayload() });
  });

  // ---- Unified Web UI Frontend (Vite dev middleware or static dist/) ----
  if (!IS_PROD) {
    const { createServer: createViteServer } = await import('vite');
    const vite = await createViteServer({
      configFile: path.join(ROOT_DIR, 'vite.config.ts'),
      server: { middlewareMode: true, hmr: false },
      appType: 'spa',
    });
    app.use(vite.middlewares);
  } else {
    app.use(express.static(DIST_DIR));
    app.use(async (req, res, next) => {
      if (req.method !== 'GET' || req.path.startsWith('/api/')) {
        next();
        return;
      }
      try {
        const html = await fs.readFile(path.join(DIST_DIR, 'index.html'), 'utf-8');
        res.setHeader('Content-Type', 'text/html; charset=utf-8');
        res.send(html);
      } catch {
        res.status(500).type('text/plain').send('Web UI not built. Run npm run build.');
      }
    });
  }

  const server = http.createServer(app);
  const audioWss = new WebSocketServer({ noServer: true });
  const previewSpectrumWss = new WebSocketServer({ noServer: true });
  const MAX_PREVIEW_SPECTRUM_CLIENTS = 2;

  server.on('upgrade', (req, socket, head) => {
    const pathname = new URL(req.url ?? '/', `http://${req.headers.host ?? 'localhost'}`).pathname;
    if (pathname === '/api/audio/stream') {
      audioWss.handleUpgrade(req, socket, head, (ws) => {
        audioWss.emit('connection', ws, req);
      });
    } else if (pathname === '/api/preview/spectrum/stream') {
      // Enforce same-origin + 2-client ceiling mirroring ESP32-P4 socket constraints
      const origin = req.headers.origin;
      const host = req.headers.host;
      if (origin && host) {
        try {
          if (new URL(origin).host !== host) {
            socket.write('HTTP/1.1 403 Forbidden\r\n\r\n');
            socket.destroy();
            return;
          }
        } catch {
          socket.write('HTTP/1.1 403 Forbidden\r\n\r\n');
          socket.destroy();
          return;
        }
      }
      if (previewSpectrumWss.clients.size >= MAX_PREVIEW_SPECTRUM_CLIENTS) {
        socket.write('HTTP/1.1 503 Service Unavailable\r\n\r\n');
        socket.destroy();
        return;
      }
      previewSpectrumWss.handleUpgrade(req, socket, head, (ws) => {
        previewSpectrumWss.emit('connection', ws, req);
      });
    } else {
      socket.destroy();
    }
  });

  // Preview-only configurable binary spectrum frame stream (ORCS v1).
  // Distinct from real Tab5 firmware; computes peak-decimated frames from a real 2048-pt FFT over synthetic CU8 IQ.
  previewSpectrumWss.on('connection', async (ws: WebSocket, req) => {
    const { encodeOrcsFrame, ORCS_FLAG_DROPPED_PRIOR, ORCS_FLAG_PEAK_DECIMATED, ORCS_FLAG_SIMULATED } =
      await import('./web/src/dsp/orcsSpectrumProtocol.ts');
    const { ComplexFft, DEFAULT_SYNTH_CARRIERS, SyntheticCu8Generator, peakDecimateDbToUint8 } =
      await import('./web/src/dsp/sdrEngine.ts');

    const url = new URL(req.url ?? '/', `http://${req.headers.host ?? 'localhost'}`);
    const allowedBins = [64, 128, 256, 512, 1024];
    const allowedFfts = [512, 1024, 2048];
    const rawBins = Number(url.searchParams.get('bins') ?? 512);
    const rawFft = Number(url.searchParams.get('fft') ?? 2048);
    const rawFps = Number(url.searchParams.get('fps') ?? 20);
    const rawRate = Number(url.searchParams.get('rate') ?? state.effective_sps ?? 960000);
    const rawSpan = Number(url.searchParams.get('span') ?? state.span_hz ?? 960000);

    const binCount = allowedBins.includes(rawBins) ? rawBins : 512;
    const fftSize = allowedFfts.includes(rawFft) ? rawFft : 2048;
    const fps = clamp(Math.round(Number.isFinite(rawFps) ? rawFps : 20), 1, 30);
    const sampleRateSps = clamp(Math.round(Number.isFinite(rawRate) ? rawRate : 960000), 240000, 2048000);
    const spanHz = clamp(Math.round(Number.isFinite(rawSpan) ? rawSpan : sampleRateSps), 120000, sampleRateSps);

    const gen = new SyntheticCu8Generator({
      sampleRateSps,
      noiseAmp: 0.08,
      carriers: DEFAULT_SYNTH_CARRIERS,
    });
    const fft = new ComplexFft(fftSize);
    const iqBlock = new Uint8Array(fftSize * 2 * 2); // 2 Welch windows
    const binScratch = new Uint8Array(binCount);
    const dbFloor = -105;
    const dbSpan = 95;

    let seq = 0;
    let droppedPrior = false;
    const intervalMs = Math.max(33, Math.round(1000 / fps));

    const timer = setInterval(() => {
      if (ws.readyState !== WebSocket.OPEN) {
        clearInterval(timer);
        return;
      }
      // Explicit backpressure drop policy: drop whole frame rather than growing socket buffer
      if (ws.bufferedAmount > 65536) {
        seq += 1;
        droppedPrior = true;
        return;
      }
      gen.generate(iqBlock, fftSize * 2);
      const spec = fft.computeCu8Spectrum(iqBlock, 2);
      peakDecimateDbToUint8(spec.smoothDb, sampleRateSps, spanHz, binCount, dbFloor, dbSpan, binScratch);
      const flags =
        ORCS_FLAG_PEAK_DECIMATED |
        ORCS_FLAG_SIMULATED |
        (droppedPrior ? ORCS_FLAG_DROPPED_PRIOR : 0);
      droppedPrior = false;
      const frame = encodeOrcsFrame(
        {
          sequence: ++seq,
          centerHz: state.frequency_hz,
          sampleRateSps,
          spanHz,
          fftSize,
          binCount,
          dbFloor,
          dbSpan,
          flags,
        },
        binScratch,
      );
      ws.send(frame, { binary: true });
    }, intervalMs);

    ws.on('close', () => clearInterval(timer));
    ws.on('error', () => clearInterval(timer));
  });

  audioWss.on('connection', (ws: WebSocket) => {
    let generation = state.audioGeneration;
    let position = 0n;
    let firstPacket = true;
    const pcm = new Int16Array(ORCA_PACKET_FRAMES);
    const phaseRef = { sampleIndex: 0 };

    let nextDue = Date.now();
    const interval = setInterval(() => {
      if (ws.readyState !== WebSocket.OPEN) {
        clearInterval(interval);
        return;
      }

      const now = Date.now();
      let sent = 0;
      while (now >= nextDue && sent < 3) {
        let discontinuity = firstPacket;
        if (generation !== state.audioGeneration) {
          generation = state.audioGeneration;
          position = 0n;
          discontinuity = true;
        }
        firstPacket = false;

        synthesizeAudioBlock(pcm, ORCA_SAMPLE_RATE, phaseRef);
        const packet = encodeOrcaPacket(generation, position, discontinuity, pcm);
        position += BigInt(ORCA_PACKET_FRAMES);
        ws.send(packet, { binary: true });

        nextDue += 20;
        sent += 1;
      }
      if (now - nextDue > 100) {
        nextDue = now;
      }
    }, 10);

    ws.on('close', () => clearInterval(interval));
    ws.on('error', () => clearInterval(interval));
  });

  server.listen(PORT, HOST, () => {
    console.log(
      `OrcSDR Unified Web Server listening on http://${HOST}:${PORT} (${IS_PROD ? 'production' : 'development'})`,
    );
  });
}

void start();
