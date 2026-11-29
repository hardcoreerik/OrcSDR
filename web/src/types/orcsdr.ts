export type DashboardCategory = 'core' | 'audio' | 'digital' | 'aviation' | 'utility' | 'system';

export type DashboardId =
  | 'home'
  | 'fm'
  | 'am'
  | 'shortwave'
  | 'weather'
  | 'cb'
  | 'marine'
  | 'p25'
  | 'lora'
  | 'pocsag'
  | 'ft8'
  | 'sstv'
  | 'ais'
  | 'satellite'
  | 'adsb'
  | 'acars'
  | 'airband'
  | 'rf_lab'
  | 'dead_air'
  | 'wifi_analysis'
  | 'visualizer'
  | 'settings';

export interface RecentItem {
  id: string;
  title: string;
}

// Mirrors apps/orcsdr-tab5/ui/web_console.cpp GET /api/status response
export interface FirmwareStatus {
  wifi_ip: string;
  wifi_connected: boolean;
  usb_connected: boolean;
  rtl_ready: boolean;
  receiving: boolean;
  sound_enabled: boolean;
  stereo: boolean;
  rds_carrier: boolean;
  rds_locked: boolean;
  program_service: string;
  radio_text: string;
  pi_code: string;
  recording: boolean;
  mode: string;
  frequency_hz: number;
  requested_frequency_hz: number;
  span_hz: number;
  step_hz: number;
  filter_bandwidth_hz: number;
  effective_sps: number;
  battery_percent: number;
  signal_dbfs: number;
  left_dbfs: number;
  right_dbfs: number;
  volume: number;
  clock: string;
  date: string;
  recent: RecentItem[];
  spectrum: number[];
  web: { enabled: boolean };
}

export interface PreviewFmState {
  presets_hz: number[];
  preset_index: number;
  preset_count: number;
  gain_auto: boolean;
  gain_auto_selecting: boolean;
  gain_tenth_db: number;
  gain_steps_tenth_db: number[];
  clipping_percent: number;
  graphics_enabled: boolean;
  preset_scanning: boolean;
  program_type: string;
  target_sps: number;
  usb_overruns: number;
  consumer_drops: number;
  audio_underruns: number;
  dsp_percent: number;
  audio_ring_pressure_percent: number;
  last_error: string;
  step_options_hz: number[];
  filter_options_hz: number[];
  simulated_stations: Array<{ frequency_hz: number; ps: string; pty: string }>;
}

// ---- FT8 / FT4 / JS8 Types (mirroring apps/orcsdr-tab5/ui/ft8_*.hpp) ----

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

// Mirrors DecodeFlags in ft8_model.hpp
export const FT8_DECODE_FLAGS = {
  assisted: 1 << 0,
  hash_resolved: 1 << 1,
  multi_frame: 1 << 2,
  snr_unavailable: 1 << 3,
  new_station: 1 << 4,
  heard_before: 1 << 5,
  worked: 1 << 6,
} as const;

// Mirrors DecoderCapability in ft8_decoder_backend.hpp
export const FT8_DECODER_CAPS = {
  ft8: 1 << 0,
  ft4: 1 << 1,
  js8: 1 << 2,
  assisted: 1 << 3,
  message_assembly: 1 << 4,
  js8_normal: 1 << 5,
} as const;

