// Isolated preview-only simulators for the remaining dedicated OrcSDR dashboards:
// CB Radio, Airband, POCSAG, P25, RF Lab, Dead Air, 2.4 GHz Wi-Fi Analysis, and Global Settings.
//
// Strictly isolated to preview/development mode (/api/preview/*). Never impersonates real hardware;
// every state object carries `simulated: true`, supports `set_demo_mode(false)` which clears all
// synthetic traffic/readings, and enforces native bounded capacities.

import {
  CB_CHANNELS_HZ,
  CB_CHANNEL_COUNT,
  CB_CLARIFIER_MAX_HZ,
  CB_CLARIFIER_MIN_HZ,
  CB_EMERGENCY_CHANNEL_INDEX,
  CB_HIGHWAY_CHANNEL_INDEX,
  CB_LOG_CAPACITY,
} from './web/src/utils/cbChannels';
import {
  AIRBAND_ACTIVITY_CAPACITY,
  AIRBAND_BANK_CAPACITY,
  AIRBAND_GUARD_HZ,
  airbandFilterBandwidthHz,
  airbandSnapFrequency,
  airbandStepFrequency,
  type AirbandSpacing,
} from './web/src/utils/airbandPolicy';
import { DV_BAND_PRESETS, dvChannelCount } from './web/src/utils/dvBandplan';
import type {
  AirbandPreviewState,
  CbPreviewState,
  DeadAirPreviewState,
  DigitalVoicePreviewState,
  P25PreviewState,
  PocsagPreviewState,
  RfLabPreviewState,
  SettingsPreviewState,
  WifiAnalysisPreviewState,
} from './web/src/types/orcsdr';

export type ExtraSimKind =
  | 'cb'
  | 'airband'
  | 'pocsag'
  | 'p25'
  | 'digital_voice'
  | 'rf_lab'
  | 'dead_air'
  | 'wifi_analysis'
  | 'settings';

