#pragma once
// Presentation contract ONLY. The radio/decoder owner supplies truth-qualified snapshots.
#include <cstddef>
#include <cstdint>

namespace orcsdr::freq_match { struct Report; }

namespace orcsdr::digital_voice_ui {
enum class Protocol : uint8_t { unknown, p25_phase1, p25_phase2, dmr, dstar, ysf, nxdn48, nxdn96 };
enum class Receiver : uint8_t { disconnected, ready, receiving, paused, unavailable, error };
enum class Evidence : uint8_t { none, energy, candidate, sync, integrity_valid, identity_valid };
enum class Origin : uint8_t { live, real_iq_replay, synthetic_bits, demo };
enum class Audio : uint8_t { unknown, clear_available, encrypted, unavailable };
// Digital voice audio as the LIVE page shows it. Presentation only: the audio service owns every value.
enum class VoicePhase : uint8_t { unavailable, listening, acquiring, buffering, decoding, silence_frame, degraded, call_ended,
                                  protected_voice, privacy_unknown, muted };
enum class ListenMode : uint8_t { automatic, ts1, ts2, mute };
struct VoiceAudioView {
  bool available = false;
  VoicePhase phase = VoicePhase::unavailable;
  ListenMode listen = ListenMode::automatic;
  uint8_t active_slot = 0;               // 0 = none voiced
  uint8_t level = 0;                     // 0..8, coarse on purpose (limits repaint rate)
  uint8_t privacy_ts1 = 0, privacy_ts2 = 0;   // 0 unknown, 1 clear, 2 protected
  uint32_t speech_frames = 0, silence_frames = 0, error_frames = 0, concealed_frames = 0, underruns = 0;
  uint16_t buffered_ms = 0, latency_ms = 0;
  uint32_t source_id = 0, destination_id = 0;
  bool group_call = false;
};
// discover has its own tab (the first one) and is also reachable from the DISCOVER button on SCAN. The tab bar has seven entries (layout::kTabCount); kTabView in the dashboard maps a tab to its View.
// follow is reached from SYSTEMS (FOLLOW button), not from a tab: it stays on one channel and shows it in plain words.
enum class View : uint8_t { explore, live, last_heard, systems, signal, setup, discover, follow, count };
enum class Density : uint8_t { discovery_first, analysis_first };
// Scanner state is a presentation snapshot owned by the existing receiver/scan service.
// No scan engine or radio ownership is created by this UI.
enum class ScanPhase : uint8_t { unavailable, idle, settling, scanning, holding, paused, failed };
// What the scanner is working through. window_sweep needs a wideband survey stage that does not exist yet: it is reported
// as unavailable, never faked.
enum class ScanMode : uint8_t { unavailable, channel_list, frequency_range, window_sweep };
// The single status the SCAN screen leads with. Derived only from facts the receiver owner reports; there is no energy
// detector in the decoder chain, so no stage below `scanning` is ever shown without a decoder having said so.
enum class ScanStage : uint8_t { unavailable, ready, scanning, candidate, sync, integrity, identity, hold, paused, error };
constexpr size_t kPlanNameMax = 30;
enum class NxdnChannel : uint8_t { unknown, rdch, rcch, rtch, other };
enum class NxdnTopology : uint8_t { unknown, conventional, type_c, type_d };
struct NxdnFacts {
  NxdnChannel channel = NxdnChannel::unknown;
  NxdnTopology topology = NxdnTopology::unknown;
  bool channel_valid = false, topology_valid = false;
  uint16_t channel_number = 0;
  bool channel_number_valid = false;
  uint32_t cac_crc_valid = 0;
  bool cac_metrics_valid = false;
};
constexpr size_t kScanHits = 4;
struct ScanHit {
  Protocol protocol = Protocol::unknown;
  Evidence evidence = Evidence::none;
  uint32_t frequency_hz = 0;
  bool has_frequency = false;
  uint8_t ran = 0;
  bool ran_valid = false;
  uint8_t colour_code = 0;
  bool colour_code_valid = false;
  uint8_t timeslot = 0;
  bool timeslot_valid = false;
  uint32_t source_id = 0, destination_id = 0;
  bool has_source = false, has_destination = false, group_call = false;
  NxdnChannel nxdn_channel = NxdnChannel::unknown;
  bool nxdn_channel_valid = false;
  uint16_t seen_count = 0;               // times this channel produced this evidence (this table's own count)
  char first_time[12]{}, last_time[12]{};  // receiver-provided clock times; empty = unknown, never guessed
  bool is_new = false;                   // first observation happened during this visit to the dashboard
  bool saved = false;                    // already in the saved scan list
};
constexpr size_t kObservedSystems = 4;
constexpr size_t kTopIds = 3;
struct ObservedSystem {
  Protocol protocol = Protocol::unknown;
  NxdnTopology topology = NxdnTopology::unknown;
  Evidence evidence = Evidence::none;
  uint32_t frequency_hz = 0;
  bool has_frequency = false, topology_valid = false;
  uint8_t ran = 0;
  bool ran_valid = false;
  uint16_t site = 0;
  bool site_valid = false;
  uint8_t colour_code = 0;
  bool colour_code_valid = false;
  uint8_t slots_seen = 0;                // DMR: bit0 TS1, bit1 TS2
  uint32_t heard_count = 0;
  uint16_t talkgroup_count = 0, subscriber_count = 0;
  uint32_t top_talkgroups[kTopIds]{}, top_subscribers[kTopIds]{};   // newest first, identity-validated only
  uint8_t top_talkgroup_n = 0, top_subscriber_n = 0;
  char last_time[12]{};                  // receiver-provided time, empty when unknown
  uint8_t role_flags = 0;                // bit0=ctrl, bit1=voice, bit2=data
  bool has_sys = false;
  uint8_t sys_model = 0;
  uint16_t net_id = 0, site_id = 0;
  uint32_t voice_count = 0;
  uint8_t network_sites = 0;             // >1 when grouped with other sites in the same verified Net ID
  bool suspected_ghost = false;
  static constexpr size_t kSiteSlots = 3;
  uint32_t group_site_hz[kSiteSlots]{};
  uint8_t group_site_role[kSiteSlots]{};
  uint8_t group_site_n = 0;
  char picked[36]{};                     // the user's name for this system, picked from a MATCH report
};
struct ScanStatus {
  ScanPhase phase = ScanPhase::unavailable;
  uint16_t visited = 0, planned = 0;
  uint32_t current_frequency_hz = 0;
  bool current_frequency_valid = false;
  uint32_t validated_hits = 0;
  bool progress_valid = false;
  ScanMode mode = ScanMode::unavailable;
  ScanStage stage = ScanStage::unavailable;
  uint16_t channel_index = 0;            // 1-based position in the plan; 0 = not scanning
  uint32_t passes = 0;
  uint16_t candidates = 0;               // channels that showed sync-level activity but nothing verified
  uint16_t validated = 0;                // channels with integrity- or identity-validated activity
  uint16_t new_this_session = 0;
  char plan_name[kPlanNameMax]{};        // "SAVED LIST" or the range preset name
  uint8_t plan_option = 0, plan_options = 0;
  uint32_t range_start_hz = 0, range_end_hz = 0, range_step_hz = 0;
  uint32_t est_pass_seconds = 0;         // channels x (settle + dwell): an estimate, shown as such
  uint8_t saved_channels = 0, saved_capacity = 0;
};
constexpr size_t kHistory = 32;
struct Heard {
  Protocol protocol = Protocol::unknown;
  Evidence evidence = Evidence::none;
  Origin origin = Origin::live;
  uint32_t frequency_hz = 0;
  uint32_t source_id = 0, destination_id = 0;
  bool has_source = false, has_destination = false, has_time = false;
  uint8_t ran = 0;
  bool ran_valid = false;
  uint8_t colour_code = 0, timeslot = 0;
  bool colour_code_valid = false, timeslot_valid = false, group_call = false;
  char time_utc[12]{}; // time from receiver with known provenance, not guessed host time
  char label[32]{};    // name of destination_id when a file on the SD card has one
  char picked[36]{};   // the user's name for the system heard on this channel (MATCH pick); not persisted here
};
// A Last Heard row can be listened to again when it says where it was heard and what it was.
inline bool can_listen(const Heard& h) { return h.frequency_hz != 0 && h.protocol != Protocol::unknown; }
struct Snapshot {
  uint32_t revision = 0;
  Receiver receiver = Receiver::disconnected;
  Protocol protocol = Protocol::unknown;
  Evidence evidence = Evidence::none;
  Origin origin = Origin::live;
  Audio audio = Audio::unavailable;
  uint32_t frequency_hz = 0, source_id = 0, destination_id = 0;
  bool has_frequency = false, has_source = false, has_destination = false;
  bool group_call = false, is_encrypted = false, encryption_known = false;
  uint8_t colour_code = 0, timeslot = 0, nac_valid = 0, ran = 0;
  bool colour_code_valid = false, timeslot_valid = false, ran_valid = false;
  NxdnFacts nxdn{};
  uint16_t nac = 0;
  char destination_label[32]{};      // a name for destination_id from a file on the SD card (P25 talkgroups); empty = no name known
  char dstar_my[12]{}, dstar_ur[12]{}, dstar_rpt1[12]{}, dstar_rpt2[12]{};
  bool dstar_header_valid = false;
  uint32_t ysf_fich_raw = 0;
  bool ysf_fich_valid = false;
  char ysf_source[11]{}, ysf_destination[11]{};   // from CRC-valid data-channel blocks; empty = not received
  uint32_t sync_count = 0, integrity_frames = 0, fec_corrected = 0;
  uint32_t crc_failures = 0, iq_drops = 0;
  bool diagnostics_valid = false;
  int32_t relative_level_tenths_db = 0;
  bool relative_level_valid = false;
  bool can_save_channel = false, can_scan = false, can_filter = false;
  bool can_follow = false;          // LISTEN / FOLLOW make their own one-channel plan: a receiver is enough
  bool can_hold = false, can_skip = false, scan_on_hold = false;
  ScanStatus scan{};
  uint8_t scan_hit_count = 0;
  ScanHit scan_hits[kScanHits]{};
  bool last_heard_available = false, systems_available = false;
  uint8_t observed_system_count = 0;
  ObservedSystem observed_systems[kObservedSystems]{};
  uint8_t history_count = 0;
  Heard history[kHistory]{};
  // Discovery database totals for the table shown in Systems (live database, or the replay's own RAM-only one).
  bool db_available = false;
  uint16_t db_systems = 0, db_talkgroups = 0, db_subscribers = 0;
  uint16_t systems_hidden = 0;      // of db_systems, how many the Systems filter leaves out of the listed rows
  bool discover_paused = false;     // discovery is running but holding where it is
  VoiceAudioView voice{};
  bool save_speech = false;               // SETUP: record decoded DMR speech to the SD card
  bool can_save_speech = false;           // the app has storage and a settings store for it
  uint16_t speech_files = 0;              // recordings written this visit
  bool save_log = false;                  // SETUP: write every verified event (and DMR data-burst bytes) to the SD card as JSON lines
  uint32_t log_lines = 0;                 // lines logged this visit
  bool p25_follow = true, p25_skip_encrypted = true;   // SETUP: P25 trunk following (grant -> voice channel -> back) and skipping encrypted talkgroups
  uint8_t p25_modulation = 0;             // SETUP: P25 demodulator, 0 AUTO, 1 C4FM, 2 CQPSK
  uint8_t p25_dwell_index = 1;            // SETUP: time on a P25 control channel before the scan list moves on: 0 15 s, 1 30 s, 2 60 s, 3 120 s, 4 never
  char p25_system[40]{};                  // SETUP: name of the active P25 system profile (empty = none installed)
  bool p25_delete_armed = false;          // SETUP: the first tap on DEL arms it, a second tap within a few seconds deletes the active profile
  bool save_iq = false;                   // SETUP (DEV): keep IQ around call-like events
  uint16_t iq_files = 0;
  uint16_t band_mask = 0;                 // SETUP band picker: bit i = built-in band i is part of MY BANDS
  uint16_t band_channels = 0;             // channels in the selected bands
  uint16_t band_minutes = 0;              // rough time for one pass over them, in minutes
  // DISCOVER page: a sweep of the MY BANDS plan. "Found" = channels with integrity-validated activity seen at least 3 times in this run
  // (one or two sightings are candidates: noise decoded as DMR looks like that); saved = added to the saved scan list by SAVE TO LIST.
  bool discover_running = false, discover_can_start = false;
  uint8_t discover_mode = 0;             // 0 none, 1 FAST, 2 DEEP, 3 EXHAUSTIVE
  uint16_t discover_found = 0, discover_candidates = 0, discover_saved = 0, discover_skipped = 0;
  uint16_t discover_voice = 0, discover_ctrl = 0, discover_neighbors = 0;
  // Live channel role & Tier III SYScode (reset on retune; verified over-air only).
  uint8_t live_role_flags = 0;
  bool live_has_sys = false;
  uint8_t live_sys_model = 0;
  uint16_t live_net_id = 0, live_site_id = 0;
  // Wideband survey (the pre-screen): phase 1 = surveying (many channels per tune at the highest loss-free rate), phase 2 = decoding
  // the occupied channels it found, 0 = not running or a plain sweep. Hot = channels clearly above the noise floor (not yet decoded).
  uint8_t discover_phase = 0;
  uint16_t survey_done = 0, survey_total = 0, survey_hot = 0, survey_passes = 0, survey_rate_khz = 0;
  uint32_t survey_center_hz = 0;
  // MONITOR (scan only the discovered systems): the protocol filter (0 all, 1 DMR, 2 NXDN48, 3 NXDN96), how many channels the filter gives, and whether MONITOR is the selected plan.
  uint8_t monitor_proto = 0;
  uint16_t monitor_entries = 0;
  bool monitor_selected = false;
  // FOLLOW (stay on one channel): active = the receiver owner is following it, lost = it stopped and is being restarted. The trace is the
  // receiver's own relative RF level, one value (0..255 over -60..0 dB) every tenth of a second, oldest first: real data, never synthesised.
  bool follow_active = false, follow_lost = false, follow_area_valid = false;
  uint32_t follow_frequency_hz = 0;
  Protocol follow_protocol = Protocol::unknown;
  uint8_t follow_area = 0;
  static constexpr size_t kFollowTrace = 64;
  uint8_t follow_trace[kFollowTrace]{};
  bool rf_trace_on = false;              // the trace is being sampled (a scan or FOLLOW is running); a stopped receiver draws an empty trace
  uint32_t audio_revision = 0;           // moves when the voice panel's content changes; the page revision does not
};
struct UiState {
  View view = View::explore;
  Density density = Density::discovery_first;
  uint8_t system_filter = 0;   // Systems page: SystemFilter
  uint8_t system_sort = 0;     // Systems page: 0 best, 1 newest, 2 most heard, 3 frequency (dv::GroupOrder values)
  uint8_t disc_offset = 0;     // DISCOVER: first of the newest systems shown
  uint8_t history_offset = 0;
  uint8_t selected_history = 0;
  uint8_t selected_scan_hit = 0;
  uint8_t selected_system = 0;
  uint8_t system_offset = 0;   // Systems page: index of the first listed system (newest first), moves in pages of kObservedSystems
  bool info_open = false;      // the (i) help card for the current view is showing instead of the view
  bool discover_pick_mode = false; // DISCOVER: user tapped START DISCOVERY and is choosing FAST / DEEP / EXHAUSTIVE
  uint8_t plan_view = 0;       // SCAN: 0 automatic (the plan picker shows while nothing is scanning and nothing was discovered), 1 picker open, 2 picker closed
  bool keypad_open = false;    // the shared direct-tune number pad is showing (tap a frequency to open it)
  char keypad_entry[12] = {};  // what has been typed so far, in MHz
  uint8_t popup = 0;           // LIVE monitor: 0 none, 1 AUDIO, 2 FILTER, 3 TUNE, 4 OPTIONS (presentation only: the popup replaces the right-hand column)
  bool match_open = false;     // the "match frequencies" report is showing instead of the view
  uint8_t match_used = 0;      // 1 + the report row saved with USE, 0 = none
  const freq_match::Report* match_report = nullptr;   // owned by the app's search; nullptr = the search could not run
};
enum class ActionKind : uint8_t { none, switch_view, selected_history, save_channel, scan, setup_protocol,
                                  toggle_hold, skip_frequency, toggle_density, select_scan_hit,
                                  select_system, page_history, plan_prev, plan_next, set_listen, toggle_save_speech, toggle_band, toggle_save_iq, page_systems,
                                  open_discover, close_discover, discover_start, discover_stop, discover_save, monitor_filter,
                                  follow_system, follow_stop, toggle_log_data, toggle_info, toggle_p25_follow, toggle_p25_skip_encrypted, import_p25_channels, next_p25_system, import_p25_profile, delete_p25_profile, cycle_p25_dwell, cycle_p25_modulation, toggle_popup, toggle_discover_picker, toggle_plan, open_keypad, tune_frequency, toggle_match, use_match,
                                  cycle_system_filter, cycle_system_sort, page_discover, discover_pause, follow_history };
// The Systems page filter. The mask has bit n set for Protocol value n.
constexpr uint8_t kSystemFilterCount = 5, kSystemSortCount = 4;
inline const char* system_filter_name(uint8_t f) {
  constexpr const char* names[kSystemFilterCount] = {"ALL", "DMR", "P25", "NXDN", "OTHER"};
  return names[f < kSystemFilterCount ? f : 0];
}
inline const char* system_sort_name(uint8_t v) {
  constexpr const char* names[kSystemSortCount] = {"BEST", "NEWEST", "HEARD", "FREQ"};
  return names[v < kSystemSortCount ? v : 0];
}
inline uint32_t system_filter_mask(uint8_t f) {
  const auto bit = [](Protocol p) { return 1u << static_cast<unsigned>(p); };
  switch (f) {
    case 1: return bit(Protocol::dmr);
    case 2: return bit(Protocol::p25_phase1) | bit(Protocol::p25_phase2);
    case 3: return bit(Protocol::nxdn48) | bit(Protocol::nxdn96);
    case 4: return bit(Protocol::dstar) | bit(Protocol::ysf);
    default: return 0xFFFFFFFFu;
  }
}
inline constexpr uint8_t kBandToggleAll = 0xFE;
inline constexpr uint8_t kBandToggleNone = 0xFF;
// Why a control is unavailable, in words the screen can show. `none` = the control is usable.
enum class Disabled : uint8_t { none, no_receiver, no_plan, not_scanning, no_signal_selected, not_verified, already_saved,
                                list_full, no_storage, scan_running, single_plan, no_frequency };
struct ActionState { bool enabled = false; Disabled reason = Disabled::none; };
struct Action { ActionKind kind = ActionKind::none; uint8_t value = 0; uint32_t arg = 0; };   // arg: a frequency in Hz for tune_frequency
const char* protocol_name(Protocol p);
const char* receiver_name(Receiver r);
const char* evidence_name(Evidence e);
const char* origin_name(Origin o);
const char* scan_phase_name(ScanPhase p);
const char* audio_name(Audio a);
const char* nxdn_channel_name(NxdnChannel c);
const char* nxdn_topology_name(NxdnTopology t);
// UI-only actions mutate the local presentation state; radio actions are returned to the
// existing receiver owner by the caller. No action here can retune or own USB.
bool apply_ui_action(UiState& ui, Action action, const Snapshot& snapshot);
// Compile-time product truth matrix: not inferred from a demonstration fixture.
const char* integration_name(Protocol p);
// Do not show metadata unless its field-level validity and event confidence suffice.
bool trusted_identity(const Snapshot& s);
// SCAN: whether the right-hand card shows the plan picker (SELECT SCAN PLAN) instead of the discovered signals.
bool plan_picker_shown(const Snapshot& s, const UiState& u);
// Single source of truth for whether a SCAN control is usable (the renderer draws it and the touch handler honours it).
ActionState action_state(ActionKind kind, const Snapshot& s, const UiState& u);
const char* disabled_text(Disabled d);
const char* scan_stage_name(ScanStage s);
const char* scan_mode_name(ScanMode m);
const char* voice_phase_name(VoicePhase p);
const char* listen_mode_name(ListenMode m);
}