export interface Ft8Decode {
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

export interface Ft8HeardInfo {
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

export interface Ft8HunterBandResult {
  enabled: boolean;
  visited: boolean;
  evidence: Ft8HunterEvidence;
  slots_observed: number;
  sync_candidates: number;
  valid_decodes: number;
  best_snr_db: number;
  peak_dbfs: number;
}

export interface Ft8HunterSnapshot {
  mode: Ft8HunterMode;
  phase: Ft8HunterPhase;
  current_band: number | null;
  best_band: number | null;
  slots_per_band: number;
  results: Ft8HunterBandResult[];
}

export interface Ft8PreviewState {
  utc_ms: number;
  clock_valid: boolean;
  clock_sync_level: Ft8ClockSyncLevel;
  clock_sync_age_s: number;
  receiver_running: boolean;
  gain_auto: boolean;
  gain_tenth_db: number;
  gain_available: boolean;
  gain_steps_tenth_db: number[];
  rtl_agc_available: boolean;
  rtl_agc: boolean;
  iq_dbfs: number;
  iq_clip_pct: number;
  candidate_count: number;
  last_slot_decodes: number;
  selected_band: number;
  mode: Ft8DigitalMode;
  decoder_capabilities: number;
  decoder_state: Ft8DecoderState;
  mem_free: number;
  mem_largest: number;
  mem_needed: number;
  mem_holders: string;
  expert_tuning: boolean;
  dial_custom: boolean;
  dial_hz: number;
  station_known: boolean;
  station_latitude: number;
  station_longitude: number;
  station_grid: string;
  map_labels: boolean;
  hunter: Ft8HunterSnapshot;
  decodes: Ft8Decode[];
  heard_db: Record<string, Ft8HeardInfo>;
  wf_sequence: number;
  wf_rows: number;
  wf_bins: number;
}

export interface Ft8WaterfallPayload {
  sequence: number;
  rows: number;
  bins: number;
  audio_low_hz: number;
  audio_high_hz: number;
  // Base64 encoded row-major uint8 array (newest row at index 0)
  data_b64: string;
}

export interface Ft8WorldSegment {
  kind: number; // 0 = coastline, 1 = country border
  points: number[]; // flat [lonDeg, latDeg, ...]
}

export interface Ft8WorldDataPayload {
  source: string;
  credit: string;
  segments: Ft8WorldSegment[];
}

// ---- LoRa / Meshtastic Types (mirroring apps/orcsdr-tab5/ui/lora_dashboard.hpp) ----

export type LoraIqCaptureState = 'idle' | 'recording' | 'decoding' | 'ready';

export interface LoraNode {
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

export interface LoraEvent {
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

export interface LoraPreviewState {
  uptime_ms: number;
  region_index: number;
  region_code: string;
  region_start_hz: number;
  region_end_hz: number;
  slot: number;
  slot_count: number;
  default_slot: number;
  frequency_hz: number;
  bandwidth_hz: number;
  spreading_factor: number;
  persisted: boolean;
  monitoring: boolean;
  native_decoder_ready: boolean;
  key_loaded: boolean;
  logging_enabled: boolean;
  log_status: string;
  iq_state: LoraIqCaptureState;
  iq_sample_count: number;
  iq_last_status: string;
  scanning: boolean;
  survey_progress: number;
  survey_total: number;
  survey_results: LoraSurveyReading[];
  receiver_location_valid: boolean;
  receiver_latitude: number;
  receiver_longitude: number;
  selected_node_id: number;
  decoded_frames: number;
  crc_ok: number;
  encrypted_frames: number;
  preambles_detected: number;
  header_failures: number;
  crc_failures: number;
  last_cfo_hz: number;
  usb_overruns: number;
  consumer_drops: number;
  log_drops: number;
  nodes: LoraNode[];
  events: LoraEvent[];
  export_count: number;
}

// ---- AM Broadcast Types (mirroring apps/orcsdr-tab5/ui/am_dashboard.hpp & am_finder.hpp) ----

export interface AmScanCandidate {
  frequency_hz: number;
  level_dbfs: number;
  selected: boolean;
}

export type AmHardwareProfile = 'hf_tuner_v4' | 'direct_q_v3';

export interface AmPreviewState {
  frequency_hz: number;
  step_hz: number;
  step_options_hz: number[];
  scan_spacing_hz: 10000 | 9000;
  filter_bandwidth_hz: number;
  span_hz: number;
  presets_hz: number[];
  preset_page: number;
  preset_pages: number;
  presets_per_page: number;
  graphics_enabled: boolean;
  hardware_profile: AmHardwareProfile;
  gain_available: boolean;
  gain_auto: boolean;
  gain_auto_selecting: boolean;
  gain_tenth_db: number;
  gain_steps_tenth_db: number[];
  rtl_agc_available: boolean;
  rtl_agc: boolean;
  clipping_percent: number;
  scan_active: boolean;
  scan_step: number;
  scan_total: number;
  scan_frequency_hz: number;
  scan_results: AmScanCandidate[];
  scan_prompt_active: boolean;
  matched_station: { frequency_hz: number; label: string; format: string } | null;
  simulated_stations: Array<{ frequency_hz: number; label: string; format: string }>;
}

// ---- Shortwave Explorer Types (mirroring apps/orcsdr-tab5/ui/shortwave_*.hpp) ----

export type ShortwaveDemodMode = 'AM' | 'USB' | 'LSB';
export type ShortwaveModeChoice = 'auto' | 'am' | 'usb' | 'lsb';
export type ShortwaveReceiverRoute = 'direct_q' | 'hf_upconverter' | 'tuner' | 'unknown';
export type ShortwaveNoiseReduction = 'off' | 'low' | 'high';
export type ShortwaveSquelchMode = 'off' | 'auto' | 'manual';
export type ShortwaveStorageStatus = 'ready' | 'unavailable' | 'read_failed' | 'write_failed';

export interface ShortwaveBroadcastBand {
  label: string;
  min_hz: number;
  max_hz: number;
  default_hz: number;
}

export interface ShortwaveStationCard {
  station: string;
  program: string;
  callsign: string;
  country: string;
  language: string;
  transmitter: string;
  target: string;
  source: string;
  frequency_hz: number;
  tolerance_hz: number;
  start_utc_minute: number;
  end_utc_minute: number;
  days_mask: number;
  power_w: number;
}

export interface ShortwaveModeGuide {
  region: string;
  likely_mode: string;
  supported_now: boolean;
}

export interface ShortwaveHuntCandidate {
  frequency_hz: number;
  level_dbfs: number;
}

export interface ShortwaveMemoryRecord {
  frequency_hz: number;
  bandwidth_hz: number;
  saved_utc: number;
  favorite: boolean;
  mode: ShortwaveDemodMode;
  station: string;
  callsign: string;
  country: string;
  language: string;
  notes: string;
}

export interface ShortwaveLogRecord {
  timestamp_utc: number;
  local_offset_minutes: number;
  frequency_hz: number;
  bandwidth_hz: number;
  signal_dbfs: number;
  mode: ShortwaveDemodMode;
  station: string;
  program: string;
  callsign: string;
  country: string;
  language: string;
  device: string;
  antenna: string;
  notes: string;
  recording_path: string;
}

export interface ShortwavePreviewState {
  frequency_hz: number;
  step_hz: number;
  step_options_hz: number[];
  filter_bandwidth_hz: number;
  span_hz: number;
  mode: ShortwaveDemodMode;
  mode_choice: ShortwaveModeChoice;
  mode_auto: boolean;
  clarifier_hz: number;
  spectrum_inverted: boolean;
  band_label: string | null;
  region_label: string;
  mode_guide: ShortwaveModeGuide;
  dsp: {
    noise_reduction: ShortwaveNoiseReduction;
    auto_notch: boolean;
    squelch: ShortwaveSquelchMode;
    squelch_dbfs: number;
    audio_boost: boolean;
    clean_active: boolean;
  };
  dsp_metrics: {
    squelch_open: boolean;
    notch_active: boolean;
    notch_hz: number;
  };
  controls: {
    route: ShortwaveReceiverRoute;
    device: string;
    tuner_agc_available: boolean;
    tuner_agc: boolean;
    rtl_agc_available: boolean;
    rtl_agc: boolean;
    rf_gain_available: boolean;
    gain_tenth_db: number;
    gain_steps_tenth_db: number[];
    clipping_percent: number;
  };
  utc_valid: boolean;
  utc_minute: number;
  utc_weekday: number;
  storage_status: ShortwaveStorageStatus;
  bands: ShortwaveBroadcastBand[];
  builtin_stations: ShortwaveStationCard[];
  hunt_band_index: number;
  hunt_active: boolean;
  hunt_step: number;
  hunt_total: number;
  hunt_candidates: ShortwaveHuntCandidate[];
  memories: ShortwaveMemoryRecord[];
  logs: ShortwaveLogRecord[];
  matched_signal: { frequency_hz: number; label: string; mode: ShortwaveDemodMode } | null;
}

// ---- ADS-B 1090 MHz Types (mirroring apps/orcsdr-tab5/ui/adsb_dashboard.hpp & adsb_decoder.hpp) ----

export type AdsbRangeNm = 10 | 25 | 50 | 100;

export interface AdsbAircraft {
  icao: number;
  icao_hex: string;
  callsign: string;
  registration: string;
  type: string;
  owner: string;
  altitude_ft: number;
  speed_kts: number;
  heading_deg: number;
  vertical_rate_fpm: number;
  range_nm: number;
  bearing_deg: number;
  latitude: number;
  longitude: number;
  signal_dbfs: number;
  has_callsign: boolean;
  has_altitude: boolean;
  has_speed: boolean;
  has_heading: boolean;
  has_vertical_rate: boolean;
  has_position: boolean;
  stale: boolean;
  last_seen_utc: number;
  simulated: true;
}

export interface AdsbSimulatedMessage {
  id: number;
  timestamp_utc: number;
  df: 17 | 11;
  type_code: number;
  kind: 'IDENT' | 'POS_EVEN' | 'POS_ODD' | 'VELOCITY' | 'ALL_CALL';
  icao_hex: string;
  callsign: string;
  raw_hex: string;
  summary: string;
  signal_dbfs: number;
  simulated: true;
}

export interface AdsbPreviewState {
  simulated: true;
  receiving: boolean;
  revision: number;
  frequency_hz: number;
  effective_sps: number;
  total_messages: number;
  message_rate: number;
  strongest_signal_dbfs: number;
  usb_overruns: number;
  consumer_drops: number;
  aircraft_count: number;
  visible_count: number;
  selected_icao: number;
  locked: boolean;
  atc_listening: boolean;
  labels_enabled: boolean;
  faa_aircraft_installed: boolean;
  faa_aviation_installed: boolean;
  offline_map_installed: boolean;
  settings: {
    location_configured: boolean;
    latitude: number;
    longitude: number;
    radar_range_nm: AdsbRangeNm;
    atc_frequency_hz: number;
    atc_label: string;
    gain_tenth_db: number;
    gain_supported: boolean;
    gain_auto_supported: boolean;
    gain_auto: boolean;
  };
  rate_history: number[];
  signal_history: number[];
  aircraft: AdsbAircraft[];
  recent_messages: AdsbSimulatedMessage[];
}

// ---- SSTV Receiver Types (mirroring apps/orcsdr-tab5/ui/sstv_dashboard.hpp, sstv_receiver.hpp, sstv_export.hpp) ----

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

export interface SstvModeSpec {
  ordinal: number;
  id: string;
  name: string;
  vis: number;
  width: number;
  height: number;
  line_ms: number;
  family: 'Robot' | 'Martin' | 'Scottie' | 'PD';
}

export interface SstvProfile {
  index: number;
  name: string;
  hz: number;
  usb: boolean;
  description: string;
}

export interface SstvGalleryEntry {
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
  identification: 'none' | 'vis' | 'sync' | 'manual';
  identification_label: string;
  identification_score: number;
  completeness_label: string;
  origin_label: string;
  end_reason: string;
  end_label: string;
  vis_code: number;
  sync_locked: number;
  sync_missed: number;
  save_state: 'none' | 'pending' | 'saving' | 'saved' | 'failed' | 'skipped';
  save_label: string;
  filename: string;
  simulated: true;
}

export interface SstvAudioCombPayload {
  low_hz: number;
  high_hz: number;
  bins: number;
  rows: number;
  sequence: number;
  sync_tone_hz: number;
  data: number[][];
}

export interface SstvPreviewState {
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
    identification: 'none' | 'vis' | 'sync' | 'manual';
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
  gallery: SstvGalleryEntry[];
  profiles: SstvProfile[];
  modes: SstvModeSpec[];
  steps_hz: number[];
}

// ---- ACARS VHF Datalink Types (mirroring apps/orcsdr-tab5/ui/acars_dashboard_model.hpp & acars_interpret.hpp) ----

export type AcarsRegionId = 'north_america' | 'europe' | 'asia_pacific';
export type AcarsTextFormat = 'escaped' | 'plain';
export type AcarsMessageFilter = 'all' | 'repaired_only';
export type AcarsAircraftSort = 'recent' | 'most_messages';
export type AcarsDemoScenario = 'mixed' | 'full' | 'empty' | 'disconnected' | 'paused' | 'no_time';
export type AcarsReceiverState = 'disconnected' | 'unavailable' | 'paused' | 'running' | 'error';
export type AcarsTuneState = 'not_tuned' | 'pending' | 'tuned' | 'failed';
export type AcarsSource = 'live' | 'demo';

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

export interface PreviewState {
  simulated: boolean;
  hardware_attached: boolean;
  deployment_profile: string;
  notice: string;
  fm: PreviewFmState;
  ft8: Ft8PreviewState;
  lora: LoraPreviewState;
  am: AmPreviewState;
  shortwave: ShortwavePreviewState;
  adsb: AdsbPreviewState;
  sstv: SstvPreviewState;
  acars: AcarsPreviewState;
}

// Mirrors apps/orcsdr-tab5/ui/sstv_export.cpp GET /api/sstv
export interface SstvStatus {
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

export type AudioStreamState =
  | 'off'
  | 'connecting'
  | 'buffering'
  | 'live'
  | 'reconnecting'
  | 'error';

export type ConnectionMode = 'connecting' | 'simulated' | 'hardware' | 'disconnected';
