import type { DashboardCategory, DashboardId } from '../types/orcsdr';

export type WebStageStatus = 'implemented' | 'overview' | 'wip';

export interface DashboardEntry {
  id: DashboardId;
  title: string;
  subtitle: string;
  category: DashboardCategory;
  webStatus: WebStageStatus;
  firmwareOpenSupported: boolean;
  dedicatedTab5Screen: boolean;
  defaultFreqLabel: string;
  sourceFiles: string[];
  firmwareViews: string[];
  firmwareNotes: string;
  apiGaps: string[];
}

export const CATEGORY_LABELS: Record<DashboardCategory, string> = {
  core: 'Core',
  audio: 'Audio',
  digital: 'Digital',
  aviation: 'Aviation',
  utility: 'Utility',
  system: 'System',
};

// Evidence-backed inventory compiled directly from:
// - apps/orcsdr-tab5/ui/dashboard_registry.hpp & dashboard_registry.cpp (21 registered kEntries + home)
// - apps/orcsdr-tab5/ui/screen_controller.hpp & main.cpp
// - apps/orcsdr-tab5/ui/web_command.hpp & web_console.cpp
export const DASHBOARDS: DashboardEntry[] = [
  {
    id: 'home',
    title: 'HOME',
    subtitle: 'Smart VFO workspace and dashboard launcher',
    category: 'core',
    webStatus: 'overview',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: true,
    defaultFreqLabel: 'Wideband VFO',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/home_dashboard.hpp',
      'apps/orcsdr-tab5/ui/home_dashboard.cpp',
      'apps/orcsdr-tab5/ui/home_vfo.hpp',
      'apps/orcsdr-tab5/ui/dashboard_registry.cpp',
    ],
    firmwareViews: ['Smart VFO', 'Last Used', 'All Dashboards', 'Gain / Filter / Mode Popups'],
    firmwareNotes:
      'Primary launcher and general VFO tuner with band-aware mode/filter/step controls.',
    apiGaps: [
      'Demodulation mode selector (AUTO/NFM/AM/WFM/USB/LSB) not yet in web_command.hpp',
      'Filter bandwidth, RF gain, RTL AGC, and bias-T controls not yet exposed via /api/action',
    ],
  },
  {
    id: 'fm',
    title: 'FM RADIO',
    subtitle: 'Broadcast FM, stereo and RDS',
    category: 'audio',
    webStatus: 'implemented',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '76.0 – 108.0 MHz',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/fm_dashboard.hpp',
      'apps/orcsdr-tab5/ui/fm_dashboard.cpp',
      'apps/orcsdr-tab5/ui/fm_config.hpp',
      'apps/orcsdr-tab5/ui/rds_capture.hpp',
      'apps/orcsdr-tab5/assets/fm_dashboard_1152x470.jpg',
    ],
    firmwareViews: ['Listen', 'Spectrum', 'Station / RDS', 'RF Health', 'Settings'],
    firmwareNotes:
      'Stage 1 complete web dashboard mirroring all 5 Tab5 views, 14-segment peak-hold Stereo VU, RDS PS/RT/PI/PTY, RF Health, and tap-to-tune Spectrum/Waterfall.',
    apiGaps: [
      'Seek +/-, Save/Scan presets (FM.cfg), Step Size cycle, Filter BW +/-, RF Gain SMART/MANUAL, and Recording toggle need web_command.hpp extensions',
      'RDS PTY and RF Health counters (USB overruns, consumer drops, audio underruns, DSP %, ring pressure, last_error, clipping %) are not yet serialized in /api/status',
    ],
  },
  {
    id: 'am',
    title: 'AM RADIO',
    subtitle: 'Broadcast AM with channel-aware tuning',
    category: 'audio',
    webStatus: 'implemented',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '520 – 1710 kHz',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/am_dashboard.hpp',
      'apps/orcsdr-tab5/ui/am_dashboard.cpp',
      'apps/orcsdr-tab5/ui/am_finder.hpp',
      'apps/orcsdr-tab5/ui/am_frequency_parse.hpp',
      'apps/orcsdr-tab5/ui/receiver_band_plan.hpp',
      'apps/orcsdr-tab5/ui/freq_keypad.cpp',
      'apps/orcsdr-tab5/ui/waterfall_style.cpp',
    ],
    firmwareViews: [
      'Listen',
      'Finder',
      'Spectrum',
      'Settings',
      'Direct Tune Keypad',
      'Edit Preset Modal',
      'Scan Complete Prompt',
    ],
    firmwareNotes:
      'Complete 4-tab web dashboard (LISTEN, FINDER, SPECTRUM, SETTINGS) + all 3 popups (DIRECT TUNE 520–1710 kHz keypad, EDIT PRESET modal, SCAN COMPLETE prompt), 18-segment relative signal meter, 9/10 kHz channel plans, 3–30 kHz filter slider, and SMART/MANUAL + DIRECT Q RTL AGC gain control.',
    apiGaps: [
      'open=am, volume_up/down, sound_toggle, span_down/up, GET /api/status, GET /api/spectrum, and WS /api/audio/stream are verified on Tab5 firmware',
      'POST /api/action tune=<hz> and step_down/step_up call home_tune_to() (main.cpp:3269), which moves frequencies below kRtlNoHfMinHz into RtlBand::shortwave instead of keeping RtlBand::am; AM-scoped tune/step endpoints are needed',
      'AM step cycle (0.1–10 kHz), filter BW (3–30 kHz), 9/10 kHz scan plan, AM Station Finder scan/results, AM presets (up to 160), SMART/MANUAL gain & DIRECT Q RTL AGC, graphics toggle, and recording toggle need HTTP/WS API extensions',
    ],
  },
  {
    id: 'shortwave',
    title: 'SHORTWAVE',
    subtitle: 'Shortwave Explorer HF receiver workspace',
    category: 'audio',
    webStatus: 'implemented',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '0.024 – 30.000 MHz HF',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/shortwave_dashboard.hpp',
      'apps/orcsdr-tab5/ui/shortwave_dashboard.cpp',
      'apps/orcsdr-tab5/ui/shortwave_dashboard_state.hpp',
      'apps/orcsdr-tab5/ui/shortwave_model.hpp',
      'apps/orcsdr-tab5/ui/shortwave_model.cpp',
      'apps/orcsdr-tab5/ui/shortwave_hunt.hpp',
      'apps/orcsdr-tab5/ui/shortwave_hunt.cpp',
      'apps/orcsdr-tab5/ui/shortwave_library.hpp',
      'apps/orcsdr-tab5/ui/shortwave_library.cpp',
      'apps/orcsdr-tab5/ui/shortwave_library_actions.cpp',
      'apps/orcsdr-tab5/ui/shortwave_ssb.hpp',
      'apps/orcsdr-tab5/ui/shortwave_ssb.cpp',
      'apps/orcsdr-tab5/ui/shortwave_audio_dsp.hpp',
      'apps/orcsdr-tab5/ui/shortwave_audio_dsp.cpp',
      'apps/orcsdr-tab5/ui/shortwave_actions.cpp',
      'apps/orcsdr-tab5/ui/receiver_tuning_controls.hpp',
      'apps/orcsdr-tab5/ui/waterfall_style.cpp',
    ],
    firmwareViews: [
      'Live',
      'On Air',
      'Hunt',
      'Memory',
      'Logbook',
      'Tuner Drawer',
      'Enter Shortwave Frequency Keypad',
      'Memory Label / Notes Modal',
      'Logbook Antenna / Notes Modal',
    ],
    firmwareNotes:
      'Complete 5-tab Shortwave Explorer dashboard (LIVE, ON AIR, HUNT, MEMORY, LOGBOOK) + slide-over/side-by-side TUNER drawer + all 5 modals (0.024–30.000 MHz direct-tune keypad, 2-step Memory label/notes editor, 2-step Logbook antenna/notes editor), AM/USB/LSB mode & ±1500 Hz SSB clarifier, 14-band HF Hunt, Audio DSP (CLEAN/BOOST/NR/NOTCH/SQL), and firmware-format CSV + ADIF exports.',
    apiGaps: [
      'open=shortwave, volume_up/down, sound_toggle, span_down/up, GET /api/status, GET /api/spectrum, and WS /api/audio/stream are verified on Tab5 firmware',
      'POST /api/action tune=<hz> calls home_tune_to(hz, true) (main.cpp:3269): keeps RtlBand::shortwave for 0.024–23.999 MHz (< kRtlNoHfMinHz) and resets pinned mode to AUTO, but evicts RtlBand::shortwave into RtlBand::browse at >= 24.000 MHz — guarded on real hardware',
      'Step cycle (100/500/1000/5000 Hz), AM filter BW (4/6/9 kHz), AUTO/AM/USB/LSB pinning, SSB clarifier (±1500 Hz), Audio DSP (CLEAN/BOOST/NR/NOTCH/SQL), Tuner/RTL AGC & RF gain, 14-band HUNT, ON AIR UTC/schedule state, and SD Memory/Logbook CRUD + CSV/ADIF export need HTTP/WS API extensions',
    ],
  },
  {
    id: 'weather',
    title: 'WEATHER',
    subtitle: 'NOAA weather radio',
    category: 'audio',
    webStatus: 'wip',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: false,
    defaultFreqLabel: '162.400 – 162.550 MHz',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/main.cpp (RtlBand::wx)',
      'apps/orcsdr-tab5/ui/radio_ui_service.hpp',
      'apps/orcsdr-tab5/ui/dashboard_registry.cpp',
    ],
    firmwareViews: ['Shared Radio Workspace (WX1–WX7 Channels)'],
    firmwareNotes:
      'No dedicated weather_dashboard.* file in firmware; routes through RtlBand::wx and shared radio_ui_service.',
    apiGaps: [
      'Quick WX1–WX7 channel preset endpoint can be driven directly via tune=<hz> on current firmware',
    ],
  },
  {
    id: 'cb',
    title: 'CB RADIO',
    subtitle: '40-channel AM/SSB receiver',
    category: 'audio',
    webStatus: 'wip',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '26.965 – 27.405 MHz',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/cb_dashboard.hpp',
      'apps/orcsdr-tab5/ui/cb_dashboard.cpp',
      'apps/orcsdr-tab5/ui/cb_scanner.hpp',
      'apps/orcsdr-tab5/assets/cb_dashboard_384x470.jpg',
    ],
    firmwareViews: ['Listen', 'Spectrum', 'Activity', 'Channels', 'Setup'],
    firmwareNotes:
      '40 CB channels with AM/USB/LSB listening, band-wide scanner, priority channel, lockouts, and activity log.',
    apiGaps: [
      'CB scanner state, priority channel, channel lockouts, AM/USB/LSB toggle, and activity log need dedicated HTTP/WS API',
    ],
  },
  {
    id: 'marine',
    title: 'MARINE',
    subtitle: 'VHF marine receiver',
    category: 'audio',
    webStatus: 'wip',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: false,
    defaultFreqLabel: '156.800 MHz (Ch 16)',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/main.cpp (line 13486, RtlBand::browse)',
      'apps/orcsdr-tab5/ui/radio_ui_service.hpp',
      'README.md (line 56)',
    ],
    firmwareViews: ['General Receiver Workspace (156.800 MHz)'],
    firmwareNotes:
      'Confirmed in README.md and main.cpp: currently opens general receiver workspace at 156.800 MHz; no dedicated marine dashboard yet.',
    apiGaps: [
      'VHF marine channel table can tune via existing tune=<hz>; dedicated marine channel state does not exist in firmware yet',
    ],
  },
  {
    id: 'p25',
    title: 'P25 RADIO',
    subtitle: 'Trunking monitor and voice follow',
    category: 'digital',
    webStatus: 'wip',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '700/800 MHz Trunking',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/p25_dashboard.hpp',
      'apps/orcsdr-tab5/ui/p25_decoder.hpp',
      'apps/orcsdr-tab5/ui/p25_config.hpp',
      'apps/orcsdr-tab5/ui/p25_voice.hpp',
    ],
    firmwareViews: ['Monitor', 'Spectrum', 'Talkgroups', 'Program', 'RF Health'],
    firmwareNotes:
      'P25 Phase I control channel & clear voice follow (IMBE via components/mbelib); Phase II sync/grant observation only.',
    apiGaps: [
      'NAC, active talkgroup, control/voice grant table, P25 profiles, and Phase I/II telemetry are not yet exposed by web_console.cpp',
    ],
  },
  {
    id: 'lora',
    title: 'LORA / MESH',
    subtitle: 'Passive Meshtastic LongFast receive tools',
    category: 'digital',
    webStatus: 'implemented',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '906.875 MHz LongFast',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/lora_dashboard.hpp',
      'apps/orcsdr-tab5/ui/lora_dashboard.cpp',
      'apps/orcsdr-tab5/ui/lora_channel_control.hpp',
      'apps/orcsdr-tab5/ui/lora_channel_control.cpp',
      'apps/orcsdr-tab5/ui/lora_native_decoder.hpp',
      'apps/orcsdr-tab5/ui/lora_history.hpp',
      'apps/orcsdr-tab5/ui/lora_packet_log.cpp',
      'apps/orcsdr-tab5/ui/waterfall_style.cpp',
      'apps/orcsdr-tab5/assets/lora_live_command_center_1152x470.jpg',
      'apps/orcsdr-tab5/assets/lora_map_command_center_1152x470.jpg',
      'apps/orcsdr-tab5/assets/lora_messages_command_center_1152x470.jpg',
    ],
    firmwareViews: ['Overview', 'Nodes', 'Traffic', 'Map', 'RF Health', 'Channels Overlay'],
    firmwareNotes:
      'Complete 5-screen web dashboard (OVERVIEW, NODES, TRAFFIC, MAP, RF HEALTH) + MESHTASTIC LONGFAST 24-region Channel Picker overlay. Passive receive-only Meshtastic LongFast (SF11/BW250); no MeshCore support and no TX in firmware.',
    apiGaps: [
      'open=lora works on Tab5 firmware (opens saved channel), but POST /api/action tune=<hz> routes through home_tune_to(hz, true) -> RtlBand::browse and leaves LoRa; NVS region/slot selection is currently serial-only (RTL_LORA_PLAN SET)',
      'Decoded node table, event/packet stream, band survey (SCAN BAND), IQ capture state, SD CSV logging, favorites, and RF/PHY counters need HTTP/WS endpoints; WS /api/audio/stream is silent in RtlBand::lora (main.cpp:8410)',
    ],
  },
  {
    id: 'pocsag',
    title: 'POCSAG',
    subtitle: 'Pager receive, CAPCODE IDs, and message archive',
    category: 'digital',
    webStatus: 'wip',
    firmwareOpenSupported: false,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '152 / 929 MHz Paging',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/pocsag_dashboard.hpp',
      'apps/orcsdr-tab5/ui/pocsag_decoder_core.hpp',
      'apps/orcsdr-tab5/ui/pocsag_store.hpp',
    ],
    firmwareViews: ['Live', 'IDs', 'Signal', 'Activity', 'Archive'],
    firmwareNotes:
      'Native FSK/BCH POCSAG decoder with CAPCODE tracking and message archive.',
    apiGaps: [
      'open=pocsag not yet listed in web_command.hpp',
      'Decoded pager message feed, CAPCODE list, and baud/inversion settings need HTTP/WS API',
    ],
  },
  {
    id: 'ft8',
    title: 'FT8 RX',
    subtitle: 'Receive-only FT8 band hunter and decode history',
    category: 'digital',
    webStatus: 'implemented',
    firmwareOpenSupported: false,
    dedicatedTab5Screen: true,
    defaultFreqLabel: 'HF FT8 / FT4 / JS8 Bands',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/ft8_dashboard.hpp',
      'apps/orcsdr-tab5/ui/ft8_dashboard.cpp',
      'apps/orcsdr-tab5/ui/ft8_model.hpp',
      'apps/orcsdr-tab5/ui/ft8_hunter.hpp',
      'apps/orcsdr-tab5/ui/ft8_heard_db.hpp',
      'apps/orcsdr-tab5/ui/ft8_conditions.hpp',
      'apps/orcsdr-tab5/ui/ft8_world_data.cpp',
      'apps/orcsdr-tab5/ui/ft8_info_text.cpp',
    ],
    firmwareViews: ['Live', 'Decodes', 'Map', 'Hunter', 'Heard', 'Setup'],
    firmwareNotes:
      'Complete 6-screen web dashboard (LIVE, DECODES, MAP, HUNTER, HEARD, SETUP) + 6 overlays (Info, Switch Mode, Gain, Expert Tune, Station History, UTC Clock) backed by Natural Earth vectors from ft8_world_data.cpp and simulated preview FT8/FT4/JS8 DSP.',
    apiGaps: [
      'open=ft8 is not in web_command.hpp; POST /api/action tune=<hz> routes through home_tune_to(hz, true) -> RtlBand::shortwave instead of launching ft8_runtime (240 kS/s)',
      '200–3000 Hz audio waterfall, decoded spot stream, slot clock sync status, HeardDb history, band hunter state, mode switch, and RF gain/IQ clipping need HTTP/WS endpoints',
    ],
  },
  {
    id: 'sstv',
    title: 'SSTV',
    subtitle: 'Receive-only 14-mode slow-scan image decoder & gallery',
    category: 'digital',
    webStatus: 'implemented',
    firmwareOpenSupported: false,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '14.230 / 145.800 MHz',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/sstv_dashboard.hpp',
      'apps/orcsdr-tab5/ui/sstv_dashboard.cpp',
      'apps/orcsdr-tab5/ui/sstv_app.cpp',
      'apps/orcsdr-tab5/ui/sstv_receiver.hpp',
      'apps/orcsdr-tab5/ui/sstv_modes.cpp',
      'apps/orcsdr-tab5/ui/sstv_status.cpp',
      'apps/orcsdr-tab5/ui/sstv_tune.cpp',
      'apps/orcsdr-tab5/ui/sstv_export.hpp',
      'apps/orcsdr-tab5/ui/sstv_export.cpp',
      'apps/orcsdr-tab5/ui/sstv_archive.hpp',
      'apps/orcsdr-tab5/ui/sstv_audio_scope.hpp',
      'apps/orcsdr-tab5/ui/sstv_settings.hpp',
      'apps/orcsdr-tab5/ui/web_console.cpp',
    ],
    firmwareViews: ['Receive', 'Images', 'Signal', 'Tune', 'Setup'],
    firmwareNotes:
      'Complete 5-tab receive-only SSTV dashboard (RECEIVE, IMAGES, SIGNAL, TUNE, SETUP) + ENTER SSTV FREQUENCY keypad. Wired read-only to verified firmware GET /api/sstv and GET /api/sstv/preview (64-px 24-bit BMP of newest finished capture); live progressive scanlines, gallery history, 700–2700 Hz audio comb, and tuning/setup controls are preview-simulated until firmware endpoints exist.',
    apiGaps: [
      'open=sstv is not in web_command.hpp (only 14 dashboard IDs supported); never send tune= from SSTV on real hardware because home_tune_to() leaves SSTV mode',
      'GET /api/sstv and GET /api/sstv/preview only expose the newest finished gallery capture (sstv_app.cpp:164 export_service), not in-progress live scanlines or full-res BMPs',
      'No firmware HTTP routes yet for live scanline streaming, 4-slot gallery list, SD save/clear, 700–2700 Hz audio comb, SSTV presets/demod/IF/gain/sync-correction, or detection/14-mode selection',
    ],
  },
  {
    id: 'ais',
    title: 'AIS',
    subtitle: 'VHF maritime vessel and aid-to-navigation reports',
    category: 'digital',
    webStatus: 'wip',
    firmwareOpenSupported: false,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '161.975 / 162.025 MHz',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/ais_dashboard.hpp',
      'apps/orcsdr-tab5/ui/ais_dashboard_layout.hpp',
      'apps/orcsdr-tab5/ui/ais_protocol.hpp',
      'apps/orcsdr-tab5/ui/ais_station_store.hpp',
    ],
    firmwareViews: ['Map', 'Targets', 'Messages', 'Protocol', 'Signal', 'Events', 'Setup'],
    firmwareNotes:
      'VHF maritime AIS target store, vessel reports, aids-to-navigation, and protocol diagnostics.',
    apiGaps: [
      'open=ais not yet listed in web_command.hpp',
      'Vessel target list (MMSI, position, SOG/COG), message log, and channel A/B toggle need HTTP/WS endpoints',
    ],
  },
  {
    id: 'satellite',
    title: 'SATELLITE',
    subtitle: 'Satellite receive workspace',
    category: 'digital',
    webStatus: 'wip',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: false,
    defaultFreqLabel: '137.500 MHz VHF',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/main.cpp (line 13487, RtlBand::browse)',
      'apps/orcsdr-tab5/ui/radio_ui_service.hpp',
      'README.md (line 57)',
    ],
    firmwareViews: ['General Receiver Workspace (137.500 MHz)'],
    firmwareNotes:
      'Confirmed in README.md and main.cpp: currently opens general receiver workspace near 137.5 MHz; no dedicated satellite decoder yet.',
    apiGaps: [
      'Basic tuning works via tune=<hz>; dedicated satellite pass/decoder API does not exist in firmware yet',
    ],
  },
  {
    id: 'adsb',
    title: 'ADS-B',
    subtitle: '1090 MHz Mode-S aircraft tracking',
    category: 'aviation',
    webStatus: 'implemented',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '1090.000 MHz (2.048 MS/s)',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/adsb_dashboard.hpp',
      'apps/orcsdr-tab5/ui/adsb_dashboard.cpp',
      'apps/orcsdr-tab5/ui/adsb_decoder.hpp',
      'apps/orcsdr-tab5/ui/adsb_decoder.cpp',
      'apps/orcsdr-tab5/ui/serial_adsb.cpp',
      'apps/orcsdr-tab5/ui/map_view.hpp',
      'apps/orcsdr-tab5/ui/map_view.cpp',
      'apps/orcsdr-tab5/ui/map_service.hpp',
      'apps/orcsdr-tab5/ui/airband_catalog.hpp',
      'apps/orcsdr-tab5/ui/main.cpp (publish_adsb_snapshot, draw_adsb_dashboard, RtlBand::adsb)',
    ],
    firmwareViews: [
      'RADAR (Live Traffic Map 10/25/50/100 NM + Telemetry + Aircraft List)',
      'LIST (Tracked Aircraft Table + Selected Summary Card + Lock/Stale)',
      'TARGET (Aircraft Identity, 3x3 Telemetry Grid, ATC Listen, Show on Map)',
      'STATS (Signal Bars, 12-Sample Message Rate, Mode-S Activity, Data Readiness)',
      'SETTINGS (Receiver Lat/Lon Keypads, Range, RF Gain, FAA/Map/ATC Cards)',
      'EDIT LATITUDE / EDIT LONGITUDE Coordinate Keypads',
    ],
    firmwareNotes:
      'Complete 5-screen ADS-B 1090 dashboard faithful to adsb_dashboard.cpp. Live firmware supports POST /api/action open=adsb (1090 MHz @ 2.048 MS/s), open=home, and GET /api/status; audio and spectrum are skipped in RtlBand::adsb.',
    apiGaps: [
      'No HTTP/WS endpoint exposes adsb_tracks[], adsb::Snapshot, message_rate, drops, or Mode-S DF17/DF11 frames yet',
      'Receiver location (RTL_ADSB_LOCATION) and radar range (RTL_ADSB_RANGE) are serial-only in serial_adsb.cpp',
      'ADS-B RF gain (AUTO / 0–49.6 dB), labels toggle, FAA DB/OrcMaps status, and ATC listen/resume require new firmware web endpoints',
    ],
  },
  {
    id: 'acars',
    title: 'ACARS',
    subtitle: 'Receive-only VHF ACARS & VDL2-ACARS datalink monitor',
    category: 'aviation',
    webStatus: 'implemented',
    firmwareOpenSupported: false,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '131.550 MHz (NA Primary)',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/acars_app.{hpp,cpp}',
      'apps/orcsdr-tab5/ui/acars_dashboard.{hpp,cpp}',
      'apps/orcsdr-tab5/ui/acars_dashboard_layout.{hpp,cpp}',
      'apps/orcsdr-tab5/ui/acars_dashboard_model.{hpp,cpp}',
      'apps/orcsdr-tab5/ui/acars_dashboard_ui.{hpp,cpp}',
      'apps/orcsdr-tab5/ui/acars_core.{hpp,cpp}',
      'apps/orcsdr-tab5/ui/acars_interpret.{hpp,cpp}',
      'apps/orcsdr-tab5/ui/acars_receiver.{hpp,cpp}',
      'apps/orcsdr-tab5/ui/acars_demo_data.{hpp,cpp}',
      'apps/orcsdr-tab5/ui/acars_archive.{hpp,cpp}',
      'apps/orcsdr-tab5/ui/acars_archive_sd.{hpp,cpp}',
      'apps/orcsdr-tab5/ui/vdl2_receiver.{hpp,cpp}',
    ],
    firmwareViews: [
      'LIVE',
      'AIRCRAFT',
      'CHANNELS',
      'ACTIVITY',
      'ARCHIVE',
      'SETUP',
      'MESSAGE DETAIL',
    ],
    firmwareNotes:
      'Complete 6-tab + Message Detail ACARS monitor faithful to acars_dashboard.cpp (1280×720). Native receiver decodes single-channel VHF ACARS (2400 bps AM/MSK) and VDL2 AVLC ACARS on 136.725–136.975 MHz (non-ACARS ATN/CPDLC/ADS-C frames kept as raw hex only; HFDL unsupported; no position inference).',
    apiGaps: [
      'open=acars is not listed in web_command.hpp (firmware returns 400)',
      'No firmware HTTP/WS route exposes ACARS message ring, aircraft LRU table, channel tune requests, decoder stats, or SD archive yet',
      'Signal diagnostics (SNR/RSSI/carrier lock) and multi-channel reception are not measured/implemented in native acars_receiver.cpp',
    ],
  },
  {
    id: 'airband',
    title: 'AIRBAND',
    subtitle: 'AM aviation scanner and airport channels',
    category: 'aviation',
    webStatus: 'wip',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '118.0 – 137.0 MHz AM',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/airband_dashboard.hpp',
      'apps/orcsdr-tab5/ui/airband_scanner.hpp',
      'apps/orcsdr-tab5/ui/airband_catalog.hpp',
      'apps/orcsdr-tab5/ui/airband_runtime.hpp',
    ],
    firmwareViews: ['Listen', 'Scan', 'Airports', 'Activity', 'Setup', 'Scope'],
    firmwareNotes:
      'AM aviation voice listening with 25/8.33 kHz spacing, scan/hold/skip controls, activity log, and offline airport database.',
    apiGaps: [
      'Scan/hold/skip controls, squelch threshold, 25/8.33 kHz spacing, and airport catalog queries need HTTP endpoints',
    ],
  },
  {
    id: 'rf_lab',
    title: 'RF LAB',
    subtitle: 'Live measurements and driver tests',
    category: 'utility',
    webStatus: 'wip',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: true,
    defaultFreqLabel: 'Full Tuner Span',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/rf_lab.hpp',
      'apps/orcsdr-tab5/ui/rf_lab.cpp',
      'apps/orcsdr-tab5/ui/rf_analysis.hpp',
      'apps/orcsdr-tab5/ui/iq_transfer_engine.hpp',
    ],
    firmwareViews: ['Live', 'Controls', 'Measurements', 'Records'],
    firmwareNotes:
      'Portable RF test bench with live measurements, gain/sample-rate controls, measurement sessions, and IQ capture.',
    apiGaps: [
      'Measurement markers, noise floor / peak / OBW metrics, driver self-tests, and IQ capture controls need API endpoints',
    ],
  },
  {
    id: 'dead_air',
    title: 'DEAD AIR',
    subtitle: 'RF anomaly investigation and session evidence',
    category: 'utility',
    webStatus: 'wip',
    firmwareOpenSupported: false,
    dedicatedTab5Screen: true,
    defaultFreqLabel: 'Multi-Band Sweep',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/dead_air_dashboard.hpp',
      'apps/orcsdr-tab5/ui/dead_air_model.hpp',
      'apps/orcsdr-tab5/ui/dead_air_env.hpp',
      'apps/orcsdr-tab5/ui/dead_air_veil26.hpp',
    ],
    firmwareViews: ['Overview', 'Spectrum', 'Audio', 'Environment', 'Events', 'Review'],
    firmwareNotes:
      'RF/audio anomaly logging, Unit ENV III temp/humidity/pressure telemetry, sweep engine, and optional reproducible VEIL-26 symbol transform.',
    apiGaps: [
      'open=dead_air not yet listed in web_command.hpp',
      'Environmental sensor readings, sweep control, event journal, and audio clip archive need HTTP/WS API',
    ],
  },
  {
    id: 'wifi_analysis',
    title: '2.4 GHz WIFI',
    subtitle: 'Real Wi-Fi access-point survey',
    category: 'utility',
    webStatus: 'wip',
    firmwareOpenSupported: false,
    dedicatedTab5Screen: true,
    defaultFreqLabel: '2.412 – 2.484 GHz (ESP32-C6)',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/rf24_dashboard.hpp',
      'apps/orcsdr-tab5/ui/rf24_dashboard.cpp',
      'apps/orcsdr-tab5/ui/wifi_service.hpp',
    ],
    firmwareViews: ['Overview', 'Channels', 'Devices', 'CSI', 'Settings'],
    firmwareNotes:
      '2.4 GHz Wi-Fi access point & channel occupancy survey via onboard ESP32-C6 co-processor.',
    apiGaps: [
      'open=wifi_analysis not yet listed in web_command.hpp',
      'AP scan table, channel utilization histograms, and CSI state need dedicated JSON endpoint (note: active scan may pause LAN web server on shared C6 radio)',
    ],
  },
  {
    id: 'visualizer',
    title: 'VISUALIZER',
    subtitle: 'Full-screen RF visualizer',
    category: 'utility',
    webStatus: 'wip',
    firmwareOpenSupported: false,
    dedicatedTab5Screen: true,
    defaultFreqLabel: 'Active Receiver Stream',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/rf_visualizer.hpp',
      'apps/orcsdr-tab5/ui/rf_visualizer_controls.hpp',
    ],
    firmwareViews: [
      'Spectrum',
      'Waterfall',
      'Phosphor',
      'Spectrum 3D',
      'Constellation',
      'IQ Scope',
      'Polar',
      'Occupancy',
      'Peak Average',
      'Doppler',
      'Channelizer',
      'Audio Spectrogram',
    ],
    firmwareNotes:
      '12-mode full-screen RF visualization suite (spectrum, waterfall, phosphor, constellation, IQ scope, occupancy, doppler, etc.).',
    apiGaps: [
      'open=visualizer not yet listed in web_command.hpp',
      'Higher-resolution FFT frames (>64 bins) and optional decimated IQ/constellation stream needed for advanced modes',
    ],
  },
  {
    id: 'settings',
    title: 'SETTINGS',
    subtitle: 'Global device settings',
    category: 'system',
    webStatus: 'wip',
    firmwareOpenSupported: true,
    dedicatedTab5Screen: true,
    defaultFreqLabel: 'Device & Network Config',
    sourceFiles: [
      'apps/orcsdr-tab5/ui/settings_app.hpp',
      'apps/orcsdr-tab5/ui/settings_app.cpp',
      'apps/orcsdr-tab5/ui/settings_remote_source.hpp',
      'apps/orcsdr-tab5/ui/clock_settings.hpp',
    ],
    firmwareViews: [
      'Connectivity',
      'Firmware Updates',
      'Location / ADS-B',
      'Data & Maps',
      'Display & Audio',
      'Radio Defaults',
      'RTL-TCP',
      'Storage',
      'Companion',
      'System',
    ],
    firmwareNotes:
      '10-section global configuration covering Wi-Fi, OTA/firmware info, receiver location, offline map packs, display/audio, RTL-TCP remote sources, and storage.',
    apiGaps: [
      'Authenticated read/write configuration API required for Wi-Fi, location, RTL-TCP remote host, map catalog, and storage management — critical for headless ESP32-P4 boards',
    ],
  },
];