export interface ExtraSimBundle {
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

const POCSAG_CANDIDATES_HZ = [
  152_180_000, 152_240_000, 152_480_000, 152_840_000, 157_740_000,
  158_700_000, 929_612_500, 929_662_500, 931_212_500, 931_937_500,
];

const GAIN_LADDER_V4 = [
  0, 9, 14, 27, 37, 77, 87, 125, 144, 157, 166, 197, 207, 229, 254,
  280, 297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496,
];

function makeInitialCb(): CbPreviewState {
  const snr = Array.from({ length: CB_CHANNEL_COUNT }, (_, i) => {
    if (i === 18) return 18.4; // Ch 19
    if (i === 5) return 14.2; // Ch 6 Super Bowl
    if (i === 37) return 11.8; // Ch 38 LSB
    if (i === 8) return 2.1; // Ch 9
    return Number((1.2 + ((i * 7) % 5) * 0.6).toFixed(1));
  });
  const active = snr.map((v) => v >= 8.0);
  const hits = Array.from({ length: CB_CHANNEL_COUNT }, (_, i) =>
    i === 18 ? 14 : i === 5 ? 9 : i === 37 ? 5 : i === 16 ? 2 : 0,
  );
  return {
    simulated: true,
    receive_only: true,
    demo_mode: true,
    demo_scenario: 'active',
    receiving: true,
    channel_index: CB_HIGHWAY_CHANNEL_INDEX,
    frequency_hz: CB_CHANNELS_HZ[CB_HIGHWAY_CHANNEL_INDEX],
    demod: 'AM',
    clarifier_hz: 0,
    squelch_db: 7,
    squelch_open: true,
    signal_dbfs: -34.2,
    noise_floor_dbfs: -52.6,
    scanner_state: 'watching',
    priority_enabled: true,
    priority_channel: CB_EMERGENCY_CHANNEL_INDEX,
    lockouts: [5],
    channel_snr_db: snr,
    channel_active: active,
    channel_hits: hits,
    log_capacity: CB_LOG_CAPACITY,
    hits: [
      { channel_index: 18, channel_number: 19, frequency_hz: CB_CHANNELS_HZ[18], start_ms: 120_400, duration_ms: 4800, peak_snr_db: 18.4 },
      { channel_index: 37, channel_number: 38, frequency_hz: CB_CHANNELS_HZ[37], start_ms: 112_100, duration_ms: 6200, peak_snr_db: 11.8 },
      { channel_index: 5, channel_number: 6, frequency_hz: CB_CHANNELS_HZ[5], start_ms: 98_500, duration_ms: 3400, peak_snr_db: 14.2 },
      { channel_index: 16, channel_number: 17, frequency_hz: CB_CHANNELS_HZ[16], start_ms: 82_000, duration_ms: 2100, peak_snr_db: 9.5 },
    ],
  };
}

function makeInitialAirband(): AirbandPreviewState {
  const bank: AirbandPreviewState['bank'] = [
    { frequency_hz: AIRBAND_GUARD_HZ, label: '121.500 EMERGENCY / GUARD', airport_ident: 'GUARD', airport_name: 'VHF Emergency Guard', service: 'emergency', distance_nm: 0, source_class: 'official', locked_out: false },
    { frequency_hz: 118_900_000, label: 'KEUG TOWER (SIM)', airport_ident: 'KEUG', airport_name: 'Mahlon Sweet Field', service: 'tower', distance_nm: 6.4, source_class: 'official', locked_out: false },
    { frequency_hz: 121_700_000, label: 'KEUG GROUND (SIM)', airport_ident: 'KEUG', airport_name: 'Mahlon Sweet Field', service: 'ground', distance_nm: 6.4, source_class: 'official', locked_out: false },
    { frequency_hz: 128_250_000, label: 'KEUG ATIS (SIM)', airport_ident: 'KEUG', airport_name: 'Mahlon Sweet Field', service: 'atis', distance_nm: 6.4, source_class: 'official', locked_out: false },
    { frequency_hz: 119_600_000, label: 'CASCADE APPROACH (SIM)', airport_ident: 'KEUG', airport_name: 'Cascade TRACON', service: 'approach', distance_nm: 11.2, source_class: 'official', locked_out: false },
    { frequency_hz: 122_800_000, label: '77S UNICOM / CTAF (SIM)', airport_ident: '77S', airport_name: 'Hobby Field', service: 'ctaf', distance_nm: 16.8, source_class: 'official', locked_out: false },
    { frequency_hz: 124_200_000, label: 'SEATTLE CENTER (SIM)', airport_ident: 'ZSE', airport_name: 'Seattle ARTCC', service: 'center', distance_nm: 38.0, source_class: 'official', locked_out: false },
  ];
  return {
    simulated: true,
    receive_only: true,
    demo_mode: true,
    demo_scenario: 'active',
    receiving: true,
    frequency_hz: 118_900_000,
    spacing: '25khz',
    filter_bandwidth_hz: 10000,
    scan_source: 'airport_bank',
    scan_state: 'receiving',
    priority_guard: true,
    squelch_db: 8,
    squelch_open: true,
    signal_dbfs: -31.5,
    noise_floor_dbfs: -54.0,
    location_configured: true,
    radius_nm: 50,
    catalog_status: 'ok',
    bank_capacity: AIRBAND_BANK_CAPACITY,
    activity_capacity: AIRBAND_ACTIVITY_CAPACITY,
    bank,
    activity: [
      { frequency_hz: 118_900_000, label: 'KEUG TOWER (SIM)', start_ms: 145_200, duration_ms: 4200, peak_snr_db: 22.5 },
      { frequency_hz: 119_600_000, label: 'CASCADE APPROACH (SIM)', start_ms: 131_800, duration_ms: 5100, peak_snr_db: 17.8 },
      { frequency_hz: 128_250_000, label: 'KEUG ATIS (SIM)', start_ms: 110_400, duration_ms: 8900, peak_snr_db: 24.1 },
    ],
  };
}

function makeInitialPocsag(): PocsagPreviewState {
  const softSymbols = Array.from({ length: 64 }, (_, i) => {
    const sign = i % 2 === 0 ? 1 : -1;
    return Number((sign * (0.72 + ((i * 13) % 10) * 0.025)).toFixed(2));
  });
  const fecHistory = Array.from({ length: 64 }, (_, i) => (i % 19 === 0 ? 1 : 0));
  return {
    simulated: true,
    receive_only: true,
    demo_mode: true,
    demo_scenario: 'active',
    receiving: true,
    frequency_hz: 152_480_000,
    baud_override: 0,
    polarity_override: 0,
    scanning: false,
    scan_index: 0,
    scan_count: POCSAG_CANDIDATES_HZ.length,
    scan_frequency_hz: 152_480_000,
    candidate_frequencies_hz: [...POCSAG_CANDIDATES_HZ],
    stats: {
      lock: 'locked',
      detected_baud: 1200,
      inverted: false,
      fsk_deviation_hz: 4480,
      frequency_offset_hz: -145,
      codewords_total: 412,
      codewords_valid: 394,
      codewords_corrected: 16,
      corrected_bit_count: 19,
      codewords_uncorrectable: 2,
      parity_failures: 2,
      batches_synced: 26,
      sync_losses: 1,
      messages_decoded: 6,
      messages_alpha: 4,
      messages_numeric: 1,
      messages_tone_only: 1,
      messages_truncated: 0,
      soft_symbols: softSymbols,
      fec_history: fecHistory,
    },
    message_capacity: 12,
    identity_capacity: 12,
    messages: [
      { id: 6, timestamp_ms: 185_200, capcode: 1234567, function: 3, type: 'alpha', baud: 1200, inverted: false, truncated: false, corrected_bits: 0, uncorrectable_words: 0, text: '[SIM] PUMP STATION 4 PRESSURE NORMAL 62 PSI' },
      { id: 5, timestamp_ms: 171_000, capcode: 2048112, function: 3, type: 'alpha', baud: 1200, inverted: false, truncated: false, corrected_bits: 1, uncorrectable_words: 0, text: '[SIM] WEATHER TEST ADVISORY ZONE 12 CLEAR' },
      { id: 4, timestamp_ms: 154_800, capcode: 901244, function: 0, type: 'numeric', baud: 1200, inverted: false, truncated: false, corrected_bits: 0, uncorrectable_words: 0, text: '555-0192' },
      { id: 3, timestamp_ms: 141_200, capcode: 1234567, function: 3, type: 'alpha', baud: 1200, inverted: false, truncated: false, corrected_bits: 0, uncorrectable_words: 0, text: '[SIM] GENERATOR SELF-TEST COMPLETE OK' },
      { id: 2, timestamp_ms: 122_500, capcode: 411008, function: 1, type: 'tone_only', baud: 512, inverted: false, truncated: false, corrected_bits: 0, uncorrectable_words: 0, text: '' },
      { id: 1, timestamp_ms: 98_000, capcode: 1876543, function: 3, type: 'alpha', baud: 2400, inverted: true, truncated: false, corrected_bits: 2, uncorrectable_words: 0, text: '[SIM] TOWER BEACON TELEMETRY CHECK 2400 INV' },
    ],
    identities: [
      { capcode: 1234567, alias: 'UTILITY SCADA (SIM)', group: 'INFRA', watched: true, muted: false, hit_count: 2, last_seen_ms: 185_200 },
      { capcode: 2048112, alias: 'WX ALERT (SIM)', group: 'WEATHER', watched: true, muted: false, hit_count: 1, last_seen_ms: 171_000 },
      { capcode: 901244, alias: 'NUMERIC TEST', group: 'TEST', watched: false, muted: false, hit_count: 1, last_seen_ms: 154_800 },
      { capcode: 411008, alias: 'TONE GROUP A', group: 'OPS', watched: false, muted: false, hit_count: 1, last_seen_ms: 122_500 },
      { capcode: 1876543, alias: 'SITE BEACON', group: 'SITE', watched: false, muted: true, hit_count: 1, last_seen_ms: 98_000 },
    ],
  };
}

function makeInitialP25(): P25PreviewState {
  const currentGrant = {
    valid: true,
    encrypted: false,
    emergency: false,
    tdma: false,
    slot: 0,
    talkgroup: 1001,
    talkgroup_alias: 'DISPATCH NORTH (SIM)',
    source_id: 410221,
    frequency_hz: 771_431_250,
    seen_ms: 210_400,
  };
  return {
    simulated: true,
    receive_only: true,
    demo_mode: true,
    demo_scenario: 'phase1_clear',
    running: true,
    driver_ready: true,
    frequency_hz: 770_906_250,
    span_hz: 960_000,
    effective_sps: 960_000,
    target_sps: 960_000,
    relative_dbfs: -24.6,
    modulation_configured: 'auto',
    modulation_selected: 'c4fm',
    frame_sync: true,
    identity_valid: true,
    system_name: 'REGIONAL P25 SIM',
    nac: 0x293,
    wacn: 0xbee00,
    system_id: 0x3a1,
    rfss: 1,
    site: 12,
    auto_follow: true,
    encryption_skip: true,
    hold: false,
    hold_talkgroup: 0,
    following_voice: true,
    voice_encrypted: false,
    voice_algorithm_id: 0x80, // Clear
    voice_key_id: 0,
    imbe_frames: 482,
    imbe_errors: 3,
    phase2_acquisition: false,
    phase2_grants: 2,
    phase2_sync_words: 0,
    phase2_voice_bursts: 0,
    phase2_control_bursts: 0,
    tsbk_good: 1842,
    tsbk_failed: 14,
    nid_good: 1920,
    nid_failed: 6,
    estimated_ber_percent: 0.42,
    lock_quality_percent: 96.8,
    afc_offset_hz: 85,
    usb_overruns: 0,
    consumer_drops: 0,
    audio_underruns: 0,
    dsp_percent: 31,
    control_channels_hz: [770_906_250, 771_431_250, 772_181_250, 853_787_500],
    candidate_index: 0,
    talkgroups: [
      { id: 1001, alias: 'DISPATCH NORTH (SIM)', muted: false },
      { id: 1002, alias: 'FIRE OPS 1 (SIM)', muted: false },
      { id: 1015, alias: 'PUBLIC WORKS (SIM)', muted: false },
      { id: 2040, alias: 'ENCRYPTED TAC (SIM)', muted: false },
      { id: 3008, alias: 'PHASE II TDMA TEST (SIM)', muted: false },
    ],
    profiles: [
      { id: 'regional_sim', name: 'REGIONAL P25 SIM' },
      { id: 'metro_700', name: 'METRO 700 SIMULCAST (SIM)' },
    ],
    active_profile_id: 'regional_sim',
    current_grant: currentGrant,
    recent_grants: [
      currentGrant,
      { valid: true, encrypted: false, emergency: false, tdma: false, slot: 0, talkgroup: 1002, talkgroup_alias: 'FIRE OPS 1 (SIM)', source_id: 410518, frequency_hz: 772_181_250, seen_ms: 198_100 },
      { valid: true, encrypted: true, emergency: false, tdma: false, slot: 0, talkgroup: 2040, talkgroup_alias: 'ENCRYPTED TAC (SIM)', source_id: 410902, frequency_hz: 772_681_250, seen_ms: 184_000 },
      { valid: true, encrypted: false, emergency: false, tdma: true, slot: 1, talkgroup: 3008, talkgroup_alias: 'PHASE II TDMA TEST (SIM)', source_id: 412004, frequency_hz: 773_056_250, seen_ms: 162_500 },
    ],
  };
}

function makeInitialRfLab(): RfLabPreviewState {
  return {
    simulated: true,
    receive_only: true,
    demo_mode: true,
    demo_scenario: 'nominal',
    source_available: true,
    frequency_hz: 146_520_000,
    sample_rate_sps: 960_000,
    effective_sps: 959_980,
    ppm: 0,
    gain_mode: 'manual',
    gain_tenth_db: 280,
    gain_ladder_tenth_db: [...GAIN_LADDER_V4],
    rtl_agc: false,
    bias_tee: false,
    tuner_bandwidth_requested_hz: 0,
    tuner_bandwidth_applied_hz: 0,
    tuner_bandwidths_hz: [0, 300_000, 600_000, 1_000_000, 1_500_000, 2_000_000],
    usb_overruns: 0,
    consumer_drops: 0,
    sd_writable: true,
    driver_version: 'esp-rtl-sdr 0.9.4 (SIM)',
    device: 'RTL-SDR Blog V4 (Simulated Preview)',
    health: 'STREAMING OK',
    peak_dbfs: -21.4,
    noise_floor_dbfs: -68.2,
    channel_power_dbfs: -26.8,
    obw_hz: 14_200,
    marker_a_hz: 146_520_000,
    marker_b_hz: 146_545_000,
    records: [
      { id: 2, timestamp_utc: Math.floor(Date.now() / 1000) - 180, frequency_hz: 146_520_000, sample_rate_sps: 960_000, peak_dbfs: -21.4, noise_floor_dbfs: -68.2, obw_hz: 14_200, note: '2m Calling Check (SIM)' },
      { id: 1, timestamp_utc: Math.floor(Date.now() / 1000) - 420, frequency_hz: 162_400_000, sample_rate_sps: 960_000, peak_dbfs: -18.9, noise_floor_dbfs: -66.5, obw_hz: 15_800, note: 'WX1 Carrier Bench (SIM)' },
    ],
  };
}

function makeInitialDeadAir(): DeadAirPreviewState {
  const nowSec = Math.floor(Date.now() / 1000);
  const hist: Array<number | null> = Array.from({ length: 96 }, (_, i) => {
    if (i === 42 || i === 43) return null; // Explicit gap (retune)
    if (i === 71) return -38.4; // RF rise event
    return Number((-58.5 + Math.sin(i * 0.25) * 1.4).toFixed(1));
  });
  return {
    simulated: true,
    receive_only: true,
    demo_mode: true,
    demo_scenario: 'monitoring',
    receiver_ready: true,
    receiver_settled: true,
    recording: true,
    sweeping: false,
    sweep_preset: 0,
    sweep_dwell_ms: 350,
    sweep_hops: 12,
    audio_available: true,
    frequency_hz: 146_520_000,
    sample_rate_sps: 960_000,
    demod: 'NFM',
    sensitivity: 'standard',
    session_elapsed_s: 342,
    environment_sensor_attached: true,
    rf_level_dbfs: { value: -57.8, baseline: -58.6, age_ms: 120, present: true, valid: true, baseline_valid: true, status: 'current' },
    audio_level_dbfs: { value: -44.2, baseline: -46.1, age_ms: 120, present: true, valid: true, baseline_valid: true, status: 'current' },
    temperature_c: { value: 21.4, baseline: 21.3, age_ms: 650, present: true, valid: true, baseline_valid: true, status: 'current' },
    humidity_rh: { value: 46.8, baseline: 46.5, age_ms: 650, present: true, valid: true, baseline_valid: true, status: 'current' },
    pressure_hpa: { value: 1014.2, baseline: 1014.1, age_ms: 650, present: true, valid: true, baseline_valid: true, status: 'current' },
    motion_g: { value: 1.00, baseline: 1.00, age_ms: 180, present: true, valid: true, baseline_valid: true, status: 'current' },
    rf_history_dbfs: hist,
    audio_envelope: Array.from({ length: 48 }, (_, i) => Number((0.18 + Math.abs(Math.sin(i * 0.35)) * 0.24).toFixed(2))),
    recorder_state: 'active',
    recorder_saved: 4,
    recorder_dropped: 0,
    clips_enabled: true,
    clips: [
      { name: 'DA_0004_146520.wav', sha16: 'a94f3c1e72b8015d', duration_ds: 120, truncated: false, demod: 'NFM', frequency_hz: 146_520_000, speaker_on: true, mic: false, event_seqs: [4] },
      { name: 'DA_0002_146520.wav', sha16: '4b19e82c0f6a9312', duration_ds: 85, truncated: false, demod: 'NFM', frequency_hz: 146_520_000, speaker_on: true, mic: false, event_seqs: [2] },
    ],
    event_capacity: 48,
    events: [
      { sequence: 4, monotonic_ms: 318_000, unix_time: nowSec - 24, frequency_hz: 146_520_000, source: 'rf', kind: 'rf_rise', value: -38.4, reference: -58.6, threshold: 8.0, sensitivity: 'standard' },
      { sequence: 3, monotonic_ms: 274_500, unix_time: nowSec - 68, frequency_hz: 146_520_000, source: 'manual', kind: 'manual_marker', value: -58.1, reference: -58.6, threshold: 0, sensitivity: 'standard' },
      { sequence: 2, monotonic_ms: 210_000, unix_time: nowSec - 132, frequency_hz: 146_520_000, source: 'audio', kind: 'audio_burst', value: -22.5, reference: -46.1, threshold: 12.0, sensitivity: 'standard' },
      { sequence: 1, monotonic_ms: 140_000, unix_time: nowSec - 202, frequency_hz: 146_520_000, source: 'environment', kind: 'temperature_change', value: 21.8, reference: 21.3, threshold: 0.4, sensitivity: 'standard' },
    ],
    veil_enabled: false,
    veil_alphabet: 'latin',
    veil_intention: 'BASELINE',
  };
}

function makeInitialWifiAnalysis(): WifiAnalysisPreviewState {
  // Important: defaults to idle (no auto-scan on open), respecting ESP32-C6 coexistence!
  return {
    simulated: true,
    receive_only: true,
    demo_mode: true,
    demo_scenario: 'scanned',
    ready: true,
    scanning: false,
    scan_complete: true,
    scan_age_seconds: 18,
    scan_duration_ms: 1420,
    message: 'Simulated 2.4 GHz ESP32-C6 survey ready',
    total_access_point_count: 8,
    capacity: 16,
    csi_available: false,
    access_points: [
      { ssid: 'OrcLab-24G (SIM)', bssid: 'C0:49:EF:11:22:01', rssi: -46, channel: 1, secondary_channel_offset: 0, security: 'WPA2/WPA3', phy: '11n/ax', secure: true },
      { ssid: 'BenchNet-IoT (SIM)', bssid: 'A4:CF:12:44:98:10', rssi: -58, channel: 6, secondary_channel_offset: 0, security: 'WPA2-PSK', phy: '11n', secure: true },
      { ssid: 'Neighbor-Mesh (SIM)', bssid: 'DC:A6:32:77:14:22', rssi: -64, channel: 6, secondary_channel_offset: 1, security: 'WPA2-PSK', phy: '11n/ax', secure: true },
      { ssid: 'Guest-Open (SIM)', bssid: 'B8:27:EB:09:41:88', rssi: -71, channel: 11, secondary_channel_offset: 0, security: 'OPEN', phy: '11g/n', secure: false },
      { ssid: 'Studio-AP (SIM)', bssid: 'F0:9F:C2:33:12:AA', rssi: -62, channel: 11, secondary_channel_offset: 0, security: 'WPA3-SAE', phy: '11ax', secure: true },
      { ssid: 'WeatherBridge (SIM)', bssid: '30:AE:A4:66:01:4F', rssi: -77, channel: 1, secondary_channel_offset: 0, security: 'WPA2-PSK', phy: '11b/g/n', secure: true },
      { ssid: '(hidden SSID)', bssid: '7C:DF:A1:80:04:9C', rssi: -81, channel: 3, secondary_channel_offset: 0, security: 'WPA2-PSK', phy: '11n', secure: true },
      { ssid: 'GarageCam (SIM)', bssid: '84:CC:A8:19:55:B0', rssi: -85, channel: 9, secondary_channel_offset: 0, security: 'WPA2-PSK', phy: '11n', secure: true },
    ],
  };
}

function makeInitialSettings(): SettingsPreviewState {
  return {
    simulated: true,
    device_profile: 'tab5_display',
    wifi_power_enabled: true,
    wifi_start_at_boot: true,
    wifi_external_antenna: false,
    wifi_connected: true,
    wifi_ssid: 'OrcLab-24G (SIM)',
    wifi_ip: '192.168.4.1',
    wifi_rssi: -48,
    wifi_hosted_host_version: '2.1.4 (SIM)',
    wifi_hosted_c6_version: '2.1.4 (SIM)',
    location_configured: true,
    latitude: 44.0521,
    longitude: -123.0868,
    location_label: 'Eugene, OR (Simulated Preview)',
    radar_range_nm: 50,
    map_pack: '/orcsdr/maps/us_west_preview.omap (SIM)',
    brightness: 180,
    rotation: 3,
    screen_timeout_sec: 0,
    volume: 128,
    sound_default: true,
    auto_start_reception: true,
    graphics_default: true,
    rtl_usb_safe_mode: false,
    default_band: 'fm',
    receiver_source: 1,
    remote_server: '192.168.1.50:1234',
    remote_status: 'IDLE',
    rt_rate_cap: 0,
    rt_ppm: 0,
    rt_direct: 0,
    rt_offset_on: false,
    rt_wifi_keep: true,
    sd_ready: true,
    sd_total_bytes: 31_914_983_424,
    sd_free_bytes: 24_180_224_000,
    web_console_enabled: true,
    web_console_listening: true,
    web_console_url: 'http://orcsdr.local',
    battery_level: 84,
    battery_mv: 4045,
    vbus_mv: 5080,
    charging_state: 'CHARGING',
    build_identity: 'OrcSDR Preview Sim (web-dev)',
    uptime_seconds: 1248,
    rtc_valid: true,
    rtc_utc: new Date().toISOString().replace('T', ' ').slice(0, 19),
    utc_offset_minutes: -480,
    ntp_state: 'done',
    catalog_packs: [
      { id: 'faa_aircraft', title: 'FAA Aircraft Registry', version: '2026.10', status: 'Installed (SIM)', installed: true, update_available: false },
      { id: 'aviation_idx', title: 'Airband Aviation Catalog', version: '2026.10', status: 'Installed (SIM)', installed: true, update_available: false },
      { id: 'sw_schedule', title: 'HF Shortwave Schedules', version: '2026.B', status: 'Update Avail (SIM)', installed: true, update_available: true },
      { id: 'world_coast', title: 'Offline World Coastlines', version: '1.0', status: 'Built-in', installed: true, update_available: false },
    ],
  };
}

function makeInitialDigitalVoice(): DigitalVoicePreviewState {
  // Uses exact reference frequencies documented in feature/dmr-digital-voice-foundation
  // (dv_bandplan.hpp: 451.9125, 152.1575, 152.345; agents/dmr-tier3-trunk-follow: 152.6825 MHz)
  const activePlan = DV_BAND_PRESETS[4]; // UHF BUSINESS 450-470
  return {
    simulated: true,
    receive_only: true,
    branch_source: 'feature/dmr-digital-voice-foundation (e4b634e8)',
    demo_mode: true,
    demo_scenario: 'dmr_clear',
    receiver: 'receiving',
    protocol: 'dmr',
    evidence: 'identity_valid',
    origin: 'demo',
    audio: 'clear_available',
    density: 'discovery_first',
    frequency_hz: 451_912_500,
    has_frequency: true,
    source_id: 3141022,
    destination_id: 9100,
    has_source: true,
    has_destination: true,
    group_call: true,
    is_encrypted: false,
    encryption_known: true,
    colour_code: 1,
    colour_code_valid: true,
    timeslot: 1,
    timeslot_valid: true,
    ran: 0,
    ran_valid: false,
    nxdn_channel: 'unknown',
    nxdn_channel_valid: false,
    nxdn_topology: 'unknown',
    nxdn_topology_valid: false,
    nxdn_channel_number: 0,
    nxdn_channel_number_valid: false,
    nxdn_cac_crc_valid: 0,
    nxdn_cac_metrics_valid: false,
    signal_dbfs: -26.4,
    snr_db: 19.2,
    freq_offset_hz: 65,
    sync_count: 342,
    integrity_frames: 298,
    fec_corrected: 14,
    crc_failures: 3,
    iq_drops: 0,
    follow_active: false,
    follow_frequency_hz: 0,
    discover_running: false,
    discover_progress_pct: 100,
    discover_wideband_sps: 2_560_000,
    band_mask: (1 << 1) | (1 << 3) | (1 << 4), // VHF BUS, 70CM, UHF BUS
    save_speech: false,
    save_iq: false,
    save_log: true,
    monitor_selected: true,
    voice: {
      available: true,
      phase: 'decoding',
      listen: 'automatic',
      active_slot: 1,
      level: 5,
      privacy_ts1: 1, // clear
      privacy_ts2: 0, // unknown
      speech_frames: 214,
      silence_frames: 18,
      error_frames: 2,
      concealed_frames: 1,
      underruns: 0,
      buffered_ms: 80,
      latency_ms: 110,
      source_id: 3141022,
      destination_id: 9100,
      group_call: true,
    },
    scan: {
      phase: 'holding',
      mode: 'frequency_range',
      stage: 'identity',
      visited: 412,
      planned: dvChannelCount(activePlan),
      current_frequency_hz: 451_912_500,
      validated_hits: 4,
      passes: 2,
      candidates: 7,
      validated: 4,
      new_this_session: 2,
      plan_name: activePlan.name,
      plan_option: 4,
      plan_options: DV_BAND_PRESETS.length,
      est_pass_seconds: 96,
      saved_channels: 6,
      saved_capacity: 32,
    },
    scan_hits: [
      {
        protocol: 'dmr',
        evidence: 'identity_valid',
        frequency_hz: 451_912_500,
        has_frequency: true,
        ran: 0,
        ran_valid: false,
        colour_code: 1,
        colour_code_valid: true,
        timeslot: 1,
        timeslot_valid: true,
        source_id: 3141022,
        destination_id: 9100,
        has_source: true,
        has_destination: true,
        group_call: true,
        nxdn_channel: 'unknown',
        nxdn_channel_valid: false,
        seen_count: 18,
        first_time: '23:14:02',
        last_time: '23:38:41',
        is_new: false,
        saved: true,
      },
      {
        protocol: 'dmr',
        evidence: 'integrity_valid',
        frequency_hz: 152_682_500,
        has_frequency: true,
        ran: 0,
        ran_valid: false,
        colour_code: 3,
        colour_code_valid: true,
        timeslot: 2,
        timeslot_valid: true,
        source_id: 0,
        destination_id: 0,
        has_source: false,
        has_destination: false,
        group_call: true,
        nxdn_channel: 'unknown',
        nxdn_channel_valid: false,
        seen_count: 11,
        first_time: '23:19:15',
        last_time: '23:37:12',
        is_new: true,
        saved: false,
      },
      {
        protocol: 'nxdn48',
        evidence: 'integrity_valid',
        frequency_hz: 152_157_500,
        has_frequency: true,
        ran: 12,
        ran_valid: true,
        colour_code: 0,
        colour_code_valid: false,
        timeslot: 0,
        timeslot_valid: false,
        source_id: 0,
        destination_id: 0,
        has_source: false,
        has_destination: false,
        group_call: false,
        nxdn_channel: 'rcch',
        nxdn_channel_valid: true,
        seen_count: 7,
        first_time: '23:22:08',
        last_time: '23:35:04',
        is_new: true,
        saved: false,
      },
      {
        protocol: 'dmr',
        evidence: 'sync',
        frequency_hz: 464_550_000,
        has_frequency: true,
        ran: 0,
        ran_valid: false,
        colour_code: 7,
        colour_code_valid: true,
        timeslot: 1,
        timeslot_valid: true,
        source_id: 0,
        destination_id: 0,
        has_source: false,
        has_destination: false,
        group_call: false,
        nxdn_channel: 'unknown',
        nxdn_channel_valid: false,
        seen_count: 3,
        first_time: '23:28:40',
        last_time: '23:31:19',
        is_new: false,
        saved: false,
      },
    ],
    observed_systems: [
      {
        protocol: 'dmr',
        topology: 'unknown',
        evidence: 'identity_valid',
        frequency_hz: 451_912_500,
        has_frequency: true,
        topology_valid: false,
        ran: 0,
        ran_valid: false,
        site: 4,
        site_valid: true,
        colour_code: 1,
        colour_code_valid: true,
        slots_seen: 3, // TS1 + TS2
        heard_count: 24,
        talkgroup_count: 4,
        subscriber_count: 9,
        top_talkgroups: [9100, 9102, 9205],
        top_subscribers: [3141022, 3141088, 3141104],
        last_time: '23:38:41',
        role_flags: 3, // CTRL + VOICE
        has_sys: true,
        sys_model: 2, // Tier III Small/Large
        net_id: 412,
        site_id: 4,
        voice_count: 16,
        network_sites: 2,
        suspected_ghost: false,
        group_site_hz: [451_912_500, 452_412_500],
        group_site_role: [1, 2],
      },
      {
        protocol: 'dmr',
        topology: 'unknown',
        evidence: 'integrity_valid',
        frequency_hz: 152_682_500,
        has_frequency: true,
        topology_valid: false,
        ran: 0,
        ran_valid: false,
        site: 1,
        site_valid: true,
        colour_code: 3,
        colour_code_valid: true,
        slots_seen: 2, // TS2
        heard_count: 11,
        talkgroup_count: 2,
        subscriber_count: 3,
        top_talkgroups: [4010, 4012],
        top_subscribers: [108411, 108420],
        last_time: '23:37:12',
        role_flags: 3,
        has_sys: true,
        sys_model: 1,
        net_id: 108,
        site_id: 1,
        voice_count: 6,
        network_sites: 1,
        suspected_ghost: false,
        group_site_hz: [152_682_500],
        group_site_role: [3],
      },
      {
        protocol: 'nxdn48',
        topology: 'type_c',
        evidence: 'integrity_valid',
        frequency_hz: 152_157_500,
        has_frequency: true,
        topology_valid: true,
        ran: 12,
        ran_valid: true,
        site: 2,
        site_valid: true,
        colour_code: 0,
        colour_code_valid: false,
        slots_seen: 0,
        heard_count: 7,
        talkgroup_count: 0,
        subscriber_count: 0,
        top_talkgroups: [],
        top_subscribers: [],
        last_time: '23:35:04',
        role_flags: 1, // CTRL
        has_sys: false,
        sys_model: 0,
        net_id: 0,
        site_id: 2,
        voice_count: 0,
        network_sites: 1,
        suspected_ghost: false,
        group_site_hz: [152_157_500],
        group_site_role: [1],
      },
      {
        protocol: 'dmr',
        topology: 'unknown',
        evidence: 'sync',
        frequency_hz: 464_550_000,
        has_frequency: true,
        topology_valid: false,
        ran: 0,
        ran_valid: false,
        site: 0,
        site_valid: false,
        colour_code: 7,
        colour_code_valid: true,
        slots_seen: 1,
        heard_count: 3,
        talkgroup_count: 0,
        subscriber_count: 0,
        top_talkgroups: [],
        top_subscribers: [],
        last_time: '23:31:19',
        role_flags: 2,
        has_sys: false,
        sys_model: 0,
        net_id: 0,
        site_id: 0,
        voice_count: 0,
        network_sites: 1,
        suspected_ghost: true,
        group_site_hz: [464_550_000],
        group_site_role: [2],
      },
    ],
    history: [
      { protocol: 'dmr', evidence: 'identity_valid', origin: 'demo', frequency_hz: 451_912_500, source_id: 3141022, destination_id: 9100, has_source: true, has_destination: true, has_time: true, ran: 0, ran_valid: false, colour_code: 1, timeslot: 1, colour_code_valid: true, timeslot_valid: true, group_call: true, time_utc: '23:38:41' },
      { protocol: 'dmr', evidence: 'identity_valid', origin: 'demo', frequency_hz: 451_912_500, source_id: 3141088, destination_id: 9100, has_source: true, has_destination: true, has_time: true, ran: 0, ran_valid: false, colour_code: 1, timeslot: 1, colour_code_valid: true, timeslot_valid: true, group_call: true, time_utc: '23:37:52' },
      { protocol: 'dmr', evidence: 'identity_valid', origin: 'demo', frequency_hz: 152_682_500, source_id: 108411, destination_id: 4010, has_source: true, has_destination: true, has_time: true, ran: 0, ran_valid: false, colour_code: 3, timeslot: 2, colour_code_valid: true, timeslot_valid: true, group_call: true, time_utc: '23:37:12' },
      { protocol: 'dmr', evidence: 'identity_valid', origin: 'demo', frequency_hz: 451_912_500, source_id: 3141104, destination_id: 9102, has_source: true, has_destination: true, has_time: true, ran: 0, ran_valid: false, colour_code: 1, timeslot: 2, colour_code_valid: true, timeslot_valid: true, group_call: false, time_utc: '23:35:49' },
      { protocol: 'nxdn48', evidence: 'integrity_valid', origin: 'demo', frequency_hz: 152_157_500, source_id: 0, destination_id: 0, has_source: false, has_destination: false, has_time: true, ran: 12, ran_valid: true, colour_code: 0, timeslot: 0, colour_code_valid: false, timeslot_valid: false, group_call: false, time_utc: '23:35:04' },
      { protocol: 'dmr', evidence: 'sync', origin: 'demo', frequency_hz: 464_550_000, source_id: 0, destination_id: 0, has_source: false, has_destination: false, has_time: false, ran: 0, ran_valid: false, colour_code: 7, timeslot: 1, colour_code_valid: true, timeslot_valid: true, group_call: false, time_utc: '' },
    ],
  };
}

export class ExtraSimManager {
  state: ExtraSimBundle;
  private nextPocsagId = 7;
  private nextRfLabRecordId = 3;
  private nextDeadAirSeq = 5;

