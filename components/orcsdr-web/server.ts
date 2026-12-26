import express from 'express';
import http from 'node:http';
import fs from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { WebSocketServer, WebSocket } from 'ws';
import { Ft8PreviewSimulator, loadFt8WorldData } from './server-ft8-sim.ts';
import { LoraPreviewSimulator } from './server-lora-sim.ts';
import { AmPreviewSimulator } from './server-am-sim.ts';
import { ShortwavePreviewSimulator } from './server-shortwave-sim.ts';
import { AdsbPreviewSimulator } from './server-adsb-sim.ts';
import { SstvPreviewSimulator } from './server-sstv-sim.ts';
import { AcarsPreviewSimulator } from './server-acars-sim.ts';
import { AisPreviewSimulator } from './server-ais-sim.ts';
import { ExtraSimManager, type ExtraSimKind } from './server-extra-sims.ts';
import { ReceiverBridge } from './receiver.ts';
import { radioCommand, type ReceiverStatus } from './receiver-backend.ts';
import { LiveSpectrum } from './live-spectrum.ts';
import { extraHostsFromEnv, refuseRequest, requestUrl } from './web-guard.ts';
import { Tab5SerialBackend } from './tab5-serial-backend.ts';
import { createBackend } from './backends.ts';
import { Recorder } from './recorder.ts';
import { backendSource, bridgeArgsFor, loadRtlTcpSetting, registerRecordingRoutes } from './recording-routes.ts';
import { existsSync } from 'node:fs';
import { defaultDataDir } from './paths.ts';

const PORT = Number(process.env.PORT ?? 3000);
// This computer only unless a bind address is given on purpose (ORCSDR_WEB_BIND,
// or HOST for older unit files).
const HOST = process.env.ORCSDR_WEB_BIND ?? process.env.HOST ?? '127.0.0.1';
const IS_PROD = process.env.NODE_ENV === 'production';

// The server and the web client live in components/orcsdr-web. The Tab5 assets it
// serves (web_console.html, web_audio.js, the badge, the FT8 world data, the SSTV
// test pattern) are read from a tree laid out like the repository: in a release
// package that is ./assets (copied at build time), in a checkout the repository
// root two levels up. ORCSDR_ROOT overrides both.
const WEB_ROOT = path.dirname(fileURLToPath(import.meta.url));
const ORCSDR_ROOT = process.env.ORCSDR_ROOT
  ? path.resolve(process.env.ORCSDR_ROOT)
  : existsSync(path.join(WEB_ROOT, 'assets', 'apps'))
    ? path.join(WEB_ROOT, 'assets')
    : path.resolve(WEB_ROOT, '..', '..');
const WEB_CONSOLE_HTML = path.join(ORCSDR_ROOT, 'apps/orcsdr-tab5/ui/web_console.html');
const WEB_AUDIO_JS = path.join(ORCSDR_ROOT, 'apps/orcsdr-tab5/ui/web_audio.js');
const ORC_BADGE_PNG = path.join(ORCSDR_ROOT, 'apps/orcsdr-tab5/main/orc_badge_104.png');
const DIST_DIR = path.join(WEB_ROOT, 'dist');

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

interface SimulatedHdSubchannel {
  index: number;
  label: string;
  name: string;
  genre: string;
  title: string;
  artist: string;
  album: string;
  codec: 'HDC';
  bitrate_kbps: number;
}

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
  hd?: {
    shortName: string;
    slogan: string;
    facilityId: string;
    serviceMode: 'MP1' | 'MP3' | 'MP11';
    merDb: number;
    cdNoDbHz: number;
    ber: number;
    subchannels: SimulatedHdSubchannel[];
  };
}

interface SimulatedDabService {
  sid: string;
  subchannel_id: number;
  label: string;
  short_label: string;
  pty: string;
  codec: 'DAB+ HE-AAC v2' | 'DAB MP2';
  bitrate_kbps: number;
  sample_rate_khz: 48 | 32;
  channels: 'Stereo' | 'Parametric Stereo' | 'Mono';
  protection: string;
  cu_used: number;
  dls: string;
  dl_plus_title: string;
  dl_plus_artist: string;
  toneHz: number;
}

interface SimulatedDabEnsemble {
  block: string;
  frequency_hz: number;
  eid: string;
  label: string;
  transmission_mode: 'Mode I';
  snr_db: number;
  fic_crc_pct: number;
  freq_offset_hz: number;
  aac_frame_errors: number;
  services: SimulatedDabService[];
}

