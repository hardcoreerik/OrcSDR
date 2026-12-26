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
  | 'digital_voice'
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
  signal_dbfs: number | null; // null: a radio is attached but no level is measured yet
  left_dbfs: number;
  right_dbfs: number;
  volume: number;
  clock: string;
  date: string;
  recent: RecentItem[];
  spectrum: number[];
  web: { enabled: boolean };
}

export interface HdRadioSubchannel {
  index: number; // 1..4 (HD1..HD4)
  label: string; // e.g. "HD1", "HD2"
  name: string;
  genre: string;
  title: string;
  artist: string;
  album: string;
  codec: 'HDC';
  bitrate_kbps: number;
}

export interface HdRadioPreviewState {
  available: boolean;
  sync_state: 'unavailable' | 'acquiring' | 'locked';
  blend_mode: 'auto' | 'force_analog';
  blended_digital: boolean;
  active_subchannel: number;
  station_short_name: string;
  station_slogan: string;
  facility_id: string;
  service_mode: 'MP1' | 'MP3' | 'MP11';
  mer_db: number | null;
  cd_no_dbhz: number | null;
  ber: number | null;
  subchannels: HdRadioSubchannel[];
}

export interface DabServiceInfo {
  sid: string;
  subchannel_id: number;
  label: string;
  short_label: string;
  pty: string;
  codec: 'DAB+ HE-AAC v2' | 'DAB MP2';
  bitrate_kbps: number;
  sample_rate_khz: 48 | 32;
  channels: 'Stereo' | 'Parametric Stereo' | 'Mono';
  protection: string; // e.g. "EEP 3-A", "EEP 2-A"
  cu_used: number;
  dls: string;
  dl_plus_title: string;
  dl_plus_artist: string;
}

export interface DabEnsembleInfo {
  block: string;
  frequency_hz: number;
  eid: string;
  label: string;
  transmission_mode: 'Mode I';
  snr_db: number;
  fic_crc_pct: number;
  freq_offset_hz: number;
  aac_frame_errors: number;
  services: DabServiceInfo[];
}

export interface DabPreviewState {
  active_block: string;
  active_frequency_hz: number;
  active_sid: string;
  scanning: boolean;
  sync_locked: boolean;
  ensembles: DabEnsembleInfo[];
}