  constructor() {
    this.state = {
      cb: makeInitialCb(),
      airband: makeInitialAirband(),
      pocsag: makeInitialPocsag(),
      p25: makeInitialP25(),
      digital_voice: makeInitialDigitalVoice(),
      rf_lab: makeInitialRfLab(),
      dead_air: makeInitialDeadAir(),
      wifi_analysis: makeInitialWifiAnalysis(),
      settings: makeInitialSettings(),
    };
  }

  tick(): void {
    // Gentle deterministic motion when demo_mode is active
    if (this.state.dead_air.demo_mode && this.state.dead_air.receiver_ready) {
      this.state.dead_air.session_elapsed_s += 1;
      const jitter = Math.sin(this.state.dead_air.session_elapsed_s * 0.4) * 0.9;
      this.state.dead_air.rf_level_dbfs.value = Number((-58.2 + jitter).toFixed(1));
      this.state.dead_air.rf_history_dbfs = [
        ...this.state.dead_air.rf_history_dbfs.slice(-95),
        this.state.dead_air.rf_level_dbfs.value,
      ];
    }
    if (this.state.digital_voice.demo_mode && this.state.digital_voice.receiver === 'receiving') {
      const dv = this.state.digital_voice;
      if (dv.voice.phase === 'decoding') {
        dv.voice.speech_frames += 4;
        dv.voice.level = 3 + ((dv.voice.speech_frames / 4) % 5);
      }
      if (dv.discover_running) {
        dv.discover_progress_pct = Math.min(100, dv.discover_progress_pct + 12);
        if (dv.discover_progress_pct >= 100) dv.discover_running = false;
      }
      if (dv.scan.phase === 'scanning') {
        dv.scan.visited = (dv.scan.visited + 15) % Math.max(1, dv.scan.planned);
      }
    }
    if (this.state.wifi_analysis.demo_mode && this.state.wifi_analysis.scan_complete) {
      this.state.wifi_analysis.scan_age_seconds += 1;
    }
    this.state.settings.uptime_seconds += 1;
    this.state.settings.rtc_utc = new Date().toISOString().replace('T', ' ').slice(0, 19);
  }