const SIMULATED_DAB_ENSEMBLES: SimulatedDabEnsemble[] = [
  {
    block: '11D',
    frequency_hz: 222_064_000,
    eid: 'C185',
    label: 'Pacific Digital 1',
    transmission_mode: 'Mode I',
    snr_db: 17.4,
    fic_crc_pct: 99.8,
    freq_offset_hz: 14,
    aac_frame_errors: 0,
    services: [
      {
        sid: 'C201',
        subchannel_id: 1,
        label: 'Orca Public DAB+',
        short_label: 'OrcaPub',
        pty: 'Information',
        codec: 'DAB+ HE-AAC v2',
        bitrate_kbps: 96,
        sample_rate_khz: 48,
        channels: 'Stereo',
        protection: 'EEP 3-A',
        cu_used: 72,
        dls: 'Evening Spectrum Report · Simulated DAB+ Ensemble 11D',
        dl_plus_title: 'Evening Spectrum Report',
        dl_plus_artist: 'Orca Public Desk',
        toneHz: 246.9,
      },
      {
        sid: 'C202',
        subchannel_id: 2,
        label: 'Cascade Jazz+',
        short_label: 'CascJazz',
        pty: 'Jazz Music',
        codec: 'DAB+ HE-AAC v2',
        bitrate_kbps: 88,
        sample_rate_khz: 48,
        channels: 'Stereo',
        protection: 'EEP 3-A',
        cu_used: 66,
        dls: 'Blue in Green · Late Night Quartet (Simulated Preview)',
        dl_plus_title: 'Blue in Green',
        dl_plus_artist: 'Pacific Quartet',
        toneHz: 293.7,
      },
      {
        sid: 'C203',
        subchannel_id: 3,
        label: 'Classical Symphony',
        short_label: 'ClassSym',
        pty: 'Serious Classical',
        codec: 'DAB+ HE-AAC v2',
        bitrate_kbps: 112,
        sample_rate_khz: 48,
        channels: 'Stereo',
        protection: 'EEP 2-A',
        cu_used: 112,
        dls: 'Nocturne Op. 9 No. 2 · Concert Hall Broadcast (Simulated)',
        dl_plus_title: 'Nocturne Op. 9 No. 2',
        dl_plus_artist: 'Chamber Ensemble',
        toneHz: 220.0,
      },
      {
        sid: 'C204',
        subchannel_id: 4,
        label: 'Coastline Rock',
        short_label: 'CoastRck',
        pty: 'Rock Music',
        codec: 'DAB+ HE-AAC v2',
        bitrate_kbps: 72,
        sample_rate_khz: 48,
        channels: 'Parametric Stereo',
        protection: 'EEP 3-A',
        cu_used: 54,
        dls: 'Signal to Noise · Pacific Indie Session (Simulated)',
        dl_plus_title: 'Signal to Noise',
        dl_plus_artist: 'The Modulators',
        toneHz: 329.6,
      },
      {
        sid: 'C205',
        subchannel_id: 5,
        label: 'WX & Marine News',
        short_label: 'WX News',
        pty: 'Weather',
        codec: 'DAB MP2',
        bitrate_kbps: 64,
        sample_rate_khz: 48,
        channels: 'Mono',
        protection: 'UEP 3',
        cu_used: 48,
        dls: 'Coastal Forecast & Marine Advisory · Simulated DAB MP2 Service',
        dl_plus_title: 'Coastal Forecast',
        dl_plus_artist: 'Regional Weather Desk',
        toneHz: 196.0,
      },
    ],
  },
  {
    block: '12B',
    frequency_hz: 225_648_000,
    eid: 'C19A',
    label: 'National Mux B',
    transmission_mode: 'Mode I',
    snr_db: 14.8,
    fic_crc_pct: 99.1,
    freq_offset_hz: -28,
    aac_frame_errors: 0,
    services: [
      {
        sid: 'C301',
        subchannel_id: 1,
        label: 'National Radio 1',
        short_label: 'NatRad 1',
        pty: 'Pop Music',
        codec: 'DAB+ HE-AAC v2',
        bitrate_kbps: 96,
        sample_rate_khz: 48,
        channels: 'Stereo',
        protection: 'EEP 3-A',
        cu_used: 72,
        dls: 'Top 40 Digital Countdown · Simulated DAB+ Multiplex 12B',
        dl_plus_title: 'Digital Horizon',
        dl_plus_artist: 'Synthwave Collective',
        toneHz: 261.6,
      },
      {
        sid: 'C302',
        subchannel_id: 2,
        label: 'National Talk 24',
        short_label: 'NatTalk',
        pty: 'News',
        codec: 'DAB+ HE-AAC v2',
        bitrate_kbps: 64,
        sample_rate_khz: 48,
        channels: 'Parametric Stereo',
        protection: 'EEP 3-A',
        cu_used: 48,
        dls: 'Top of the Hour World Briefing · Simulated Preview',
        dl_plus_title: 'World Briefing',
        dl_plus_artist: 'National Newsroom',
        toneHz: 233.1,
      },
      {
        sid: 'C303',
        subchannel_id: 3,
        label: 'Ambient Lounge+',
        short_label: 'Ambient+',
        pty: 'Easy Listening',
        codec: 'DAB+ HE-AAC v2',
        bitrate_kbps: 88,
        sample_rate_khz: 48,
        channels: 'Stereo',
        protection: 'EEP 3-A',
        cu_used: 66,
        dls: 'Midnight Carrier · Downtempo Mix (Simulated)',
        dl_plus_title: 'Midnight Carrier',
        dl_plus_artist: 'Solaris Audio',
        toneHz: 277.2,
      },
    ],
  },
  {
    block: '10B',
    frequency_hz: 211_648_000,
    eid: 'C142',
    label: 'Metro Local DAB+',
    transmission_mode: 'Mode I',
    snr_db: 11.2,
    fic_crc_pct: 96.4,
    freq_offset_hz: 41,
    aac_frame_errors: 1,
    services: [
      {
        sid: 'C401',
        subchannel_id: 1,
        label: 'Metro Community',
        short_label: 'MetroCom',
        pty: 'Culture',
        codec: 'DAB+ HE-AAC v2',
        bitrate_kbps: 72,
        sample_rate_khz: 48,
        channels: 'Stereo',
        protection: 'EEP 3-A',
        cu_used: 54,
        dls: 'Local Arts & Community Calendar · Block 10B (Simulated)',
        dl_plus_title: 'Community Calendar',
        dl_plus_artist: 'Metro Broadcast',
        toneHz: 311.1,
      },
      {
        sid: 'C402',
        subchannel_id: 2,
        label: 'Retro Gold 80s',
        short_label: 'Retro80s',
        pty: 'Oldies Music',
        codec: 'DAB+ HE-AAC v2',
        bitrate_kbps: 80,
        sample_rate_khz: 48,
        channels: 'Stereo',
        protection: 'EEP 3-A',
        cu_used: 60,
        dls: 'Neon Frequencies · 80s Broadcast Classics (Simulated)',
        dl_plus_title: 'Neon Frequencies',
        dl_plus_artist: 'Analog Drift',
        toneHz: 349.2,
      },
    ],
  },
];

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
    hd: {
      shortName: 'KLCC-FM',
      slogan: 'Public Radio for Oregon · NRSC-5 HD Preview',
      facilityId: '35048',
      serviceMode: 'MP3',
      merDb: 16.4,
      cdNoDbHz: 69.2,
      ber: 0.00018,
      subchannels: [
        {
          index: 1,
          label: 'HD1',
          name: 'KLCC Main Public Radio',
          genre: 'Public',
          title: 'All Things Considered',
          artist: 'NPR / KLCC Newsroom',
          album: 'Evening Broadcast',
          codec: 'HDC',
          bitrate_kbps: 48,
        },
        {
          index: 2,
          label: 'HD2',
          name: 'KLCC Classical 24',
          genre: 'Classical',
          title: 'Brandenburg Concerto No. 3',
          artist: 'Oregon Bach Ensemble',
          album: 'Concert Series',
          codec: 'HDC',
          bitrate_kbps: 32,
        },
        {
          index: 3,
          label: 'HD3',
          name: 'KLCC World & Jazz',
          genre: 'Jazz',
          title: 'Autumn Leaves (Live)',
          artist: 'Willamette Trio',
          album: 'Studio Sessions',
          codec: 'HDC',
          bitrate_kbps: 24,
        },
      ],
    },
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
    hd: {
      shortName: 'KEQB-FM',
      slogan: 'Regional Hybrid FM + HD Radio Preview',
      facilityId: '61092',
      serviceMode: 'MP1',
      merDb: 15.1,
      cdNoDbHz: 67.8,
      ber: 0.00031,
      subchannels: [
        {
          index: 1,
          label: 'HD1',
          name: 'KEQB Regional Simulcast',
          genre: 'Information',
          title: 'Regional Broadcast Update',
          artist: 'KEQB News Desk',
          album: 'Live Feed',
          codec: 'HDC',
          bitrate_kbps: 64,
        },
        {
          index: 2,
          label: 'HD2',
          name: 'KEQB Weather & Traffic',
          genre: 'Weather',
          title: 'Valley Corridor Advisory',
          artist: 'Regional Operations',
          album: 'Continuous Loop',
          codec: 'HDC',
          bitrate_kbps: 32,
        },
      ],
    },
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
    hd: {
      shortName: 'KNRQ-FM',
      slogan: 'Alternative Rock & HD2 Indie Vault (Simulated)',
      facilityId: '52811',
      serviceMode: 'MP1',
      merDb: 13.8,
      cdNoDbHz: 65.4,
      ber: 0.00054,
      subchannels: [
        {
          index: 1,
          label: 'HD1',
          name: '97.9 KNRQ Alternative',
          genre: 'Rock',
          title: 'Carrier Wave',
          artist: 'Signal Runners',
          album: 'Night Transmission',
          codec: 'HDC',
          bitrate_kbps: 64,
        },
        {
          index: 2,
          label: 'HD2',
          name: 'KNRQ Indie Vault',
          genre: 'Alternative',
          title: 'Pacific Static',
          artist: 'Emerald Echo',
          album: 'Tape Loops',
          codec: 'HDC',
          bitrate_kbps: 32,
        },
      ],
    },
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
    hd: {
      shortName: 'KDUK-FM',
      slogan: 'Hit Music + HD2 Throwbacks + HD3 Dance (Simulated)',
      facilityId: '41205',
      serviceMode: 'MP3',
      merDb: 12.1,
      cdNoDbHz: 63.9,
      ber: 0.00089,
      subchannels: [
        {
          index: 1,
          label: 'HD1',
          name: '104.7 KDUK Top 40',
          genre: 'Top 40',
          title: 'Afterglow Pulse',
          artist: 'Nova Drive',
          album: 'Summer Singles',
          codec: 'HDC',
          bitrate_kbps: 48,
        },
        {
          index: 2,
          label: 'HD2',
          name: 'KDUK 90s/2000s Throwbacks',
          genre: 'Pop',
          title: 'Golden Hour Mix',
          artist: 'Studio Classics',
          album: 'Throwback Hour',
          codec: 'HDC',
          bitrate_kbps: 32,
        },
        {
          index: 3,
          label: 'HD3',
          name: 'KDUK Club & Dance',
          genre: 'Dance',
          title: 'Subcarrier Groove',
          artist: 'DJ Multiplex',
          album: 'Late Night Set',
          codec: 'HDC',
          bitrate_kbps: 24,
        },
      ],
    },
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
  broadcast_standard: 'fm' | 'hd' | 'dab';
  last_fm_frequency_hz: number;
  hd_blend_mode: 'auto' | 'force_analog';
  hd_subchannel: number;
  dab_block: string;
  dab_frequency_hz: number;
  dab_sid: string;
  dab_scanning: boolean;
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