export interface PreviewFmState {
  broadcast_standard: 'fm' | 'hd' | 'dab';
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
  simulated_stations: Array<{
    frequency_hz: number;
    ps: string;
    pty: string;
    has_hd?: boolean;
    hd_count?: number;
  }>;
  hd_radio: HdRadioPreviewState;
  dab: DabPreviewState;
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

// ---- AIS Maritime Types (mirroring apps/orcsdr-tab5/ui/ais_dashboard.hpp) ----

export type AisStationKind =
  | 'vessel_a'
  | 'vessel_b'
  | 'base_station'
  | 'aid_physical'
  | 'aid_virtual'
  | 'sar_aircraft'
  | 'other'
  | 'aid_2026';

export type AisIdentityKind = 'mmsi' | 'source_id28';

export type AisReceiveState = 'disconnected' | 'ready' | 'recording' | 'unavailable';

export type AisDemoScenario =
  | 'mixed'
  | 'events_and_spectrum'
  | 'no_receiver_location'
  | 'empty'
  | 'tuning'
  | 'disconnected';

export interface AisTrackFix {
  lat_e7: number;
  lon_e7: number;
  age_s: number;
}

export interface AisTarget {
  mmsi: number;
  source_id28: number;
  identity_kind: AisIdentityKind;
  station: AisStationKind;
  name: string;
  callsign: string;
  destination: string;
  description: string;
  ship_type: number;
  nav_status: string;
  nav_status_code: number | null;
  has_position: boolean;
  has_speed: boolean;
  has_course: boolean;
  has_heading: boolean;
  position_stale: boolean;
  lat_e7: number;
  lon_e7: number;
  speed_tenths_kn: number;
  course_tenths_deg: number;
  heading_deg: number;
  position_age_s: number;
  heard_age_s: number;
  history: AisTrackFix[];
  last_type: number;
}

export interface AisMessage {
  mmsi: number;
  source_id28: number;
  identity_kind: AisIdentityKind;
  type: number;
  channel: 0 | 1 | 2;
  age_ms: number;
  crc_ok: boolean;
  summary: string;
  raw_hex: string;
  raw_truncated: boolean;
}

export interface AisEvent {
  mmsi: number;
  source_id28: number;
  identity_kind: AisIdentityKind;
  type: number;
  age_s: number;
  safety_related: boolean;
  title: string;
  detail: string;
}

export interface AisPreviewState {
  simulated: true;
  receive_only: true;
  test_replay: boolean;
  demo_mode: boolean;
  demo_scenario: AisDemoScenario;
  revision: number;
  receiver: AisReceiveState;
  receiver_settled: boolean;
  coordinates_valid: boolean;
  receiver_lat_e7: number;
  receiver_lon_e7: number;
  ais1_enabled: boolean;
  ais2_enabled: boolean;
  channels_fixed_in_firmware: boolean;
  long_range: boolean;
  nmea_output: boolean;
  logging: boolean;
  long_range_available: boolean;
  nmea_available: boolean;
  journal_available: boolean;
  events_collected: boolean;
  sd_available: boolean;
  rtl_tcp: boolean;
  center_hz: number;
  sample_rate_sps: number;
  frames: [number, number];
  crc_ok: [number, number];
  crc_failed: [number, number];
  iq_drops: number;
  elapsed_s: number;
  spectrum_valid: [boolean, boolean];
  spectrum_dbfs: [number[], number[]];
  targets_capacity: number;
  messages_capacity: number;
  events_capacity: number;
  targets: AisTarget[];
  messages: AisMessage[];
  events: AisEvent[];
}

// ---- CB Radio Types (mirroring apps/orcsdr-tab5/ui/cb_dashboard.hpp & cb_scanner.hpp) ----

export interface CbActivityHit {
  channel_index: number; // 0..39
  channel_number: number; // 1..40
  frequency_hz: number;
  start_ms: number;
  duration_ms: number;
  peak_snr_db: number;
}

export interface CbPreviewState {
  simulated: true;
  receive_only: true;
  demo_mode: boolean;
  demo_scenario: 'active' | 'quiet' | 'busy' | 'disconnected';
  receiving: boolean;
  channel_index: number; // 0..39
  frequency_hz: number;
  demod: 'AM' | 'USB' | 'LSB';
  clarifier_hz: number;
  squelch_db: number;
  squelch_open: boolean;
  signal_dbfs: number;
  noise_floor_dbfs: number;
  scanner_state: 'off' | 'watching' | 'settling' | 'receiving' | 'hang' | 'held';
  priority_enabled: boolean;
  priority_channel: number; // 0..39 (default 8 = Ch 9)
  lockouts: number[]; // channel indices 0..39
  channel_snr_db: number[]; // 40 channels
  channel_active: boolean[]; // 40 channels
  channel_hits: number[]; // 40 channels
  log_capacity: number;
  hits: CbActivityHit[];
}

// ---- Airband Aviation Types (mirroring apps/orcsdr-tab5/ui/airband_dashboard.hpp, airband_scanner.hpp, airband_catalog.hpp) ----

export interface AirbandBankEntry {
  frequency_hz: number;
  label: string;
  airport_ident: string;
  airport_name: string;
  service: string;
  distance_nm: number;
  source_class: string;
  locked_out: boolean;
}

export interface AirbandActivityEntry {
  frequency_hz: number;
  label: string;
  start_ms: number;
  duration_ms: number;
  peak_snr_db: number;
}

export interface AirbandPreviewState {
  simulated: true;
  receive_only: true;
  demo_mode: boolean;
  demo_scenario: 'active' | 'empty' | 'no_location' | 'disconnected';
  receiving: boolean;
  frequency_hz: number;
  spacing: '25khz' | '833khz';
  filter_bandwidth_hz: number;
  scan_source: 'airport_bank' | 'full_band';
  scan_state: 'off' | 'scanning' | 'settling' | 'receiving' | 'hang' | 'held';
  priority_guard: boolean;
  squelch_db: number;
  squelch_open: boolean;
  signal_dbfs: number;
  noise_floor_dbfs: number;
  location_configured: boolean;
  radius_nm: number; // 0 = all
  catalog_status: 'ok' | 'no_location' | 'no_source' | 'no_matching_entries';
  bank_capacity: number;
  activity_capacity: number;
  bank: AirbandBankEntry[];
  activity: AirbandActivityEntry[];
}

// ---- POCSAG Pager Types (mirroring apps/orcsdr-tab5/ui/pocsag_dashboard.hpp & pocsag_decoder_core.hpp) ----

export interface PocsagMessageItem {
  id: number;
  timestamp_ms: number;
  capcode: number;
  function: number;
  type: 'alpha' | 'numeric' | 'tone_only' | 'unknown';
  baud: number;
  inverted: boolean;
  truncated: boolean;
  corrected_bits: number;
  uncorrectable_words: number;
  text: string;
}

export interface PocsagIdentitySummary {
  capcode: number;
  alias: string;
  group: string;
  watched: boolean;
  muted: boolean;
  hit_count: number;
  last_seen_ms: number;
}

export interface PocsagPreviewState {
  simulated: true;
  receive_only: true;
  demo_mode: boolean;
  demo_scenario: 'active' | 'empty' | 'scanning' | 'disconnected';
  receiving: boolean;
  frequency_hz: number;
  baud_override: 0 | 512 | 1200 | 2400; // 0 = AUTO
  polarity_override: 0 | 1 | 2; // 0 = AUTO, 1 = NORMAL, 2 = INVERTED
  scanning: boolean;
  scan_index: number;
  scan_count: number;
  scan_frequency_hz: number;
  candidate_frequencies_hz: number[];
  stats: {
    lock: 'no_signal' | 'searching' | 'locked' | 'lost';
    detected_baud: number;
    inverted: boolean;
    fsk_deviation_hz: number;
    frequency_offset_hz: number;
    codewords_total: number;
    codewords_valid: number;
    codewords_corrected: number;
    corrected_bit_count: number;
    codewords_uncorrectable: number;
    parity_failures: number;
    batches_synced: number;
    sync_losses: number;
    messages_decoded: number;
    messages_alpha: number;
    messages_numeric: number;
    messages_tone_only: number;
    messages_truncated: number;
    soft_symbols: number[];
    fec_history: number[]; // 0=valid, 1=corrected, 2=uncorrectable
  };
  message_capacity: number;
  identity_capacity: number;
  messages: PocsagMessageItem[];
  identities: PocsagIdentitySummary[];
}

// ---- P25 Radio Types (mirroring apps/orcsdr-tab5/ui/p25_dashboard.hpp, p25_config.hpp, p25_decoder_core.hpp) ----

export interface P25GrantItem {
  valid: boolean;
  encrypted: boolean;
  emergency: boolean;
  tdma: boolean;
  slot: number;
  talkgroup: number;
  talkgroup_alias: string;
  source_id: number;
  frequency_hz: number;
  seen_ms: number;
}

export interface P25PreviewState {
  simulated: true;
  receive_only: true;
  demo_mode: boolean;
  demo_scenario: 'phase1_clear' | 'encrypted_call' | 'phase2_sync_only' | 'no_sync' | 'disconnected';
  running: boolean;
  driver_ready: boolean;
  frequency_hz: number;
  span_hz: number;
  effective_sps: number;
  target_sps: number;
  relative_dbfs: number;
  modulation_configured: 'auto' | 'c4fm' | 'cqpsk';
  modulation_selected: 'auto' | 'c4fm' | 'cqpsk';
  frame_sync: boolean;
  identity_valid: boolean;
  system_name: string;
  nac: number;
  wacn: number;
  system_id: number;
  rfss: number;
  site: number;
  auto_follow: boolean;
  encryption_skip: boolean;
  hold: boolean;
  hold_talkgroup: number;
  following_voice: boolean;
  voice_encrypted: boolean;
  voice_algorithm_id: number;
  voice_key_id: number;
  imbe_frames: number;
  imbe_errors: number;
  phase2_acquisition: boolean;
  phase2_grants: number;
  phase2_sync_words: number;
  phase2_voice_bursts: number;
  phase2_control_bursts: number;
  tsbk_good: number;
  tsbk_failed: number;
  nid_good: number;
  nid_failed: number;
  estimated_ber_percent: number;
  lock_quality_percent: number;
  afc_offset_hz: number;
  usb_overruns: number;
  consumer_drops: number;
  audio_underruns: number;
  dsp_percent: number;
  control_channels_hz: number[];
  candidate_index: number;
  talkgroups: Array<{ id: number; alias: string; muted: boolean }>;
  profiles: Array<{ id: string; name: string }>;
  active_profile_id: string;
  current_grant: P25GrantItem | null;
  recent_grants: P25GrantItem[];
}

// ---- RF Lab Types (mirroring apps/orcsdr-tab5/ui/rf_lab.hpp) ----

export interface RfLabRecordItem {
  id: number;
  timestamp_utc: number;
  frequency_hz: number;
  sample_rate_sps: number;
  peak_dbfs: number;
  noise_floor_dbfs: number;
  obw_hz: number;
  note: string;
}

export interface RfLabPreviewState {
  simulated: true;
  receive_only: true;
  demo_mode: boolean;
  demo_scenario: 'nominal' | 'overloaded' | 'disconnected';
  source_available: boolean;
  frequency_hz: number;
  sample_rate_sps: number;
  effective_sps: number;
  ppm: number;
  gain_mode: 'automatic' | 'manual';
  gain_tenth_db: number;
  gain_ladder_tenth_db: number[];
  rtl_agc: boolean;
  bias_tee: boolean;
  tuner_bandwidth_requested_hz: number;
  tuner_bandwidth_applied_hz: number;
  tuner_bandwidths_hz: number[];
  usb_overruns: number;
  consumer_drops: number;
  sd_writable: boolean;
  driver_version: string;
  device: string;
  health: string;
  peak_dbfs: number;
  noise_floor_dbfs: number;
  channel_power_dbfs: number;
  obw_hz: number;
  marker_a_hz: number;
  marker_b_hz: number;
  records: RfLabRecordItem[];
}

// ---- Dead Air Types (mirroring apps/orcsdr-tab5/ui/dead_air_model.hpp & dead_air_veil26.hpp) ----

export type DeadAirReadingStatus = 'unavailable' | 'warming_up' | 'current' | 'stale';

export interface DeadAirReading {
  value: number;
  baseline: number;
  age_ms: number;
  present: boolean;
  valid: boolean;
  baseline_valid: boolean;
  status: DeadAirReadingStatus;
}

export interface DeadAirEventItem {
  sequence: number;
  monotonic_ms: number;
  unix_time: number;
  frequency_hz: number;
  source: 'rf' | 'audio' | 'environment' | 'manual' | 'sweep';
  kind:
    | 'rf_rise'
    | 'audio_burst'
    | 'temperature_change'
    | 'humidity_change'
    | 'pressure_change'
    | 'manual_marker'
    | 'sweep_start'
    | 'sweep_stop';
  value: number;
  reference: number;
  threshold: number;
  sensitivity: 'quiet' | 'standard' | 'sensitive';
}

export interface DeadAirClipInfo {
  name: string;
  sha16: string;
  duration_ds: number;
  truncated: boolean;
  demod: string;
  frequency_hz: number;
  speaker_on: boolean;
  mic: boolean;
  event_seqs: number[];
}

export interface DeadAirPreviewState {
  simulated: true;
  receive_only: true;
  demo_mode: boolean;
  demo_scenario: 'monitoring' | 'env_absent' | 'disconnected';
  receiver_ready: boolean;
  receiver_settled: boolean;
  recording: boolean;
  sweeping: boolean;
  sweep_preset: number;
  sweep_dwell_ms: number;
  sweep_hops: number;
  audio_available: boolean;
  frequency_hz: number;
  sample_rate_sps: number;
  demod: 'NFM' | 'WFM' | 'AM' | 'USB' | 'LSB';
  sensitivity: 'quiet' | 'standard' | 'sensitive';
  session_elapsed_s: number;
  environment_sensor_attached: boolean;
  rf_level_dbfs: DeadAirReading;
  audio_level_dbfs: DeadAirReading;
  temperature_c: DeadAirReading;
  humidity_rh: DeadAirReading;
  pressure_hpa: DeadAirReading;
  motion_g: DeadAirReading;
  rf_history_dbfs: Array<number | null>; // null = gap
  audio_envelope: number[];
  recorder_state: 'unavailable' | 'starting' | 'active' | 'failed' | 'stopped';
  recorder_saved: number;
  recorder_dropped: number;
  clips_enabled: boolean;
  clips: DeadAirClipInfo[];
  event_capacity: number;
  events: DeadAirEventItem[];
  veil_enabled: boolean;
  veil_alphabet: 'latin' | 'elder';
  veil_intention: string;
}

// ---- 2.4 GHz Wi-Fi Analysis Types (mirroring apps/orcsdr-tab5/ui/rf24_dashboard.hpp) ----

export interface WifiAnalysisAp {
  ssid: string;
  bssid: string;
  rssi: number;
  channel: number;
  secondary_channel_offset: number;
  security: string;
  phy: string;
  secure: boolean;
}

export interface WifiAnalysisPreviewState {
  simulated: true;
  receive_only: true;
  demo_mode: boolean;
  demo_scenario: 'idle' | 'scanned' | 'congested' | 'unavailable';
  ready: boolean;
  scanning: boolean;
  scan_complete: boolean;
  scan_age_seconds: number;
  scan_duration_ms: number;
  message: string;
  total_access_point_count: number;
  capacity: number;
  csi_available: boolean;
  access_points: WifiAnalysisAp[];
}

// ---- Global Settings Types (mirroring apps/orcsdr-tab5/ui/settings_app.hpp) ----

export interface SettingsPreviewState {
  simulated: true;
  device_profile: 'tab5_display' | 'headless_p4';
  wifi_power_enabled: boolean;
  wifi_start_at_boot: boolean;
  wifi_external_antenna: boolean;
  wifi_connected: boolean;
  wifi_ssid: string;
  wifi_ip: string;
  wifi_rssi: number;
  wifi_hosted_host_version: string;
  wifi_hosted_c6_version: string;
  location_configured: boolean;
  latitude: number;
  longitude: number;
  location_label: string;
  radar_range_nm: number;
  map_pack: string;
  brightness: number;
  rotation: number;
  screen_timeout_sec: number;
  volume: number;
  sound_default: boolean;
  auto_start_reception: boolean;
  graphics_default: boolean;
  rtl_usb_safe_mode: boolean;
  default_band: string;
  receiver_source: 0 | 1 | 2; // 0 auto, 1 local USB, 2 remote rtl_tcp
  remote_server: string;
  remote_status: string;
  rt_rate_cap: 0 | 1 | 2;
  rt_ppm: number;
  rt_direct: 0 | 1 | 2;
  rt_offset_on: boolean;
  rt_wifi_keep: boolean;
  sd_ready: boolean;
  sd_total_bytes: number;
  sd_free_bytes: number;
  web_console_enabled: boolean;
  web_console_listening: boolean;
  web_console_url: string;
  battery_level: number;
  battery_mv: number;
  vbus_mv: number;
  charging_state: string;
  build_identity: string;
  uptime_seconds: number;
  rtc_valid: boolean;
  rtc_utc: string;
  utc_offset_minutes: number;
  ntp_state: 'idle' | 'syncing' | 'done' | 'failed';
  catalog_packs: Array<{
    id: string;
    title: string;
    version: string;
    status: string;
    installed: boolean;
    update_available: boolean;
  }>;
}

export interface DigitalVoiceAudioView {
  available: boolean;
  phase:
    | 'unavailable'
    | 'listening'
    | 'acquiring'
    | 'buffering'
    | 'decoding'
    | 'silence_frame'
    | 'degraded'
    | 'call_ended'
    | 'protected_voice'
    | 'privacy_unknown'
    | 'muted';
  listen: 'automatic' | 'ts1' | 'ts2' | 'mute';
  active_slot: number;
  level: number; // 0..8
  privacy_ts1: 0 | 1 | 2; // 0 unknown, 1 clear, 2 protected
  privacy_ts2: 0 | 1 | 2;
  speech_frames: number;
  silence_frames: number;
  error_frames: number;
  concealed_frames: number;
  underruns: number;
  buffered_ms: number;
  latency_ms: number;
  source_id: number;
  destination_id: number;
  group_call: boolean;
}

export interface DigitalVoiceScanHit {
  protocol: 'unknown' | 'p25_phase1' | 'p25_phase2' | 'dmr' | 'dstar' | 'ysf' | 'nxdn48' | 'nxdn96';
  evidence: 'none' | 'energy' | 'candidate' | 'sync' | 'integrity_valid' | 'identity_valid';
  frequency_hz: number;
  has_frequency: boolean;
  ran: number;
  ran_valid: boolean;
  colour_code: number;
  colour_code_valid: boolean;
  timeslot: number;
  timeslot_valid: boolean;
  source_id: number;
  destination_id: number;
  has_source: boolean;
  has_destination: boolean;
  group_call: boolean;
  nxdn_channel: 'unknown' | 'rdch' | 'rcch' | 'rtch' | 'other';
  nxdn_channel_valid: boolean;
  seen_count: number;
  first_time: string;
  last_time: string;
  is_new: boolean;
  saved: boolean;
}

export interface DigitalVoiceObservedSystem {
  protocol: 'unknown' | 'p25_phase1' | 'p25_phase2' | 'dmr' | 'dstar' | 'ysf' | 'nxdn48' | 'nxdn96';
  topology: 'unknown' | 'conventional' | 'type_c' | 'type_d';
  evidence: 'none' | 'energy' | 'candidate' | 'sync' | 'integrity_valid' | 'identity_valid';
  frequency_hz: number;
  has_frequency: boolean;
  topology_valid: boolean;
  ran: number;
  ran_valid: boolean;
  site: number;
  site_valid: boolean;
  colour_code: number;
  colour_code_valid: boolean;
  slots_seen: number; // bit0=TS1, bit1=TS2
  heard_count: number;
  talkgroup_count: number;
  subscriber_count: number;
  top_talkgroups: number[];
  top_subscribers: number[];
  last_time: string;
  role_flags: number; // bit0=ctrl, bit1=voice, bit2=data
  has_sys: boolean;
  sys_model: number; // DMR Tier III model
  net_id: number;
  site_id: number;
  voice_count: number;
  network_sites: number;
  suspected_ghost: boolean;
  group_site_hz: number[];
  group_site_role: number[];
}

export interface DigitalVoiceHeard {
  protocol: 'unknown' | 'p25_phase1' | 'p25_phase2' | 'dmr' | 'dstar' | 'ysf' | 'nxdn48' | 'nxdn96';
  evidence: 'none' | 'energy' | 'candidate' | 'sync' | 'integrity_valid' | 'identity_valid';
  origin: 'live' | 'real_iq_replay' | 'synthetic_bits' | 'demo';
  frequency_hz: number;
  source_id: number;
  destination_id: number;
  has_source: boolean;
  has_destination: boolean;
  has_time: boolean;
  ran: number;
  ran_valid: boolean;
  colour_code: number;
  timeslot: number;
  colour_code_valid: boolean;
  timeslot_valid: boolean;
  group_call: boolean;
  time_utc: string;
}

export interface DigitalVoicePreviewState {
  simulated: boolean;
  receive_only: boolean;
  branch_source: string;
  demo_mode: boolean;
  demo_scenario: 'dmr_clear' | 'dmr_protected' | 'nxdn_ran' | 'scanning' | 'disconnected';
  receiver: 'disconnected' | 'ready' | 'receiving' | 'paused' | 'unavailable' | 'error';
  protocol: 'unknown' | 'p25_phase1' | 'p25_phase2' | 'dmr' | 'dstar' | 'ysf' | 'nxdn48' | 'nxdn96';
  evidence: 'none' | 'energy' | 'candidate' | 'sync' | 'integrity_valid' | 'identity_valid';
  origin: 'live' | 'real_iq_replay' | 'synthetic_bits' | 'demo';
  audio: 'unknown' | 'clear_available' | 'encrypted' | 'unavailable';
  density: 'discovery_first' | 'analysis_first';
  frequency_hz: number;
  has_frequency: boolean;
  source_id: number;
  destination_id: number;
  has_source: boolean;
  has_destination: boolean;
  group_call: boolean;
  is_encrypted: boolean;
  encryption_known: boolean;
  colour_code: number;
  colour_code_valid: boolean;
  timeslot: number;
  timeslot_valid: boolean;
  ran: number;
  ran_valid: boolean;
  nxdn_channel: 'unknown' | 'rdch' | 'rcch' | 'rtch' | 'other';
  nxdn_channel_valid: boolean;
  nxdn_topology: 'unknown' | 'conventional' | 'type_c' | 'type_d';
  nxdn_topology_valid: boolean;
  nxdn_channel_number: number;
  nxdn_channel_number_valid: boolean;
  nxdn_cac_crc_valid: number;
  nxdn_cac_metrics_valid: boolean;
  signal_dbfs: number;
  snr_db: number;
  freq_offset_hz: number;
  sync_count: number;
  integrity_frames: number;
  fec_corrected: number;
  crc_failures: number;
  iq_drops: number;
  follow_active: boolean;
  follow_frequency_hz: number;
  discover_running: boolean;
  discover_progress_pct: number;
  discover_wideband_sps: number;
  band_mask: number;
  save_speech: boolean;
  save_iq: boolean;
  save_log: boolean;
  monitor_selected: boolean;
  voice: DigitalVoiceAudioView;
  scan: {
    phase: 'unavailable' | 'idle' | 'settling' | 'scanning' | 'holding' | 'paused' | 'failed';
    mode: 'unavailable' | 'channel_list' | 'frequency_range' | 'window_sweep';
    stage: 'unavailable' | 'ready' | 'scanning' | 'candidate' | 'sync' | 'integrity' | 'identity' | 'hold' | 'paused' | 'error';
    visited: number;
    planned: number;
    current_frequency_hz: number;
    validated_hits: number;
    passes: number;
    candidates: number;
    validated: number;
    new_this_session: number;
    plan_name: string;
    plan_option: number;
    plan_options: number;
    est_pass_seconds: number;
    saved_channels: number;
    saved_capacity: number;
  };
  scan_hits: DigitalVoiceScanHit[];
  observed_systems: DigitalVoiceObservedSystem[];
  history: DigitalVoiceHeard[];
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
  ais: AisPreviewState;
  cb: CbPreviewState;
  airband: AirbandPreviewState;
  pocsag: PocsagPreviewState;
  p25: P25PreviewState;
  digital_voice: DigitalVoicePreviewState;
  rf_lab: RfLabPreviewState;
  dead_air: DeadAirPreviewState;
  wifi_analysis: WifiAnalysisPreviewState;
  settings: SettingsPreviewState;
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