  handleAction(kind: ExtraSimKind, body: Record<string, unknown>): { ok: boolean; error?: string } {
    const action = typeof body.action === 'string' ? body.action : '';
    const value = body.value;
    switch (kind) {
      case 'cb':
        return this.handleCb(action, value);
      case 'airband':
        return this.handleAirband(action, value);
      case 'pocsag':
        return this.handlePocsag(action, value);
      case 'p25':
        return this.handleP25(action, value);
      case 'digital_voice':
        return this.handleDigitalVoice(action, value);
      case 'rf_lab':
        return this.handleRfLab(action, value);
      case 'dead_air':
        return this.handleDeadAir(action, value);
      case 'wifi_analysis':
        return this.handleWifi(action, value);
      case 'settings':
        return this.handleSettings(action, value, body);
      default:
        return { ok: false, error: 'unknown simulator' };
    }
  }

  private handleCb(action: string, value: unknown): { ok: boolean; error?: string } {
    const s = this.state.cb;
    if (action === 'set_demo_mode') {
      const enabled = Boolean(value);
      if (!enabled) {
        s.demo_mode = false;
        s.demo_scenario = 'disconnected';
        s.receiving = false;
        s.scanner_state = 'off';
        s.squelch_open = false;
        s.hits = [];
        s.channel_active = Array(CB_CHANNEL_COUNT).fill(false);
        s.channel_snr_db = Array(CB_CHANNEL_COUNT).fill(0);
      } else {
        this.state.cb = makeInitialCb();
      }
      return { ok: true };
    }
    if (action === 'set_scenario') {
      if (value === 'active') this.state.cb = makeInitialCb();
      else if (value === 'quiet') {
        const next = makeInitialCb();
        next.demo_scenario = 'quiet';
        next.squelch_open = false;
        next.signal_dbfs = -53.8;
        next.channel_active = Array(CB_CHANNEL_COUNT).fill(false);
        next.channel_snr_db = Array(CB_CHANNEL_COUNT).fill(1.2);
        next.hits = [];
        this.state.cb = next;
      } else if (value === 'busy') {
        const next = makeInitialCb();
        next.demo_scenario = 'busy';
        next.channel_snr_db = next.channel_snr_db.map((v, i) => (i % 4 === 0 ? 15.5 : v));
        next.channel_active = next.channel_snr_db.map((v) => v >= next.squelch_db);
        this.state.cb = next;
      } else if (value === 'disconnected') {
        return this.handleCb('set_demo_mode', false);
      }
      return { ok: true };
    }
    if (action === 'select_channel' && typeof value === 'number') {
      const idx = Math.max(0, Math.min(CB_CHANNEL_COUNT - 1, Math.trunc(value)));
      s.channel_index = idx;
      s.frequency_hz = CB_CHANNELS_HZ[idx];
      s.signal_dbfs = Number((s.noise_floor_dbfs + (s.channel_snr_db[idx] ?? 0)).toFixed(1));
      s.squelch_open = (s.channel_snr_db[idx] ?? 0) >= s.squelch_db;
      return { ok: true };
    }
    if (action === 'set_demod' && (value === 'AM' || value === 'USB' || value === 'LSB')) {
      s.demod = value;
      return { ok: true };
    }
    if (action === 'set_clarifier' && typeof value === 'number') {
      s.clarifier_hz = Math.max(CB_CLARIFIER_MIN_HZ, Math.min(CB_CLARIFIER_MAX_HZ, Math.trunc(value)));
      return { ok: true };
    }
    if (action === 'set_squelch' && typeof value === 'number') {
      s.squelch_db = Math.max(0, Math.min(30, Math.trunc(value)));
      s.squelch_open = (s.channel_snr_db[s.channel_index] ?? 0) >= s.squelch_db;
      return { ok: true };
    }
    if (action === 'toggle_scan') {
      s.scanner_state = s.scanner_state === 'off' ? 'watching' : 'off';
      return { ok: true };
    }
    if (action === 'hold_scan') {
      s.scanner_state = s.scanner_state === 'held' ? 'watching' : 'held';
      return { ok: true };
    }
    if (action === 'toggle_priority') {
      s.priority_enabled = !s.priority_enabled;
      return { ok: true };
    }
    if (action === 'toggle_lockout' && typeof value === 'number') {
      const idx = Math.max(0, Math.min(CB_CHANNEL_COUNT - 1, Math.trunc(value)));
      if (s.lockouts.includes(idx)) s.lockouts = s.lockouts.filter((x) => x !== idx);
      else s.lockouts = [...s.lockouts, idx].sort((a, b) => a - b);
      return { ok: true };
    }
    if (action === 'clear_log') {
      s.hits = [];
      s.channel_hits = Array(CB_CHANNEL_COUNT).fill(0);
      return { ok: true };
    }
    if (action === 'reset_defaults') {
      this.state.cb = makeInitialCb();
      return { ok: true };
    }
    return { ok: false, error: `unsupported cb action: ${action}` };
  }