// The live receiver, through one interface (receiver-backend.ts): the Pi bridge,
// an rtl_tcp server, a Tab5 over serial (status only) or the simulator, chosen by
// ORCSDR_RECEIVER. When a real receiver answers, the status, the spectrum and the
// commands come from it; otherwise every route answers from the simulated state
// above and the UI shows what the Tab5 preview shows.
const receiver = createBackend();
let receiverStatus: ReceiverStatus | null = null;
const liveSpectrum = new LiveSpectrum(receiver);

// A real radio is attached and answering (the simulator never counts).
function liveReceiver(): ReceiverStatus | null {
  if (receiver.kind === 'sim' || receiverStatus === null || !receiver.running()) return null;
  return receiver.status() ?? receiverStatus;
}

// Sends a radio command, then asks what the radio made of it, so the pages show that
// at once and not at the next refresh.
function commandRadio(text: string): void {
  receiver.command(text);
  void receiver.refreshStatus();
}

// Recording sessions write to a folder of their own on this device. The data
// folder also holds the server's settings (the rtl_tcp LAN bind).
const DATA_DIR = process.env.ORCSDR_DATA_DIR ?? defaultDataDir();
const RECORDINGS_DIR = process.env.ORCSDR_RECORDINGS_DIR ?? path.join(DATA_DIR, 'captures');
const SETTINGS_FILE = process.env.ORCSDR_SETTINGS_FILE ?? path.join(DATA_DIR, 'settings.json');
const recorder = new Recorder({
  dir: RECORDINGS_DIR,
  source: backendSource(receiver),
  // The session moved the radio itself; the screen follows it from here.
  onFinished: () => {
    void receiver.refreshStatus().then((st) => {
      if (st === null || recorder.busy()) return;
      receiverStatus = st;
      followRadio(st);
    });
  },
});

// The frequency the screen and the radio last agreed on; null when the radio has to
// be told again.
let tunedHz: number | null = null;

// Sends the screen's frequency to the radio when it moved. Every action can move it
// (a step, a dashboard opening, a preset, a seek), so this runs after all of them
// rather than in each. A recording owns the tuner until it ends.
function followScreen(): void {
  if (liveReceiver() === null || recorder.busy() || state.frequency_hz === tunedHz) return;
  tunedHz = state.frequency_hz;
  commandRadio(`tune=${tunedHz}`);
}