export const SKIPPED_IMPORT_AUDIT = {
  skippedCountNote:
    'This AI Studio GitHub import skipped 915 repository files. All 614 files in apps/orcsdr-tab5/ui/ are present, so dashboard routing and headers are verified directly from source.',
  verifiedPresent: [
    'apps/orcsdr-tab5/ui/* (614 C/C++/HTML/JS files including dashboard_registry.cpp, fm_dashboard.cpp, web_console.cpp, web_audio.js)',
    'apps/orcsdr-tab5/main/orc_badge_104.png & apps/orcsdr-tab5/assets/*.jpg (6 dashboard layout references)',
    'apps/orcsdr-tv/* (Android TV companion shell) & components/mbelib/*',
    'README.md, architecture.md, PROJECT_STATUS.md, Roadmap.md, AIS-dashboards.md',
  ],
  missingFromImport: [
    'docs/user-guide/* (referenced by README.md and .github/workflows/pages.yml)',
    'docs/images/* and docs/help_media/*',
    'hardware/* (community hardware cases and accessories)',
    'tools/* (top-level docs/validation scripts) and mkdocs.yml',
    'phasing.md and standalone esp-rtl-sdr driver component sources',
  ],
  auxiliaryNonRegistryScreens: [
    'maps (apps/orcsdr-tab5/ui/map_screen.hpp/.cpp — shared offline map surface opened from ADS-B, AIS, LoRa, Settings)',
    'radio (apps/orcsdr-tab5/ui/radio_ui_service.hpp/.cpp — shared browse receiver used by Weather, Marine, Satellite)',
    'utilities (legacy dashboard_registry.hpp enum mapped to home in main.cpp:15212)',
    'documentation (screen_controller.hpp capture state for automated doc screenshots)',
  ],
};

export function findDashboard(id: string): DashboardEntry {
  return DASHBOARDS.find((d) => d.id === id) ?? DASHBOARDS[1]; // default to FM
}