  private handleAirband(action: string, value: unknown): { ok: boolean; error?: string } {
    const s = this.state.airband;
    if (action === 'set_demo_mode') {
      if (!value) {
        s.demo_mode = false;
        s.demo_scenario = 'disconnected';
        s.receiving = false;
        s.scan_state = 'off';
        s.squelch_open = false;
        s.activity = [];
        s.bank = [];
      } else {
        this.state.airband = makeInitialAirband();
      }
      return { ok: true };
    }
    if (action === 'set_scenario') {
      if (value === 'active') this.state.airband = makeInitialAirband();
      else if (value === 'empty') {
        const next = makeInitialAirband();
        next.demo_scenario = 'empty';
        next.activity = [];
        next.squelch_open = false;
        next.scan_state = 'scanning';
        this.state.airband = next;
      } else if (value === 'no_location') {
        const next = makeInitialAirband();
        next.demo_scenario = 'no_location';
        next.location_configured = false;
        next.catalog_status = 'no_location';
        next.bank = [next.bank[0]]; // Only 121.500 Guard
        this.state.airband = next;
      } else if (value === 'disconnected') {
        return this.handleAirband('set_demo_mode', false);
      }
      return { ok: true };
    }
    if (action === 'tune_hz' && typeof value === 'number') {
      s.frequency_hz = airbandSnapFrequency(value, s.spacing);
      return { ok: true };
    }
    if (action === 'step' && typeof value === 'number') {
      s.frequency_hz = airbandStepFrequency(s.frequency_hz, value >= 0 ? 1 : -1, s.spacing);
      return { ok: true };
    }
    if (action === 'set_spacing' && (value === '25khz' || value === '833khz')) {
      s.spacing = value as AirbandSpacing;
      s.filter_bandwidth_hz = airbandFilterBandwidthHz(s.spacing);
      s.frequency_hz = airbandSnapFrequency(s.frequency_hz, s.spacing);
      return { ok: true };
    }
    if (action === 'set_scan_source' && (value === 'airport_bank' || value === 'full_band')) {
      s.scan_source = value;
      return { ok: true };
    }
    if (action === 'toggle_scan') {
      s.scan_state = s.scan_state === 'off' ? 'scanning' : 'off';
      return { ok: true };
    }
    if (action === 'hold') {
      s.scan_state = s.scan_state === 'held' ? 'scanning' : 'held';
      return { ok: true };
    }
    if (action === 'skip') {
      if (s.bank.length > 0) {
        const idx = s.bank.findIndex((b) => b.frequency_hz === s.frequency_hz);
        const next = s.bank[(idx + 1 + s.bank.length) % s.bank.length];
        s.frequency_hz = next.frequency_hz;
      }
      return { ok: true };
    }
    if (action === 'toggle_guard') {
      s.priority_guard = !s.priority_guard;
      return { ok: true };
    }
    if (action === 'set_squelch' && typeof value === 'number') {
      s.squelch_db = Math.max(0, Math.min(30, Math.trunc(value)));
      return { ok: true };
    }
    if (action === 'set_radius' && typeof value === 'number') {
      s.radius_nm = Math.max(0, Math.trunc(value));
      return { ok: true };
    }
    if (action === 'toggle_lockout' && typeof value === 'number') {
      s.bank = s.bank.map((b) =>
        b.frequency_hz === value ? { ...b, locked_out: !b.locked_out } : b,
      );
      return { ok: true };
    }
    if (action === 'clear_activity') {
      s.activity = [];
      return { ok: true };
    }
    if (action === 'reset_defaults') {
      this.state.airband = makeInitialAirband();
      return { ok: true };
    }
    return { ok: false, error: `unsupported airband action: ${action}` };
  }