// The other way round: the screen takes the radio's frequency.
function followRadio(status: ReceiverStatus): void {
  state.frequency_hz = status.frequency_hz;
  state.requested_frequency_hz = status.frequency_hz;
  tunedHz = status.frequency_hz;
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
    broadcast_standard: 'fm' as 'fm' | 'hd' | 'dab',
    last_fm_frequency_hz: 89_700_000,
    hd_blend_mode: 'auto' as 'auto' | 'force_analog',
    hd_subchannel: 1,
    dab_block: '11D',
    dab_frequency_hz: 222_064_000,
    dab_sid: 'C201',
    dab_scanning: false,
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

const sstvSim = new SstvPreviewSimulator(ORCSDR_ROOT);
const acarsSim = new AcarsPreviewSimulator();
const aisSim = new AisPreviewSimulator();
const extraSims = new ExtraSimManager();
setInterval(() => extraSims.tick(), 1000);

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

// No wider than what the radio receives.
function liveSpanHz(live: ReceiverStatus): number {
  return Math.min(state.span_hz, live.sample_rate_sps);
}

function computeSpectrumBins(nowMs: number): Uint8Array {
  // A live receiver answers with real bins, or empty ones while it has none (a Tab5
  // over serial never does). The simulated path below runs only with no radio.
  const live = liveReceiver();
  if (live !== null) return liveSpectrum.bins(SPECTRUM_BINS, live.sample_rate_sps, liveSpanHz(live));

  const t = nowMs / 1000;
  const profile = currentProfile();
  const center = (SPECTRUM_BINS - 1) / 2;
  const out = new Uint8Array(SPECTRUM_BINS);

  const gainOffset = state.mode === 'fm' && !state.fm.gain_auto
    ? (state.fm.gain_tenth_db - 280) / 700
    : 0;

  if (state.mode === 'fm') {
    const hzPerBin = state.span_hz / SPECTRUM_BINS;

    // DAB / DAB+ Band III 1.536 MHz flat-topped OFDM ensemble profile
    if (state.fm.broadcast_standard === 'dab') {
      const activeEns = SIMULATED_DAB_ENSEMBLES.find(
        (e) => Math.abs(e.frequency_hz - state.frequency_hz) < 900_000,
      );
      const halfBw = 768_000;
      for (let i = 0; i < SPECTRUM_BINS; i++) {
        const binFreq = state.frequency_hz + (i - center) * hzPerBin;
        let level =
          0.11 +
          gainOffset * 0.25 +
          0.022 * Math.sin(i * 0.72 + t * 3.1) +
          (Math.random() - 0.5) * 0.045;
        if (activeEns) {
          const offset = Math.abs(binFreq - activeEns.frequency_hz);
          if (offset <= halfBw) {
            const edgeRoll = offset > halfBw - 75_000 ? (halfBw - offset) / 75_000 : 1;
            const snrNorm = clamp((activeEns.snr_db - 4) / 18, 0.3, 0.85);
            const ofdmRipple = 0.035 * Math.sin(i * 1.9 + t * 8.4) + (Math.random() - 0.5) * 0.04;
            level += (snrNorm + gainOffset * 0.3) * edgeRoll + ofdmRipple;
          } else if (offset <= halfBw + 140_000) {
            const skirtRatio = (offset - halfBw) / 45_000;
            const skirt = Math.exp(-(skirtRatio * skirtRatio));
            level += 0.16 * skirt;
          }
        }
        out[i] = Math.round(clamp(level, 0, 1) * 255);
      }
      return out;
    }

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

        // NRSC-5 HD Radio primary digital OFDM sidebands (±129.4 kHz to ±198.4 kHz)
        const absDiff = Math.abs(diffHz);
        if (st.hd && absDiff >= 125_000 && absDiff <= 202_000) {
          const hdShoulder =
            (state.fm.broadcast_standard === 'hd' ? 0.34 : 0.24) *
            relStrength *
            (0.92 + 0.08 * Math.sin(t * 11.3 + i * 1.7));
          level += hdShoulder;
        }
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
      dabLocked: false,
    };
  }
  if (state.fm.broadcast_standard === 'dab') {
    const activeEns =
      SIMULATED_DAB_ENSEMBLES.find(
        (e) =>
          e.block === state.fm.dab_block &&
          Math.abs(e.frequency_hz - state.frequency_hz) <= 250_000,
      ) ?? null;
    const activeSvc = activeEns
      ? activeEns.services.find((s) => s.sid === state.fm.dab_sid) ?? activeEns.services[0]
      : null;
    return {
      stereo: Boolean(activeSvc && activeSvc.channels !== 'Mono'),
      rds_carrier: false,
      rds_locked: false,
      program_service: activeSvc ? activeSvc.short_label : '',
      radio_text: activeSvc ? activeSvc.dls : '',
      pi_code: activeSvc ? activeSvc.sid : '',
      program_type: activeSvc ? activeSvc.pty : '',
      baseSignalDbfs: activeEns ? clamp(-26 + activeEns.snr_db * 0.65, -42, -8) : -46.0,
      matched: null as SimulatedFmStation | null,
      dabLocked: Boolean(activeEns),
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
      dabLocked: false,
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
    dabLocked: false,
  };
}

// The status with a radio attached. Only what this server measures or the radio
// reports: nothing is demodulated or decoded here, so audio levels are silent and
// the station fields are empty.
function buildLiveStatusPayload(live: ReceiverStatus, now: number): Record<string, unknown> {
  const { clock, dateStr } = formatClock(new Date(now));
  return {
    wifi_ip: state.wifi_ip,
    wifi_connected: state.wifi_connected,
    usb_connected: live.present,
    rtl_ready: live.present,
    receiving: live.present,
    sound_enabled: state.sound_enabled,
    stereo: false,
    rds_carrier: false,
    rds_locked: false,
    program_service: '',
    radio_text: '',
    pi_code: '',
    recording: recorder.busy(),
    mode: currentProfile().firmwareMode,
    frequency_hz: live.frequency_hz,
    requested_frequency_hz: live.frequency_hz,
    span_hz: liveSpanHz(live),
    step_hz: state.step_hz,
    filter_bandwidth_hz: state.filter_bandwidth_hz,
    effective_sps: live.sample_rate_sps,
    battery_percent: -1,  // the console's own "no battery reading"
    signal_dbfs: receiver instanceof Tab5SerialBackend ? receiver.signalDbfs : liveSpectrum.levelDbfs(),
    left_dbfs: -90,
    right_dbfs: -90,
    volume: state.volume,
    clock,
    date: dateStr,
    recent: state.recent,
    spectrum: Array.from(computeSpectrumBins(now)),
    web: { enabled: true },
    receiver: {
      product: live.product,
      manufacturer: live.manufacturer,
      serial: live.serial,
      tuner: live.tuner,
      tuner_type: live.tuner_type,
      gain_count: live.gain_count,
      gain_tenths_db: live.gain_tenths_db,
      gain_manual: live.gain_manual,
      agc: live.agc,
      bias_tee: live.bias_tee,
      ppm: live.ppm,
      samples_delivered: live.samples_delivered,
      last_error: live.last_error,
      rtl_tcp: live.rtl_tcp,
    },
  };
}

function buildStatusPayload(): Record<string, unknown> {
  const now = Date.now();
  const live = liveReceiver();
  if (live !== null) return buildLiveStatusPayload(live, now);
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

  // Pre-AGC programme levels matching fm_dashboard.cpp (-10..+20 range on active FM/HD/DAB stations)
  const fmActiveProgram =
    state.mode === 'fm' && (fmMeta.matched !== null || fmMeta.dabLocked);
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
          : state.mode === 'fm' && state.fm.broadcast_standard === 'dab'
            ? 'DAB+'
            : state.mode === 'fm' && state.fm.broadcast_standard === 'hd'
              ? 'HD-FM'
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

  // The UI keys its whole real-vs-simulated mode off `simulated` here, so it has
  // to follow the bridge: attached and answering means the spectrum, VFO and
  // tuning are the real dongle even though the decode panels are still sim.
  const liveStatus = liveReceiver();
  const live = liveStatus !== null;
  return {
    simulated: !live,
    hardware_attached: live,
    deployment_profile: live ? (receiver.kind === 'bridge' ? 'pi-bridge' : receiver.kind) : 'preview-sim',
    receiver_backend: receiver.kind,
    receiver_description: receiver.describe(),
    notice: live
      ? `Live receiver: ${receiver.describe()} (${liveStatus.manufacturer} ${liveStatus.product} at ${liveStatus.frequency_hz} Hz)${receiver.hasIq ? '' : ', status only'}; nothing is demodulated here yet, so there is no audio and no decoded text.`
      : `Simulated preview (${receiver.describe()}; no radio answering).`,
    fm: {
      broadcast_standard: state.fm.broadcast_standard,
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
      dsp_percent:
        state.fm.broadcast_standard === 'dab'
          ? Math.min(82, dspJitter + 18)
          : state.fm.broadcast_standard === 'hd'
            ? Math.min(78, dspJitter + 14)
            : dspJitter,
      audio_ring_pressure_percent: ringJitter,
      last_error: state.fm.last_error,
      step_options_hz: FM_STEP_OPTIONS,
      filter_options_hz: FM_FILTER_OPTIONS,
      simulated_stations: SIMULATED_FM_STATIONS.map((s) => ({
        frequency_hz: s.frequency_hz,
        ps: s.ps,
        pty: s.pty,
        has_hd: Boolean(s.hd),
        hd_count: s.hd?.subchannels.length ?? 0,
      })),
      hd_radio: (() => {
        const matched = fmMeta.matched;
        const detuneHz = matched ? Math.abs(matched.frequency_hz - state.frequency_hz) : Infinity;
        const hdSpec = matched?.hd;
        const locked = Boolean(hdSpec && detuneHz <= 20_000 && state.fm.broadcast_standard !== 'dab');
        const subchannels = hdSpec?.subchannels ?? [];
        const activeSub =
          subchannels.find((s) => s.index === state.fm.hd_subchannel)?.index ??
          subchannels[0]?.index ??
          1;
        return {
          available: Boolean(hdSpec && state.fm.broadcast_standard !== 'dab'),
          sync_state: locked ? 'locked' : hdSpec && detuneHz <= 55_000 ? 'acquiring' : 'unavailable',
          blend_mode: state.fm.hd_blend_mode,
          blended_digital: locked && state.fm.hd_blend_mode === 'auto',
          active_subchannel: activeSub,
          station_short_name: hdSpec?.shortName ?? '',
          station_slogan: hdSpec?.slogan ?? '',
          facility_id: hdSpec?.facilityId ?? '',
          service_mode: hdSpec?.serviceMode ?? 'MP1',
          mer_db: locked && hdSpec ? Number((hdSpec.merDb + 0.4 * Math.sin(now / 1900)).toFixed(1)) : null,
          cd_no_dbhz: locked && hdSpec ? Number((hdSpec.cdNoDbHz + 0.3 * Math.cos(now / 2300)).toFixed(1)) : null,
          ber: locked && hdSpec ? hdSpec.ber : null,
          subchannels,
        };
      })(),
      dab: (() => {
        const activeEns = SIMULATED_DAB_ENSEMBLES.find((e) => e.block === state.fm.dab_block) ?? null;
        return {
          active_block: state.fm.dab_block,
          active_frequency_hz: state.fm.dab_frequency_hz,
          active_sid: state.fm.dab_sid,
          scanning: state.fm.dab_scanning,
          sync_locked: state.fm.broadcast_standard === 'dab' && Boolean(activeEns),
          ensembles: SIMULATED_DAB_ENSEMBLES.map((e) => ({
            ...e,
            snr_db: Number((e.snr_db + 0.3 * Math.sin(now / 2200 + e.frequency_hz * 1e-7)).toFixed(1)),
          })),
        };
      })(),
    },
    ft8: ft8Sim.getStatePayload(),
    lora: loraSim.getStatePayload(),
    am: amSim.getStatePayload(),
    shortwave: swSim.getStatePayload(),
    adsb: adsbSim.getStatePayload(),
    sstv: sstvSim.getStatePayload(),
    acars: acarsSim.getStatePayload(),
    ais: aisSim.getStatePayload(),
    cb: extraSims.state.cb,
    airband: extraSims.state.airband,
    pocsag: extraSims.state.pocsag,
    p25: extraSims.state.p25,
    digital_voice: extraSims.state.digital_voice,
    rf_lab: extraSims.state.rf_lab,
    dead_air: extraSims.state.dead_air,
    wifi_analysis: extraSims.state.wifi_analysis,
    settings: extraSims.state.settings,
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
  // With a radio attached there is no demodulator yet: silence, never a made-up tone.
  if (liveReceiver() !== null) {
    out.fill(0);
    phaseRef.sampleIndex += out.length;
    return;
  }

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
      const minHz =
        state.mode === 'fm'
          ? state.fm.broadcast_standard === 'dab'
            ? 174_000_000
            : FM_MIN_HZ
          : 24000;
      state.frequency_hz = Math.max(minHz, nextHz);
      state.requested_frequency_hz = state.frequency_hz;
      if (state.mode === 'fm') syncPresetIndex();
      if (state.mode === 'shortwave') swSim.syncExternalFrequency(state.frequency_hz);
      return true;
    }
    case 'step_up': {
      const nextHz = state.frequency_hz + state.step_hz;
      const maxHz =
        state.mode === 'fm'
          ? state.fm.broadcast_standard === 'dab'
            ? 240_000_000
            : FM_MAX_HZ
          : 1766000000;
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
    if (state.mode === 'fm' && state.fm.broadcast_standard === 'dab') {
      state.frequency_hz = clamp(hz, 174_000_000, 240_000_000);
      state.fm.dab_frequency_hz = state.frequency_hz;
      const matchedEns = SIMULATED_DAB_ENSEMBLES.find(
        (e) => Math.abs(e.frequency_hz - state.frequency_hz) <= 400_000,
      );
      if (matchedEns) {
        state.fm.dab_block = matchedEns.block;
        state.fm.dab_frequency_hz = matchedEns.frequency_hz;
        state.frequency_hz = matchedEns.frequency_hz;
        if (!matchedEns.services.some((s) => s.sid === state.fm.dab_sid)) {
          state.fm.dab_sid = matchedEns.services[0].sid;
        }
      }
    } else {
      state.frequency_hz =
        state.mode === 'fm' ? clamp(hz, FM_MIN_HZ, FM_MAX_HZ) : hz;
    }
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
function applyPreviewFmCommand(action: string, value?: number | string | boolean): boolean {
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
    case 'step_set': {
      if (typeof value !== 'number' || !FM_STEP_OPTIONS.includes(value)) return false;
      state.step_hz = value;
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
    case 'filter_set': {
      if (typeof value !== 'number' || !FM_FILTER_OPTIONS.includes(value)) return false;
      state.filter_bandwidth_hz = value;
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
    case 'set_standard': {
      if (value !== 'fm' && value !== 'hd' && value !== 'dab') return false;
      const prev = state.fm.broadcast_standard;
      if (prev !== 'dab' && state.frequency_hz >= FM_MIN_HZ && state.frequency_hz <= FM_MAX_HZ) {
        state.fm.last_fm_frequency_hz = state.frequency_hz;
      }
      state.mode = 'fm';
      state.fm.broadcast_standard = value;
      if (value === 'dab') {
        state.frequency_hz = state.fm.dab_frequency_hz;
        state.requested_frequency_hz = state.fm.dab_frequency_hz;
        state.span_hz = 2_048_000;
        state.filter_bandwidth_hz = 1_536_000;
        state.effective_sps = 2_048_000;
        state.target_sps = 2_048_000;
      } else if (value === 'hd') {
        state.frequency_hz = state.fm.last_fm_frequency_hz;
        state.requested_frequency_hz = state.fm.last_fm_frequency_hz;
        if (!FM_STEP_OPTIONS.includes(state.step_hz)) state.step_hz = 100_000;
        // If current FM freq isn't HD-capable, keep it so user sees honest "No HD sidebands" state,
        // while raising span/sample rate to capture ±198.4 kHz IBOC sidebands cleanly.
        state.span_hz = Math.max(state.span_hz, 960_000);
        state.filter_bandwidth_hz = 200_000;
        state.effective_sps = 1_488_375;
        state.target_sps = 1_488_375;
        syncPresetIndex();
      } else {
        state.frequency_hz = state.fm.last_fm_frequency_hz;
        state.requested_frequency_hz = state.fm.last_fm_frequency_hz;
        if (!FM_STEP_OPTIONS.includes(state.step_hz)) state.step_hz = 100_000;
        state.span_hz = 960_000;
        state.filter_bandwidth_hz = 180_000;
        state.effective_sps = 960_000;
        state.target_sps = 960_000;
        syncPresetIndex();
      }
      state.audioGeneration += 1;
      return true;
    }
    case 'hd_subchannel': {
      if (typeof value !== 'number' || value < 1 || value > 4) return false;
      state.fm.hd_subchannel = Math.round(value);
      state.fm.hd_blend_mode = 'auto';
      return true;
    }
    case 'hd_blend_toggle': {
      state.fm.hd_blend_mode = state.fm.hd_blend_mode === 'auto' ? 'force_analog' : 'auto';
      return true;
    }
    case 'dab_select_channel': {
      if (typeof value !== 'string') return false;
      const block = value.trim().toUpperCase();
      const ens = SIMULATED_DAB_ENSEMBLES.find((e) => e.block === block);
      // Map all Band III blocks (even unoccupied blocks) cleanly when tuning
      const band3Map: Record<string, number> = {
        '5A': 174928000, '5B': 176640000, '5C': 178352000, '5D': 180064000,
        '6A': 181936000, '6B': 183648000, '6C': 185360000, '6D': 187072000,
        '7A': 188928000, '7B': 190640000, '7C': 192352000, '7D': 194064000,
        '8A': 195936000, '8B': 197648000, '8C': 199360000, '8D': 201072000,
        '9A': 202928000, '9B': 204640000, '9C': 206352000, '9D': 208064000,
        '10A': 209936000, '10B': 211648000, '10C': 213360000, '10D': 215072000,
        '11A': 216928000, '11B': 218640000, '11C': 220352000, '11D': 222064000,
        '12A': 223936000, '12B': 225648000, '12C': 227360000, '12D': 229072000,
        '13A': 230784000, '13B': 232496000, '13C': 234208000, '13D': 235776000,
        '13E': 237488000, '13F': 239200000,
      };
      const freqHz = ens?.frequency_hz ?? band3Map[block];
      if (!freqHz) return false;
      state.mode = 'fm';
      state.fm.broadcast_standard = 'dab';
      state.fm.dab_block = block;
      state.fm.dab_frequency_hz = freqHz;
      state.fm.dab_sid = ens?.services[0]?.sid ?? '';
      state.frequency_hz = freqHz;
      state.requested_frequency_hz = freqHz;
      state.span_hz = 2_048_000;
      state.filter_bandwidth_hz = 1_536_000;
      state.effective_sps = 2_048_000;
      state.target_sps = 2_048_000;
      return true;
    }
    case 'dab_select_service': {
      if (typeof value !== 'string') return false;
      const sid = value.trim().toUpperCase();
      for (const ens of SIMULATED_DAB_ENSEMBLES) {
        const svc = ens.services.find((s) => s.sid === sid);
        if (svc) {
          state.mode = 'fm';
          state.fm.broadcast_standard = 'dab';
          state.fm.dab_block = ens.block;
          state.fm.dab_frequency_hz = ens.frequency_hz;
          state.fm.dab_sid = svc.sid;
          state.frequency_hz = ens.frequency_hz;
          state.requested_frequency_hz = ens.frequency_hz;
          state.span_hz = 2_048_000;
          state.filter_bandwidth_hz = 1_536_000;
          return true;
        }
      }
      return false;
    }
    case 'dab_scan': {
      state.fm.dab_scanning = true;
      setTimeout(() => {
        state.fm.dab_scanning = false;
        if (!SIMULATED_DAB_ENSEMBLES.some((e) => e.block === state.fm.dab_block)) {
          state.fm.dab_block = SIMULATED_DAB_ENSEMBLES[0].block;
          state.fm.dab_frequency_hz = SIMULATED_DAB_ENSEMBLES[0].frequency_hz;
          state.fm.dab_sid = SIMULATED_DAB_ENSEMBLES[0].services[0].sid;
          if (state.fm.broadcast_standard === 'dab') {
            state.frequency_hz = state.fm.dab_frequency_hz;
            state.requested_frequency_hz = state.fm.dab_frequency_hz;
          }
        }
      }, 850);
      return true;
    }
    default:
      return false;
  }
}

async function start(): Promise<void> {
  const app = express();
  app.disable('x-powered-by');

  const extraHosts = extraHostsFromEnv();
  app.use((req, res, next) => {
    const why = refuseRequest(req, extraHosts);
    if (why !== null) {
      res.status(403).type('text/plain').send(why);
      return;
    }
    // Any of these can move the dial, whichever page they come from.
    if (req.method === 'POST' && /^\/api\/(action$|preview\/)/.test(req.path)) res.on('finish', followScreen);
    next();
  });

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
    // With a radio attached there is no picture until something decodes one; the
    // firmware says it the same way.
    res.json(liveReceiver() !== null ? { none: true } : sstvSim.getExportJson());
  });

  app.get('/api/sstv/preview', (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const bmp = liveReceiver() !== null ? null : sstvSim.getExportPreviewBmp();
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

    // A recording owns the tuner until it ends: a dial turned on another page
    // must not move it mid-file.
    if (recorder.busy()) {
      res.status(409).send('recording');
      return;
    }

    if (typeof req.body !== 'string' || req.body.length === 0 || req.body.length >= 48) {
      res.status(400).send('invalid length');
      return;
    }

    if (applyFirmwareAction(req.body)) {
      // An explicit tune is sent even to the frequency already shown: something else
      // (an rtl_tcp client) may have moved the radio since.
      if (/^(tune=|open=|step_)/.test(req.body)) tunedHz = null;
      res.status(202).send('ok');
      return;
    }

    // Not a Tab5 action: a radio setting from the fixed list, or nothing.
    const command = radioCommand(req.body);
    if (command === null || liveReceiver() === null) {
      res.status(400).send('unknown');
      return;
    }
    commandRadio(command);
    res.status(202).send('ok');
  });

  // ---- Live receiver (whichever back end is configured) ----
  app.get('/api/receiver', (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const live = liveReceiver();
    if (live === null) {
      res.status(404).json({ available: false, backend: receiver.kind, description: receiver.describe() });
      return;
    }
    res.json({ available: true, backend: receiver.kind, description: receiver.describe(), iq: receiver.hasIq, receiver: live });
  });

  // ---- Recording sessions and the rtl_tcp LAN setting ----
  registerRecordingRoutes(app, {
    receiver,
    recorder,
    settingsFile: SETTINGS_FILE,
    onBridgeRestarted: (status) => {
      receiverStatus = status as ReceiverStatus | null;
      tunedHz = null;  // the new bridge starts on its own default
      followScreen();
    },
  });

  // ---- Preview-Only Simulation Endpoints (not present on Tab5 hardware) ----
  app.get('/api/preview/state', (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    res.json(buildPreviewStatePayload());
  });

  app.post('/api/preview/fm', express.json({ limit: '4kb' }), (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const action = typeof req.body?.action === 'string' ? req.body.action : '';
    const value =
      typeof req.body?.value === 'number' ||
      typeof req.body?.value === 'string' ||
      typeof req.body?.value === 'boolean'
        ? req.body.value
        : undefined;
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
      const world = await loadFt8WorldData(ORCSDR_ROOT);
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

  app.post('/api/preview/ais', express.json({ limit: '4kb' }), (req, res) => {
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
    if (!aisSim.applyCommand(action, { value, latitude, longitude })) {
      res.status(400).json({ ok: false, error: 'unknown preview ais command' });
      return;
    }
    res.status(202).json({ ok: true, preview: buildPreviewStatePayload() });
  });

  const EXTRA_SIM_KINDS: readonly ExtraSimKind[] = [
    'cb',
    'airband',
    'pocsag',
    'p25',
    'digital_voice',
    'rf_lab',
    'dead_air',
    'wifi_analysis',
    'settings',
  ];
  for (const kind of EXTRA_SIM_KINDS) {
    app.post(`/api/preview/${kind}`, express.json({ limit: '4kb' }), (req, res) => {
      res.setHeader('Cache-Control', 'no-store');
      const body =
        req.body && typeof req.body === 'object' ? (req.body as Record<string, unknown>) : {};
      const result = extraSims.handleAction(kind, body);
      if (!result.ok) {
        res.status(400).json({ ok: false, error: result.error ?? `unknown preview ${kind} command` });
        return;
      }
      res.status(202).json({ ok: true, preview: buildPreviewStatePayload() });
    });
  }

  // ---- Unified Web UI Frontend (Vite dev middleware or static dist/) ----
  if (!IS_PROD) {
    const { createServer: createViteServer } = await import('vite');
    const vite = await createViteServer({
      configFile: path.join(WEB_ROOT, 'vite.config.ts'),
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
  const previewBinsWss = new WebSocketServer({ noServer: true });
  const MAX_PREVIEW_SPECTRUM_CLIENTS = 2;
  const MAX_PREVIEW_BINS_CLIENTS = 6;

  server.on('upgrade', (req, socket, head) => {
    // A socket reset while it is being refused must not end the server.
    socket.on('error', () => socket.destroy());
    const refuse = (status: string) => {
      socket.end(`HTTP/1.1 ${status}\r\nConnection: close\r\n\r\n`);
    };
    const url = requestUrl(req);
    if (url === null) {
      refuse('400 Bad Request');
      return;
    }
    if (refuseRequest(req, extraHosts, { upgrade: true }) !== null) {
      refuse('403 Forbidden');
      return;
    }
    const accept = (wss: WebSocketServer) => {
      wss.handleUpgrade(req, socket, head, (ws) => wss.emit('connection', ws, req));
    };
    if (url.pathname === '/api/audio/stream') {
      accept(audioWss);
    } else if (url.pathname === '/api/preview/bins') {
      if (previewBinsWss.clients.size >= MAX_PREVIEW_BINS_CLIENTS) refuse('503 Service Unavailable');
      else accept(previewBinsWss);
    } else if (url.pathname === '/api/preview/spectrum/stream') {
      // 2-client ceiling mirroring ESP32-P4 socket constraints
      if (previewSpectrumWss.clients.size >= MAX_PREVIEW_SPECTRUM_CLIENTS) refuse('503 Service Unavailable');
      else accept(previewSpectrumWss);
    } else {
      refuse('404 Not Found');
    }
  });

  // Preview-only 30 Hz 64-byte live spectrum stream for silky-smooth 60 FPS client interpolation.
  // Never touched on real Tab5 hardware (client only connects when /api/preview/state confirms simulated mode).
  previewBinsWss.on('connection', (ws: WebSocket) => {
    const timer = setInterval(() => {
      if (ws.readyState !== WebSocket.OPEN) {
        clearInterval(timer);
        return;
      }
      if (ws.bufferedAmount > 4096) return;
      const bins = computeSpectrumBins(Date.now());
      ws.send(bins, { binary: true });
    }, 33);

    ws.on('close', () => clearInterval(timer));
    ws.on('error', () => clearInterval(timer));
  });

  // Preview-only configurable binary spectrum frame stream (ORCS v1).
  // Distinct from real Tab5 firmware; computes peak-decimated frames from a real 2048-pt FFT over synthetic CU8 IQ.
  previewSpectrumWss.on('connection', async (ws: WebSocket, req) => {
    const { encodeOrcsFrame, ORCS_FLAG_DROPPED_PRIOR, ORCS_FLAG_PEAK_DECIMATED, ORCS_FLAG_SIMULATED } =
      await import('./web/src/dsp/orcsSpectrumProtocol.ts');
    const { ComplexFft, DEFAULT_SYNTH_CARRIERS, SyntheticCu8Generator, peakDecimateDbToUint8 } =
      await import('./web/src/dsp/sdrEngine.ts');

    const url = requestUrl(req) ?? new URL('http://localhost/');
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
    const wantedSpanHz = Math.round(Number.isFinite(rawSpan) ? rawSpan : sampleRateSps);
    const spanHz = clamp(wantedSpanHz, 120000, sampleRateSps);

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
      // With a radio attached the frames come from its IQ, or wait for it.
      const live = liveReceiver();
      if (live !== null) {
        const iq = liveSpectrum.window();
        if (iq === null) return;
        iqBlock.set(iq.subarray(iq.length - iqBlock.length));
      } else {
        gen.generate(iqBlock, fftSize * 2);
      }
      const frameRate = live?.sample_rate_sps ?? sampleRateSps;
      const frameSpan = live !== null ? clamp(wantedSpanHz, 1, frameRate) : spanHz;
      const spec = fft.computeCu8Spectrum(iqBlock, 2);
      peakDecimateDbToUint8(spec.smoothDb, frameRate, frameSpan, binCount, dbFloor, dbSpan, binScratch);
      const flags =
        ORCS_FLAG_PEAK_DECIMATED |
        (live === null ? ORCS_FLAG_SIMULATED : 0) |
        (droppedPrior ? ORCS_FLAG_DROPPED_PRIOR : 0);
      droppedPrior = false;
      const frame = encodeOrcsFrame(
        {
          sequence: ++seq,
          centerHz: live?.frequency_hz ?? state.frequency_hz,
          sampleRateSps: frameRate,
          spanHz: frameSpan,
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

  // The receiver is started first but is not required: with no radio the server
  // keeps answering from the simulated state, exactly as the preview does.
  if (receiver instanceof ReceiverBridge) {
    receiver.setExtraArgs(bridgeArgsFor(await loadRtlTcpSetting(SETTINGS_FILE)));
  }
  let everConnected = false;
  let lastFailure = '';
  const startReceiver = () =>
    receiver
      .start()
      .then((status) => {
        receiverStatus = status;
        if (status === null) throw new Error('did not answer');
        console.log(`OrcSDR receiver: ${receiver.describe()}: ${status.manufacturer} ${status.product} at ${status.frequency_hz} Hz`);
        lastFailure = '';
        // The first time the screen takes the radio's frequency. When the radio comes
        // back after a break it is put where the screen still is.
        if (everConnected) {
          tunedHz = null;
          followScreen();
        } else {
          followRadio(status);
        }
        everConnected = true;
      })
      .catch((err) => {
        const why = err instanceof Error ? err.message : String(err);
        if (why !== lastFailure) console.error(`OrcSDR receiver (${receiver.describe()}): ${why}; trying again every 10 s`);
        lastFailure = why;
      });
  void startReceiver();
  // Keep the status fresh, and start or reconnect a receiver that went away: an
  // unplugged dongle, a bridge that exited, a server that restarted.
  let retryAt = Date.now() + 10_000;
  setInterval(() => {
    if (receiver.running()) {
      retryAt = Date.now();
      void receiver.refreshStatus(1500).then((st) => {
        if (st !== null) receiverStatus = st;
      });
    } else if (Date.now() >= retryAt) {
      retryAt = Date.now() + 10_000;
      if (!(receiver instanceof ReceiverBridge)) receiver.stop();  // the bridge cleans up after itself
      void startReceiver();
    }
  }, 2000).unref();

  server.listen(PORT, HOST, () => {
    console.log(
      `OrcSDR Unified Web Server listening on http://${HOST}:${PORT} (${IS_PROD ? 'production' : 'development'})`,
    );
  });
}

void start();