  private handlePocsag(action: string, value: unknown): { ok: boolean; error?: string } {
    const s = this.state.pocsag;
    if (action === 'set_demo_mode') {
      if (!value) {
        s.demo_mode = false;
        s.demo_scenario = 'disconnected';
        s.receiving = false;
        s.scanning = false;
        s.stats.lock = 'no_signal';
        s.messages = [];
        s.identities = [];
      } else {
        this.state.pocsag = makeInitialPocsag();
      }
      return { ok: true };
    }
    if (action === 'set_scenario') {
      if (value === 'active') this.state.pocsag = makeInitialPocsag();
      else if (value === 'empty') {
        const next = makeInitialPocsag();
        next.demo_scenario = 'empty';
        next.messages = [];
        next.identities = [];
        next.stats.lock = 'searching';
        next.stats.messages_decoded = 0;
        this.state.pocsag = next;
      } else if (value === 'scanning') {
        const next = makeInitialPocsag();
        next.demo_scenario = 'scanning';
        next.scanning = true;
        next.scan_index = 4;
        next.scan_frequency_hz = next.candidate_frequencies_hz[4];
        next.stats.lock = 'searching';
        this.state.pocsag = next;
      } else if (value === 'disconnected') {
        return this.handlePocsag('set_demo_mode', false);
      }
      return { ok: true };
    }
    if (action === 'set_baud' && (value === 0 || value === 512 || value === 1200 || value === 2400)) {
      s.baud_override = value;
      return { ok: true };
    }
    if (action === 'set_polarity' && (value === 0 || value === 1 || value === 2)) {
      s.polarity_override = value;
      return { ok: true };
    }
    if (action === 'tune_hz' && typeof value === 'number') {
      s.frequency_hz = Math.max(137_000_000, Math.min(960_000_000, Math.round(value)));
      s.scanning = false;
      return { ok: true };
    }
    if (action === 'toggle_scan') {
      s.scanning = !s.scanning;
      if (s.scanning) {
        s.scan_index = (s.scan_index + 1) % s.candidate_frequencies_hz.length;
        s.scan_frequency_hz = s.candidate_frequencies_hz[s.scan_index];
      }
      return { ok: true };
    }
    if (action === 'inject_message' && s.demo_mode) {
      const id = this.nextPocsagId++;
      const msg = {
        id,
        timestamp_ms: Date.now() % 1_000_000,
        capcode: 1234567,
        function: 3,
        type: 'alpha' as const,
        baud: s.baud_override || 1200,
        inverted: s.polarity_override === 2,
        truncated: false,
        corrected_bits: id % 2,
        uncorrectable_words: 0,
        text: `[SIM] TEST PAGE #${id} SUBSTATION OK`,
      };
      s.messages = [msg, ...s.messages].slice(0, s.message_capacity);
      s.stats.messages_decoded += 1;
      s.stats.messages_alpha += 1;
      s.stats.codewords_total += 8;
      s.stats.codewords_valid += 8;
      return { ok: true };
    }
    if (action === 'reset_defaults') {
      this.state.pocsag = makeInitialPocsag();
      return { ok: true };
    }
    return { ok: false, error: `unsupported pocsag action: ${action}` };
  }

  private handleP25(action: string, value: unknown): { ok: boolean; error?: string } {
    const s = this.state.p25;
    if (action === 'set_demo_mode') {
      if (!value) {
        s.demo_mode = false;
        s.demo_scenario = 'disconnected';
        s.running = false;
        s.driver_ready = false;
        s.frame_sync = false;
        s.identity_valid = false;
        s.following_voice = false;
        s.current_grant = null;
        s.recent_grants = [];
      } else {
        this.state.p25 = makeInitialP25();
      }
      return { ok: true };
    }
    if (action === 'set_scenario') {
      if (value === 'phase1_clear') this.state.p25 = makeInitialP25();
      else if (value === 'encrypted_call') {
        const next = makeInitialP25();
        next.demo_scenario = 'encrypted_call';
        next.voice_encrypted = true;
        next.voice_algorithm_id = 0x84; // AES-256
        next.voice_key_id = 0x0104;
        next.current_grant = {
          valid: true,
          encrypted: true,
          emergency: false,
          tdma: false,
          slot: 0,
          talkgroup: 2040,
          talkgroup_alias: 'ENCRYPTED TAC (SIM)',
          source_id: 410902,
          frequency_hz: 772_681_250,
          seen_ms: 214_000,
        };
        this.state.p25 = next;
      } else if (value === 'phase2_sync_only') {
        const next = makeInitialP25();
        next.demo_scenario = 'phase2_sync_only';
        next.following_voice = false;
        next.phase2_acquisition = true;
        next.phase2_sync_words = 148;
        next.phase2_voice_bursts = 92;
        next.phase2_control_bursts = 14;
        next.current_grant = {
          valid: true,
          encrypted: false,
          emergency: false,
          tdma: true,
          slot: 0,
          talkgroup: 3008,
          talkgroup_alias: 'PHASE II TDMA TEST (SIM)',
          source_id: 412004,
          frequency_hz: 773_056_250,
          seen_ms: 215_200,
        };
        this.state.p25 = next;
      } else if (value === 'no_sync') {
        const next = makeInitialP25();
        next.demo_scenario = 'no_sync';
        next.frame_sync = false;
        next.identity_valid = false;
        next.following_voice = false;
        next.lock_quality_percent = 0;
        next.current_grant = null;
        this.state.p25 = next;
      } else if (value === 'disconnected') {
        return this.handleP25('set_demo_mode', false);
      }
      return { ok: true };
    }
    if (action === 'toggle_auto_follow') {
      s.auto_follow = !s.auto_follow;
      return { ok: true };
    }
    if (action === 'toggle_encryption_skip') {
      s.encryption_skip = !s.encryption_skip;
      return { ok: true };
    }
    if (action === 'toggle_hold') {
      s.hold = !s.hold;
      if (s.hold && s.current_grant) s.hold_talkgroup = s.current_grant.talkgroup;
      else if (!s.hold) s.hold_talkgroup = 0;
      return { ok: true };
    }
    if (action === 'hold_talkgroup' && typeof value === 'number') {
      s.hold = value > 0;
      s.hold_talkgroup = Math.max(0, Math.trunc(value));
      return { ok: true };
    }
    if (action === 'next_candidate') {
      s.candidate_index = (s.candidate_index + 1) % s.control_channels_hz.length;
      s.frequency_hz = s.control_channels_hz[s.candidate_index];
      return { ok: true };
    }
    if (action === 'set_modulation' && (value === 'auto' || value === 'c4fm' || value === 'cqpsk')) {
      s.modulation_configured = value;
      if (value !== 'auto') s.modulation_selected = value;
      return { ok: true };
    }
    if (action === 'select_profile' && typeof value === 'string') {
      const prof = s.profiles.find((p) => p.id === value);
      if (prof) {
        s.active_profile_id = prof.id;
        s.system_name = prof.name;
      }
      return { ok: true };
    }
    if (action === 'reset_defaults') {
      this.state.p25 = makeInitialP25();
      return { ok: true };
    }
    return { ok: false, error: `unsupported p25 action: ${action}` };
  }

  private handleDigitalVoice(action: string, value: unknown): { ok: boolean; error?: string } {
    const s = this.state.digital_voice;
    if (action === 'set_demo_mode') {
      if (!value) {
        s.demo_mode = false;
        s.demo_scenario = 'disconnected';
        s.receiver = 'disconnected';
        s.protocol = 'unknown';
        s.evidence = 'none';
        s.audio = 'unavailable';
        s.has_frequency = false;
        s.has_source = false;
        s.has_destination = false;
        s.colour_code_valid = false;
        s.timeslot_valid = false;
        s.ran_valid = false;
        s.follow_active = false;
        s.discover_running = false;
        s.voice.available = false;
        s.voice.phase = 'unavailable';
        s.voice.level = 0;
        s.scan.phase = 'unavailable';
        s.scan.stage = 'unavailable';
        s.scan_hits = [];
        s.observed_systems = [];
        s.history = [];
      } else {
        this.state.digital_voice = makeInitialDigitalVoice();
      }
      return { ok: true };
    }
    if (action === 'set_scenario') {
      if (value === 'dmr_clear') {
        this.state.digital_voice = makeInitialDigitalVoice();
      } else if (value === 'dmr_protected') {
        const next = makeInitialDigitalVoice();
        next.demo_scenario = 'dmr_protected';
        next.timeslot = 2;
        next.is_encrypted = true;
        next.encryption_known = true;
        next.audio = 'encrypted';
        next.voice.phase = 'protected_voice';
        next.voice.active_slot = 2;
        next.voice.privacy_ts2 = 2; // protected
        next.voice.level = 0;
        this.state.digital_voice = next;
      } else if (value === 'nxdn_ran') {
        const next = makeInitialDigitalVoice();
        next.demo_scenario = 'nxdn_ran';
        next.protocol = 'nxdn48';
        next.evidence = 'integrity_valid';
        next.audio = 'unavailable';
        next.frequency_hz = 152_157_500;
        next.has_source = false;
        next.has_destination = false;
        next.colour_code_valid = false;
        next.timeslot_valid = false;
        next.ran = 12;
        next.ran_valid = true;
        next.nxdn_channel = 'rcch';
        next.nxdn_channel_valid = true;
        next.nxdn_topology = 'type_c';
        next.nxdn_topology_valid = true;
        next.nxdn_channel_number = 284;
        next.nxdn_channel_number_valid = true;
        next.nxdn_cac_crc_valid = 86;
        next.nxdn_cac_metrics_valid = true;
        next.voice.available = false;
        next.voice.phase = 'unavailable';
        next.voice.level = 0;
        this.state.digital_voice = next;
      } else if (value === 'scanning') {
        const next = makeInitialDigitalVoice();
        next.demo_scenario = 'scanning';
        next.evidence = 'candidate';
        next.has_source = false;
        next.has_destination = false;
        next.audio = 'unknown';
        next.voice.phase = 'listening';
        next.voice.level = 0;
        next.scan.phase = 'scanning';
        next.scan.stage = 'scanning';
        this.state.digital_voice = next;
      } else if (value === 'disconnected') {
        return this.handleDigitalVoice('set_demo_mode', false);
      }
      return { ok: true };
    }
    if (action === 'toggle_scan' && s.demo_mode) {
      const running = s.scan.phase === 'scanning' || s.scan.phase === 'holding';
      s.scan.phase = running ? 'idle' : 'scanning';
      s.scan.stage = running ? 'ready' : 'scanning';
      return { ok: true };
    }
    if (action === 'toggle_hold' && s.demo_mode) {
      s.scan.phase = s.scan.phase === 'holding' ? 'scanning' : 'holding';
      s.scan.stage = s.scan.phase === 'holding' ? 'hold' : 'scanning';
      return { ok: true };
    }
    if (action === 'skip' && s.demo_mode && s.scan_hits.length > 0) {
      const idx = s.scan_hits.findIndex((h) => h.frequency_hz === s.frequency_hz);
      const nextHit = s.scan_hits[(idx + 1 + s.scan_hits.length) % s.scan_hits.length];
      s.frequency_hz = nextHit.frequency_hz;
      s.scan.current_frequency_hz = nextHit.frequency_hz;
      s.protocol = nextHit.protocol;
      s.evidence = nextHit.evidence;
      s.colour_code = nextHit.colour_code;
      s.colour_code_valid = nextHit.colour_code_valid;
      s.timeslot = nextHit.timeslot;
      s.timeslot_valid = nextHit.timeslot_valid;
      s.ran = nextHit.ran;
      s.ran_valid = nextHit.ran_valid;
      s.has_source = nextHit.has_source;
      s.source_id = nextHit.source_id;
      s.has_destination = nextHit.has_destination;
      s.destination_id = nextHit.destination_id;
      return { ok: true };
    }
    if (action === 'save_channel' && typeof value === 'number' && s.demo_mode) {
      s.scan_hits = s.scan_hits.map((h) =>
        h.frequency_hz === value && !h.saved ? { ...h, saved: true } : h,
      );
      s.scan.saved_channels = Math.min(s.scan.saved_capacity, s.scan.saved_channels + 1);
      return { ok: true };
    }
    if ((action === 'plan_prev' || action === 'plan_next') && s.demo_mode) {
      const delta = action === 'plan_next' ? 1 : -1;
      const nextIdx = (s.scan.plan_option + delta + DV_BAND_PRESETS.length) % DV_BAND_PRESETS.length;
      const preset = DV_BAND_PRESETS[nextIdx];
      s.scan.plan_option = nextIdx;
      s.scan.plan_name = preset.name;
      s.scan.planned = dvChannelCount(preset);
      s.scan.visited = 0;
      s.scan.est_pass_seconds = Math.max(10, Math.round(s.scan.planned * 0.06));
      return { ok: true };
    }
    if (action === 'start_discover' && s.demo_mode) {
      s.discover_running = true;
      s.discover_progress_pct = 12;
      return { ok: true };
    }
    if (action === 'stop_discover' && s.demo_mode) {
      s.discover_running = false;
      return { ok: true };
    }
    if (action === 'follow_system' && typeof value === 'number' && s.demo_mode) {
      const sys = s.observed_systems[value];
      if (!sys) return { ok: false, error: 'system index out of range' };
      s.follow_active = true;
      s.follow_frequency_hz = sys.frequency_hz;
      s.frequency_hz = sys.frequency_hz;
      s.protocol = sys.protocol;
      s.evidence = sys.evidence;
      s.colour_code = sys.colour_code;
      s.colour_code_valid = sys.colour_code_valid;
      s.ran = sys.ran;
      s.ran_valid = sys.ran_valid;
      return { ok: true };
    }
    if (action === 'unfollow' && s.demo_mode) {
      s.follow_active = false;
      s.follow_frequency_hz = 0;
      return { ok: true };
    }
    if (
      action === 'set_listen' &&
      (value === 'automatic' || value === 'ts1' || value === 'ts2' || value === 'mute') &&
      s.demo_mode
    ) {
      s.voice.listen = value;
      if (value === 'mute') s.voice.phase = 'muted';
      else if (s.is_encrypted) s.voice.phase = 'protected_voice';
      else if (s.voice.available) s.voice.phase = 'decoding';
      return { ok: true };
    }
    if (action === 'toggle_band' && typeof value === 'number' && s.demo_mode) {
      if (value >= 0 && value < DV_BAND_PRESETS.length) {
        s.band_mask ^= 1 << Math.trunc(value);
      }
      return { ok: true };
    }
    if (action === 'toggle_density') {
      s.density = s.density === 'discovery_first' ? 'analysis_first' : 'discovery_first';
      return { ok: true };
    }
    if (action === 'toggle_save_speech') {
      s.save_speech = !s.save_speech;
      return { ok: true };
    }
    if (action === 'toggle_save_iq') {
      s.save_iq = !s.save_iq;
      return { ok: true };
    }
    if (action === 'toggle_save_log') {
      s.save_log = !s.save_log;
      return { ok: true };
    }
    if (action === 'toggle_monitor_filter') {
      s.monitor_selected = !s.monitor_selected;
      return { ok: true };
    }
    if (action === 'reset_defaults') {
      this.state.digital_voice = makeInitialDigitalVoice();
      return { ok: true };
    }
    return { ok: false, error: `unsupported digital_voice action: ${action}` };
  }

  private handleRfLab(action: string, value: unknown): { ok: boolean; error?: string } {
    const s = this.state.rf_lab;
    if (action === 'set_demo_mode') {
      if (!value) {
        s.demo_mode = false;
        s.demo_scenario = 'disconnected';
        s.source_available = false;
        s.health = 'DISCONNECTED';
        s.records = [];
      } else {
        this.state.rf_lab = makeInitialRfLab();
      }
      return { ok: true };
    }
    if (action === 'set_scenario') {
      if (value === 'nominal') this.state.rf_lab = makeInitialRfLab();
      else if (value === 'overloaded') {
        const next = makeInitialRfLab();
        next.demo_scenario = 'overloaded';
        next.peak_dbfs = -1.2;
        next.usb_overruns = 4;
        next.consumer_drops = 2;
        next.health = 'ADC CLIPPING / OVERRUNS';
        this.state.rf_lab = next;
      } else if (value === 'disconnected') {
        return this.handleRfLab('set_demo_mode', false);
      }
      return { ok: true };
    }
    if (action === 'set_gain_mode' && (value === 'automatic' || value === 'manual')) {
      s.gain_mode = value;
      return { ok: true };
    }
    if (action === 'set_gain_tenth_db' && typeof value === 'number') {
      s.gain_mode = 'manual';
      s.gain_tenth_db = value;
      return { ok: true };
    }
    if (action === 'set_sample_rate' && typeof value === 'number') {
      s.sample_rate_sps = value;
      s.effective_sps = value - 20;
      return { ok: true };
    }
    if (action === 'set_ppm' && typeof value === 'number') {
      s.ppm = Math.max(-200, Math.min(200, Math.trunc(value)));
      return { ok: true };
    }
    if (action === 'toggle_rtl_agc') {
      s.rtl_agc = !s.rtl_agc;
      return { ok: true };
    }
    if (action === 'toggle_bias_tee') {
      s.bias_tee = !s.bias_tee;
      return { ok: true };
    }
    if (action === 'set_tuner_bw' && typeof value === 'number') {
      s.tuner_bandwidth_requested_hz = value;
      s.tuner_bandwidth_applied_hz = value;
      return { ok: true };
    }
    if (action === 'save_record' && s.demo_mode) {
      const id = this.nextRfLabRecordId++;
      s.records = [
        {
          id,
          timestamp_utc: Math.floor(Date.now() / 1000),
          frequency_hz: s.frequency_hz,
          sample_rate_sps: s.sample_rate_sps,
          peak_dbfs: s.peak_dbfs,
          noise_floor_dbfs: s.noise_floor_dbfs,
          obw_hz: s.obw_hz,
          note: typeof value === 'string' && value.trim() ? value.trim() : `Snapshot #${id} (SIM)`,
        },
        ...s.records,
      ].slice(0, 24);
      return { ok: true };
    }
    if (action === 'reset_defaults') {
      this.state.rf_lab = makeInitialRfLab();
      return { ok: true };
    }
    return { ok: false, error: `unsupported rf_lab action: ${action}` };
  }

  private handleDeadAir(action: string, value: unknown): { ok: boolean; error?: string } {
    const s = this.state.dead_air;
    if (action === 'set_demo_mode') {
      if (!value) {
        s.demo_mode = false;
        s.demo_scenario = 'disconnected';
        s.receiver_ready = false;
        s.receiver_settled = false;
        s.recording = false;
        s.sweeping = false;
        s.environment_sensor_attached = false;
        const unavail = { value: 0, baseline: 0, age_ms: 0, present: false, valid: false, baseline_valid: false, status: 'unavailable' as const };
        s.rf_level_dbfs = { ...unavail };
        s.audio_level_dbfs = { ...unavail };
        s.temperature_c = { ...unavail };
        s.humidity_rh = { ...unavail };
        s.pressure_hpa = { ...unavail };
        s.motion_g = { ...unavail };
        s.events = [];
        s.clips = [];
        s.rf_history_dbfs = [];
      } else {
        this.state.dead_air = makeInitialDeadAir();
      }
      return { ok: true };
    }
    if (action === 'set_scenario') {
      if (value === 'monitoring') this.state.dead_air = makeInitialDeadAir();
      else if (value === 'env_absent') {
        const next = makeInitialDeadAir();
        next.demo_scenario = 'env_absent';
        next.environment_sensor_attached = false;
        const unavail = { value: 0, baseline: 0, age_ms: 0, present: false, valid: false, baseline_valid: false, status: 'unavailable' as const };
        next.temperature_c = { ...unavail };
        next.humidity_rh = { ...unavail };
        next.pressure_hpa = { ...unavail };
        this.state.dead_air = next;
      } else if (value === 'disconnected') {
        return this.handleDeadAir('set_demo_mode', false);
      }
      return { ok: true };
    }
    if (action === 'set_demod' && ['NFM', 'WFM', 'AM', 'USB', 'LSB'].includes(String(value))) {
      s.demod = value as DeadAirPreviewState['demod'];
      return { ok: true };
    }
    if (action === 'set_sensitivity' && (value === 'quiet' || value === 'standard' || value === 'sensitive')) {
      s.sensitivity = value;
      return { ok: true };
    }
    if (action === 'toggle_sweep') {
      s.sweeping = !s.sweeping;
      return { ok: true };
    }
    if (action === 'toggle_recording') {
      s.recording = !s.recording;
      s.recorder_state = s.recording ? 'active' : 'stopped';
      return { ok: true };
    }
    if (action === 'mark_manual' && s.demo_mode && s.receiver_ready) {
      const seq = this.nextDeadAirSeq++;
      s.events = [
        {
          sequence: seq,
          monotonic_ms: s.session_elapsed_s * 1000,
          unix_time: Math.floor(Date.now() / 1000),
          frequency_hz: s.frequency_hz,
          source: 'manual' as const,
          kind: 'manual_marker' as const,
          value: s.rf_level_dbfs.value,
          reference: s.rf_level_dbfs.baseline,
          threshold: 0,
          sensitivity: s.sensitivity,
        },
        ...s.events,
      ].slice(0, s.event_capacity);
      s.recorder_saved += 1;
      return { ok: true };
    }
    if (action === 'toggle_veil') {
      s.veil_enabled = !s.veil_enabled;
      return { ok: true };
    }
    if (action === 'set_veil_alphabet' && (value === 'latin' || value === 'elder')) {
      s.veil_alphabet = value;
      return { ok: true };
    }
    if (action === 'set_veil_intention' && typeof value === 'string') {
      s.veil_intention = value.slice(0, 24);
      return { ok: true };
    }
    if (action === 'reset_defaults') {
      this.state.dead_air = makeInitialDeadAir();
      return { ok: true };
    }
    return { ok: false, error: `unsupported dead_air action: ${action}` };
  }

  private handleWifi(action: string, value: unknown): { ok: boolean; error?: string } {
    const s = this.state.wifi_analysis;
    if (action === 'set_demo_mode') {
      if (!value) {
        s.demo_mode = false;
        s.demo_scenario = 'unavailable';
        s.ready = false;
        s.scanning = false;
        s.scan_complete = false;
        s.access_points = [];
        s.total_access_point_count = 0;
        s.message = 'Disconnected / no ESP32-C6 Wi-Fi survey available';
      } else {
        this.state.wifi_analysis = makeInitialWifiAnalysis();
      }
      return { ok: true };
    }
    if (action === 'set_scenario') {
      if (value === 'scanned') this.state.wifi_analysis = makeInitialWifiAnalysis();
      else if (value === 'idle') {
        const next = makeInitialWifiAnalysis();
        next.demo_scenario = 'idle';
        next.scan_complete = false;
        next.access_points = [];
        next.total_access_point_count = 0;
        next.message = 'Idle — trigger manual scan (avoids interrupting active LAN link on open)';
        this.state.wifi_analysis = next;
      } else if (value === 'congested') {
        const next = makeInitialWifiAnalysis();
        next.demo_scenario = 'congested';
        next.access_points = [
          ...next.access_points,
          { ssid: 'Mesh-Node-A (SIM)', bssid: '12:34:56:78:9A:01', rssi: -55, channel: 6, secondary_channel_offset: 0, security: 'WPA2-PSK', phy: '11n/ax', secure: true },
          { ssid: 'Mesh-Node-B (SIM)', bssid: '12:34:56:78:9A:02', rssi: -60, channel: 6, secondary_channel_offset: 0, security: 'WPA2-PSK', phy: '11n/ax', secure: true },
          { ssid: 'Printer-Direct (SIM)', bssid: '12:34:56:78:9A:03', rssi: -68, channel: 6, secondary_channel_offset: 0, security: 'WPA2-PSK', phy: '11g/n', secure: true },
        ];
        next.total_access_point_count = next.access_points.length;
        this.state.wifi_analysis = next;
      } else if (value === 'unavailable') {
        return this.handleWifi('set_demo_mode', false);
      }
      return { ok: true };
    }
    if (action === 'rescan' && s.demo_mode) {
      this.state.wifi_analysis = makeInitialWifiAnalysis();
      this.state.wifi_analysis.scan_age_seconds = 0;
      this.state.wifi_analysis.message = 'Manual simulated 2.4 GHz scan completed';
      return { ok: true };
    }
    if (action === 'reset_defaults') {
      this.state.wifi_analysis = makeInitialWifiAnalysis();
      return { ok: true };
    }
    return { ok: false, error: `unsupported wifi_analysis action: ${action}` };
  }

  private handleSettings(
    action: string,
    value: unknown,
    body: Record<string, unknown>,
  ): { ok: boolean; error?: string } {
    const s = this.state.settings;
    if (action === 'set_device_profile' && (value === 'tab5_display' || value === 'headless_p4')) {
      s.device_profile = value;
      if (value === 'headless_p4') {
        s.battery_level = -1;
        s.battery_mv = -1;
        s.charging_state = 'N/A (HEADLESS)';
      } else {
        s.battery_level = 84;
        s.battery_mv = 4045;
        s.charging_state = 'CHARGING';
      }
      return { ok: true };
    }
    if (action === 'set_receiver_source' && (value === 0 || value === 1 || value === 2)) {
      s.receiver_source = value;
      s.remote_status = value === 2 ? 'STREAMING (SIM)' : 'IDLE';
      return { ok: true };
    }
    if (action === 'set_remote_server' && typeof value === 'string') {
      s.remote_server = value.slice(0, 71);
      return { ok: true };
    }
    if (action === 'set_brightness' && typeof value === 'number') {
      s.brightness = Math.max(10, Math.min(255, Math.trunc(value)));
      return { ok: true };
    }
    if (action === 'set_rt_rate_cap' && (value === 0 || value === 1 || value === 2)) {
      s.rt_rate_cap = value;
      return { ok: true };
    }
    if (action === 'set_location' && typeof body.latitude === 'number' && typeof body.longitude === 'number') {
      s.location_configured = true;
      s.latitude = body.latitude;
      s.longitude = body.longitude;
      if (typeof body.label === 'string' && body.label.trim()) {
        s.location_label = body.label.trim().slice(0, 39);
      }
      return { ok: true };
    }
    if (action === 'toggle_bool' && typeof value === 'string') {
      const allowed = [
        'wifi_power_enabled',
        'wifi_start_at_boot',
        'wifi_external_antenna',
        'sound_default',
        'auto_start_reception',
        'graphics_default',
        'rtl_usb_safe_mode',
        'rt_offset_on',
        'rt_wifi_keep',
      ] as const;
      if ((allowed as readonly string[]).includes(value)) {
        const key = value as (typeof allowed)[number];
        s[key] = !s[key];
        return { ok: true };
      }
    }
    if (action === 'reset_defaults') {
      this.state.settings = makeInitialSettings();
      return { ok: true };
    }
    return { ok: false, error: `unsupported settings action: ${action}` };
  }
}
