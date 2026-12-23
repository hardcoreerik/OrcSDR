#include "digital_voice_app.hpp"

#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "digital_voice_dashboard_surface.hpp"
#if ORCSDR_BOARD_COREP4X
#include "digital_voice_compact.hpp"
#endif
#include "freq_match_service.hpp"
#include "freq_match_view.hpp"
#include "../core/picked_names.hpp"
#include "digital_voice_live_common.hpp"
#include "dv_auto_rotation.hpp"
#include "dv_bandplan.hpp"
#include "dv_discovery_bridge.hpp"
#include "dv_last_heard.hpp"
#include "dv_radio.hpp"
#include "dv_rf_quiet.hpp"
#include "dv_spectrum.hpp"
#include "p25_decoder_core.hpp"
#include "dv_names.hpp"
#include "dv_p25.hpp"
#include "dv_p25p2.hpp"
#include "dv_p25_follow.hpp"
#include "dv_sites_csv.hpp"
#include "freq_keypad.hpp"
#include "dv_scanner.hpp"
#include "dv_survey.hpp"
#include "dv_capture.hpp"
#include "dv_event_log.hpp"
#include "dv_voice_service.hpp"
#include "dv_settle_probe.hpp"
#include "dv_window_judge.hpp"
#include "dv_window_probe.hpp"
#include "dv_window_reuse.hpp"
#include "receiver_location.hpp"
#include "rf_database.hpp"
#include "screen_controller.hpp"

namespace orcsdr::digital_voice_app {
namespace {
using namespace digital_voice_ui;
#if ORCSDR_BOARD_COREP4X
using Surface = SurfaceCompact;   // 480x480: the same calls, drawn as the 480x480 dashboard
#endif

// Everything lives in PSRAM for the lifetime of a visit: the Tab5 internal boot pool is nearly full.
struct State {
  // DISCOVER: channels with integrity-validated activity seen during the current discovery run (frequency + protocol + sightings).
  static constexpr uint8_t kDiscMax = 64, kDiscFound = 3;      // a channel is "found" after 3 sightings; fewer are candidates
  bool disc_running = false;
  bool disc_paused = false;                     // DISCOVER > PAUSE: nothing tunes until RESUME
  uint8_t disc_n = 0;
  uint32_t disc_hz[kDiscMax]{};
  uint8_t disc_proto[kDiscMax]{}, disc_seen[kDiscMax]{}, disc_role_flags[kDiscMax]{};
  bool disc_ghost[kDiscMax]{};
  uint16_t disc_saved = 0, disc_skipped = 0, disc_neighbors = 0;
  dv::MbcTracker mbc_tracker{};
  uint8_t live_role_flags = 0;
  bool live_has_sys = false;
  uint8_t live_sys_model = 0;
  uint16_t live_net_id = 0, live_site_id = 0;
  uint32_t live_ctrl_since_ms = 0;
  // Wideband pre-screen: phase 1 = survey the picked bands, 2 = decode the occupied channels in batches, 0 = off (or a plain sweep).
  uint8_t disc_phase = 0, disc_mode = 0, sv_rate_idx = 0;
  uint16_t hot_n = 0, hot_at = 0, batch_base = 0;
  uint32_t disc_passes_done = 0;
  static constexpr size_t kNonDvCap = 256;
  uint32_t non_dv_hz[kNonDvCap]{};
  uint8_t non_dv_misses[kNonDvCap]{};      // consecutive wideband-DISCOVER visits with 0 DV sync/events
  uint8_t non_dv_cool[kNonDvCap]{};        // survey passes remaining to skip (re-tested when it reaches 0)
  uint16_t non_dv_n = 0;
  bool visit_had_dv = false;
  uint32_t last_disc_hz = 0;
  dv::RfQuiet rf_quiet;                    // noise floors for the fast RF-gated skip (dv_rf_quiet.hpp)
  uint32_t follow_group_hz[16]{};
  uint8_t follow_group_mask[16]{};
  uint8_t follow_group_n = 0;
  bool sv_rate_held = false, sv_failed = false;
  uint32_t survey_passes = 0;
  dv_survey::Work* sv_work = nullptr;       // PSRAM, allocated on the first survey of a visit
  dv_survey::Survey survey;
  uint32_t hot_hz[dv_survey::kMaxHot]{};
  // DEVELOPMENT capture (RTL_DV CAPTURE): the live IQ stream to the card for offline analysis. Off unless asked for by command.
  uint8_t cap_phase = 0;                    // 0 off, 1 tuning/settling, 2 recording, 3 writing the sidecar
  bool cap_saving = false;
  uint32_t cap_settle_until = 0, cap_center = 0, cap_rate = 0, cap_seconds = 0;
  uint8_t* cap_mem = nullptr;               // PSRAM, 10 MB, allocated on the first capture of a visit
  dv_capture::Capture cap;
  char cap_json[4096];
  // MONITOR: scan only the systems the discovery database has seen. Filter: protocol (0 any, 1 DMR, 2 NXDN48, 3 NXDN96) and colour code / RAN (255 any).
  uint8_t mon_proto = 0, mon_cc = 255;
  uint16_t mon_min_hits = 1;          // systems heard fewer times than this are left out (default: none; the list is ordered by hits so the weakest fall off the 16-channel cap)
  uint32_t filled_list_key = 0;                // which list (page, filter, sort) the system rows were last filled for
  bool background = false;          // the screen is hidden but the receiver, scanner and speech are still running
  Surface surface;
  Snapshot snapshot;
  live_monitor::PlotData plot{};
  // Who is licensed on the tuned frequency (FCC or SD list): a suggestion, shown apart from what was received.
  uint32_t licence_hz = 0, licence_county = 0;
  char licence[36]{};
  char licence_source[24]{};
  // Names the user picked from MATCH reports, and the P25 system last identified (so a pick covers its voice channels).
  picked_names::Table picks;
  picked_names::Channel match_channel{};       // what the open report was searched for
  uint32_t sys_hz = 0, sys_wacn = 0;
  uint16_t sys_id = 0;
  bool picks_dirty = false, picks_saving = false;
  uint32_t picks_next_ms = 0;
  dv_spectrum::Frame spec{};                   // the newest spectrum frame (PSRAM, with the rest of State)
  dv::Scanner scanner;
  uint32_t last_loss_events = 0;
  uint32_t last_epoch = 0;
  uint32_t last_hold_count = 0;
  bool have_call = false;           // snapshot's live call fields belong to the CURRENT channel visit
  uint32_t call_epoch = 0;
  uint32_t actions_applied = 0;
  bool replaying = false;           // a recorded file is being fed through the decoders (events are labelled REPLAY)
  bool replay_done = false;
  uint32_t replay_start_ms = 0;
  uint64_t replay_fed = 0;          // bytes fed so far
  uint8_t replay_buf[16384];
  uint8_t plan_mask[dv::kMaxScanChannels]{};   // per plan entry: decoders to run (0 = auto: rotate within the dwell)
  uint32_t saved_hz[dv::kMaxScanChannels]{};   // the saved channel list (persisted as the `dv_plan` setting)
  uint8_t saved_mask[dv::kMaxScanChannels]{};
  uint8_t saved_n = 0;
  uint8_t plan_option = 0;                     // 0 = saved list, 1..kBandPresetCount = a band preset, then MY BANDS, then the custom range
  uint16_t band_mask = 0x0012;                 // MY BANDS: bit i = built-in band i. Default VHF business + UHF business; persisted as dv_bands
  uint32_t custom_start = 0, custom_step = 0;  // RTL_DV RANGE; 0 = none
  size_t custom_count = 0;
  // Session ledger of channels that showed activity: what the SCAN counters report (the Last Heard list holds only the newest few).
  uint32_t led_hz[64]{};
  uint8_t led_proto[64]{}, led_level[64]{};    // level 1 = sync only, 2 = integrity, 3 = identity
  bool led_new[64]{};
  uint8_t led_n = 0;
  uint16_t led_seen[64]{};                     // times each ledger channel was noted (saturating)
  // Channels where speech frames were decoded this session (not saved): MONITOR visits them twice per round.
  uint32_t voice_hz[4]{};
  uint8_t voice_n = 0;
  uint32_t voice_last_speech = 0;
  // FOLLOW: stay on one channel (SYSTEMS > FOLLOW, or RTL_DV FOLLOW <hz>). The scan that was running comes back when it ends.
  bool follow_on = false, follow_lost = false, follow_resume = false, follow_area_valid = false;
  uint32_t follow_hz = 0, follow_retry_ms = 0, follow_trace_ms = 0;
  uint8_t follow_proto = 0, follow_area = 0;
  uint8_t follow_trace[Snapshot::kFollowTrace]{};
  // Repaint cost per view (this visit): count, total, worst, and how many took 100 ms or more. RTL_DV RENDER prints it, RTL_DV RENDER RESET clears it.
  uint32_t rv_n[8]{}, rv_max[8]{}, rv_slow[8]{};
  uint32_t tick_n = 0, tick_last_ms = 0, tick_gap_max_ms = 0, tick_slow = 0, tick_busy_max_us = 0;
  uint32_t tick_sec_max_us[10]{};
  // The last 12 ticks that took 100 ms or more: when (ms), then the time of each part (speech save, candidates, persistence, scanner, refresh, draw), in ms.
  uint32_t slow_ring[12][7]{};
  uint8_t slow_head = 0;   // worst time of each part of tick(): speech save, candidates, persistence, scanner, refresh, draw   // how often the main loop reaches this screen
  uint64_t rv_total[8]{};
  uint32_t led_utc[64]{};                      // UTC of the last note, 0 = clock not valid
  // Candidate log: the ledger written to /orcsdr/logs/dv_cand_<utc>.csv (one file per session, never overwritten by a later one) so sync-level findings survive a restart.
  bool cand_dirty = false, cand_saving = false;
  uint32_t cand_last_ms = 0, cand_saves = 0, cand_failures = 0, cand_session_utc = 0;
  bool visit_sync_logged = false, visit_counted = false;
  uint32_t base_dmr = 0, base_n48 = 0, base_n96 = 0;      // decoder counters when the current channel visit began
  uint8_t mask_override = 0;                   // RTL_DV MASK: forces one mask on every channel
  bool window_reuse = false;                   // RTL_DV REUSE: range sweeps select captured channels without a retune
  bool window_judge = false;                   // RTL_DV REUSE JUDGE: and pass channels the window's spectrum shows quiet
  dv::AutoRotation rotation;                   // which decoder set an AUTO channel is on
  dv_p25_follow::Follower p25f;                // P25 trunk following (control channel -> grant's voice channel -> back)
  dv_p25p2::Assignment p25_tdma{};             // the system identity and logical channel of a followed Phase 2 call
  bool rot_pinned = false;                     // true while on a P25 control channel: the decoder rotation stays on P25 so sync is not reset every 300 ms
  char p25_system[40] = {};                    // name of the active P25 system profile
  bool p25_delete_armed = false;               // SETUP DEL: armed by the first tap
  uint32_t p25_delete_until_ms = 0;
  bool p25_follow = true, p25_skip_enc = true;  // SETUP: P25 trunk following and skipping encrypted talkgroups (persisted as "dv_p25")
  uint8_t p25_mod = 0;                         // SETUP: 0 AUTO, 1 C4FM, 2 CQPSK
  uint8_t p25_dwell_index = 1;                 // SETUP: control channel dwell, see kP25DwellMs
  uint32_t p25_visit_ms = 0;                   // when the receiver settled on the current P25 control channel (the scan moves on after kP25ControlDwellMs)
  uint32_t p25_follow_calls_seen = 0;
  dv::Discovery db;                  // persistent: live observations only (what the Tab5's own receiver validated)
  dv::Discovery replay_db;           // RAM only: recorded-IQ replays never touch the persistent database
  bool show_replay_db = false;       // the newest event came from a replay (and is not being learned)
  bool learn_replay = false;         // RTL_DV DB LEARN_REPLAY ON: the owner chose to let recorded captures feed the persistent database
  uint32_t db_saved_revision = 0, db_saved_structure = 0, db_last_save_ms = 0, db_saves = 0, db_save_failures = 0;
  bool persist_blocked = false;      // a save from the last visit never finished: leave its buffers and files alone
  bool db_saving = false;
  bool rec_saving = false;           // a speech recording or IQ capture is being written by the shared SD writer
  // Data log (SETUP > LOG DATA): verified events as JSON lines, in numbered segments through the shared writer. Two 32 KiB PSRAM buffers.
  dv_event_log::Log elog;
  char* elog_a = nullptr; char* elog_b = nullptr;
  bool log_on = false, log_saving = false;
  bool rec_is_iq = false;            // which of the two
  uint16_t iq_files = 0;
  uint16_t speech_files = 0;
  bool have_identity = false;        // the current-activity fields hold an identity-validated call (kept over later control bursts)
  uint32_t last_identity_ms = 0, identity_freq = 0;
  bool voice_upgrade_pending = false;  // pending ID-unknown row for the currently active confirmed voice call
  uint32_t voice_confirmed_epoch = 0, voice_confirmed_hz = 0;
  bool heard_dirty = false, heard_saving = false;
  uint32_t heard_last_save_ms = 0, heard_saves = 0, heard_save_failures = 0;
};
constexpr uint32_t kIdentityStickyMs = 15000;
void service_persistence(State& st, bool final_flush);
char* g_heard_buf = nullptr;
void service_last_heard(State& st, bool final_flush);
void service_candidates(State& st, bool final_flush);
char* g_persist = nullptr;           // SD write buffer: allocated once in PSRAM and never freed (the writer may still read it)
char* g_picks_buf = nullptr;         // the same for the picked names
constexpr char kPicksPath[] = "/orcsdr/dv_picked.csv";
State* g_state = nullptr;
Hooks g_hooks{};
uint32_t g_open_failed = 0, g_unapplied_actions = 0, g_repaints = 0, g_painted_revision = 0;
uint64_t g_render_us_total = 0;                 // time spent in Surface::update when it drew something (UI task), from the micros hook
uint32_t g_render_n = 0, g_render_us_max = 0;
uint32_t g_spec_drop[8] = {}, g_spec_drop_ms = 0, g_spec_age_max = 0, g_spec_read_fail = 0;
bool g_spec_read_ok = false;   // valid -> invalid spectrum transitions by reason (see refresh_plot), time of the last one

uint32_t now() { return g_hooks.now_ms ? g_hooks.now_ms() : 0; }
bool overlay() { return g_hooks.overlay_open && g_hooks.overlay_open(); }

bool ensure_state() {
  if (g_state) return true;
  void* mem = heap_caps_calloc(1, sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!mem) return false;
  g_state = new (mem) State();
  return true;
}
void free_state() {
  if (!g_state) return;
  g_state->~State();
  heap_caps_free(g_state);
  g_state = nullptr;
}

void start_voice_service() {
  dv_voice_service::Hooks h;
  h.audio_out = g_hooks.audio_out;
#if ORCSDR_NXDN_BENCH_VOICE
  h.discard_speaker_audio = g_hooks.discard_speaker_audio;
#endif
  h.audio_allowed = g_hooks.audio_allowed;
  h.audio_path_ready = g_hooks.audio_path_ready;
  h.set_exclusive = g_hooks.audio_exclusive;
  h.now_ms = g_hooks.now_ms;
  h.utc_epoch = g_hooks.utc_epoch;
  dv_voice_service::fill_platform_hooks(h);   // pump task on core 1, PSRAM stack
  dv_voice_service::install(h);
  if (g_hooks.flag_load) { dv_voice_service::set_save_speech(g_hooks.flag_load("dv_rec")); dv_radio::iq_set_enabled(g_hooks.flag_load("dv_iq")); g_state->log_on = g_hooks.flag_load("dv_log"); }   // off unless the owner turned it on
  (void)dv_voice_service::start();            // false = no memory: the LIVE page then says AUDIO UNAVAILABLE
}

VoicePhase voice_phase_of(dv_voice::Phase p) {
  switch (p) {
    case dv_voice::Phase::listening: return VoicePhase::listening;
    case dv_voice::Phase::acquiring: return VoicePhase::acquiring;
    case dv_voice::Phase::buffering: return VoicePhase::buffering;
    case dv_voice::Phase::decoding: return VoicePhase::decoding;
    case dv_voice::Phase::silence_frame: return VoicePhase::silence_frame;
    case dv_voice::Phase::degraded: return VoicePhase::degraded;
    case dv_voice::Phase::call_ended: return VoicePhase::call_ended;
    case dv_voice::Phase::protected_voice: return VoicePhase::protected_voice;
    case dv_voice::Phase::privacy_unknown: return VoicePhase::privacy_unknown;
    case dv_voice::Phase::muted: return VoicePhase::muted;
    default: return VoicePhase::unavailable;
  }
}

// Voice panel facts for the LIVE page. Quantised so the panel repaints only when something visible changed.
void refresh_voice(Snapshot& s, const dv_voice_service::Published& p) {
  VoiceAudioView v;
  v.available = p.running;
  v.phase = p.running ? voice_phase_of(p.engine.phase) : VoicePhase::unavailable;
  v.listen = static_cast<ListenMode>(static_cast<uint8_t>(p.engine.listen));
  v.active_slot = p.engine.active_slot;
  const int rms = p.engine.stats.rms_last;
  v.level = static_cast<uint8_t>(rms <= 0 ? 0 : rms >= 5600 ? 8 : rms / 700 + 1);
  if (v.phase != VoicePhase::decoding && v.phase != VoicePhase::degraded) v.level = 0;
  v.privacy_ts1 = p.engine.privacy[1]; v.privacy_ts2 = p.engine.privacy[2];
  v.speech_frames = static_cast<uint32_t>(p.engine.stats.frames_speech);
  v.silence_frames = static_cast<uint32_t>(p.engine.stats.frames_silence);
  v.error_frames = static_cast<uint32_t>(p.engine.stats.frames_error);
  v.concealed_frames = static_cast<uint32_t>(p.engine.stats.frames_concealed);
  v.underruns = static_cast<uint32_t>(p.engine.stats.underruns);
  v.buffered_ms = static_cast<uint16_t>(p.engine.stats.buffered_ms / 20u * 20u);
  v.latency_ms = static_cast<uint16_t>(p.engine.stats.latency_ms_last);
  v.source_id = p.engine.source_id; v.destination_id = p.engine.destination_id; v.group_call = p.engine.group_call;
  const VoiceAudioView& o = s.voice;
  if (v.available != o.available || v.phase != o.phase || v.listen != o.listen || v.active_slot != o.active_slot ||
      v.level != o.level || v.privacy_ts1 != o.privacy_ts1 || v.privacy_ts2 != o.privacy_ts2 ||
      v.speech_frames != o.speech_frames || v.silence_frames != o.silence_frames || v.error_frames != o.error_frames ||
      v.buffered_ms != o.buffered_ms || v.source_id != o.source_id || v.destination_id != o.destination_id) {
    s.voice = v;
    ++s.audio_revision;
  }
}

picked_names::Channel channel_of(const State& st, uint32_t hz) {
  picked_names::Channel c;
  c.freq_hz = hz;
  const bool followed = st.p25f.phase() == dv_p25_follow::Phase::voice && st.p25f.control_hz() == st.sys_hz &&
                        st.p25f.voice_hz() == hz;
  if (hz && (hz == st.sys_hz || followed)) { c.wacn = st.sys_wacn; c.sysid = st.sys_id; }
  return c;
}

// Puts the picked names on the Systems and Last Heard rows, and remembers new channels of a picked system.
void apply_picks(State& st) {
  if (st.p25f.phase() == dv_p25_follow::Phase::voice && st.picks.note(channel_of(st, st.p25f.voice_hz()))) st.picks_dirty = true;
  if (st.sys_hz && st.picks.note(channel_of(st, st.sys_hz))) st.picks_dirty = true;
  Snapshot& s = st.snapshot;
  bool changed = false;
  auto set = [&](char (&out)[36], uint32_t hz) {
    const char* name = hz ? st.picks.find(channel_of(st, hz)) : nullptr;
    if (std::strcmp(out, name ? name : "") != 0) { std::snprintf(out, sizeof(out), "%s", name ? name : ""); changed = true; }
  };
  for (size_t i = 0; i < s.history_count && i < kHistory; ++i) set(s.history[i].picked, s.history[i].frequency_hz);
  for (size_t i = 0; i < s.observed_system_count && i < kObservedSystems; ++i)
    set(s.observed_systems[i].picked, s.observed_systems[i].has_frequency ? s.observed_systems[i].frequency_hz : 0u);
  if (changed) ++s.revision;
}

// The picked names go to the card through the shared background writer, one job at a time like every other file here.
void service_picks(State& st) {
  if (!g_hooks.file_save || !g_hooks.file_save_result) return;
  if (st.picks_saving) {
    const int r = g_hooks.file_save_result();
    if (r == 0) return;
    st.picks_saving = false;
    if (r != 1) { st.picks_dirty = true; st.picks_next_ms = now() + 10000u; }
    return;
  }
  if (!st.picks_dirty || st.persist_blocked || static_cast<int32_t>(now() - st.picks_next_ms) < 0) return;
  if (st.db_saving || st.rec_saving || st.cand_saving || st.heard_saving || st.log_saving || st.cap_saving || st.cap_phase) return;
  if (!g_picks_buf) g_picks_buf = static_cast<char*>(heap_caps_malloc(picked_names::kFileBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_picks_buf) return;
  const size_t n = st.picks.serialize(g_picks_buf, picked_names::kFileBytes);
  if (n && g_hooks.file_save(kPicksPath, nullptr, 0, g_picks_buf, n)) { st.picks_saving = true; st.picks_dirty = false; }
  else st.picks_next_ms = now() + 10000u;       // no card, or the writer is busy: not asked again on every tick
}

// Looks the licence up only when the frequency or the receiver's county changes. The window is the tight
// match tolerance, so a neighbouring channel is never named.
void refresh_licence(State& st, uint32_t hz) {
  const auto loc = orcsdr::receiver_location::snapshot();
  if (hz == st.licence_hz && loc.county_fips == st.licence_county) return;
  st.licence_hz = 0;
  st.licence[0] = st.licence_source[0] = '\0';
  if (!orcsdr::rf_db::ensure_builtin_loaded()) return;   // not remembered: a later event asks again
  st.licence_hz = hz;
  st.licence_county = loc.county_fips;
  orcsdr::rf_db::Match m{};
  if (!orcsdr::rf_db::lookup_by_freq(hz, loc.state_fips, loc.county_fips,
                                     orcsdr::freq_match::exact_tolerance_hz(orcsdr::freq_match::Context::land_mobile, hz), &m))
    return;
  std::snprintf(st.licence, sizeof(st.licence), "%.35s", m.entity_name[0] ? m.entity_name : m.callsign);
  std::snprintf(st.licence_source, sizeof(st.licence_source), "%s", orcsdr::rf_db::source_label(m.source));
}

void refresh_plot(State& st, const dv_radio::Status& rs, const dv_radio::SignalDiag& sd,
                  const dv_voice_service::Published& vp) {
  live_monitor::PlotData& pd = st.plot;
  const uint32_t t = now();
  pd.epoch = rs.epoch;
  pd.now_ms = t;
  // Anything without a producer (calibrated RSSI, directory hints) stays explicitly invalid. The spectrum has one: dv_spectrum.
  pd.spectrum_valid = false;
  pd.rssi = {false, 0};
  pd.directory_valid = false;

  const bool run = rs.running && (st.scanner.active() || st.follow_on || st.disc_running || st.replaying);
  uint32_t tuned = 0;
  if (run && live_common::tuned_frequency(st.snapshot, &tuned) && tuned) {
    refresh_licence(st, tuned);
    const char* picked = st.picks.find(channel_of(st, tuned));
    if (picked) {
      pd.directory_valid = true;
      pd.directory_epoch = pd.epoch;
      pd.directory_hz = tuned;
      std::snprintf(pd.directory_hint, sizeof(pd.directory_hint), "%s", picked);
      std::snprintf(pd.directory_source, sizeof(pd.directory_source), "YOUR PICK");
    } else if (st.licence[0]) {
      pd.directory_valid = true;
      pd.directory_epoch = pd.epoch;
      pd.directory_hz = tuned;
      std::snprintf(pd.directory_hint, sizeof(pd.directory_hint), "%s", st.licence);
      std::snprintf(pd.directory_source, sizeof(pd.directory_source), "%s", st.licence_source);
    }
  }
  const bool diag_fresh = run && sd.epoch == rs.epoch && sd.updated_ms != 0 &&
                          static_cast<uint32_t>(t - sd.updated_ms) <= 500u;
  const bool dmr_fresh = diag_fresh && (sd.dmr_locked || sd.dev_valid || sd.snr_valid);
  const bool voice_ber_fresh = run && vp.running && vp.engine.stats.ber_valid &&
                               vp.engine.stats.ber_updated_ms != 0 &&
                               static_cast<uint32_t>(t - vp.engine.stats.ber_updated_ms) <= 1500u &&
                               (st.snapshot.protocol == Protocol::dmr || sd.dmr_locked);
  const bool data_ber_fresh = run && sd.ber_valid && sd.epoch == rs.epoch &&
                              sd.ber_updated_ms != 0 &&
                              static_cast<uint32_t>(t - sd.ber_updated_ms) <= 2000u;

  // The spectrum analyser only runs while a screen that shows it (LIVE or SIGNAL) is up and the receiver is running; it is handed back otherwise.
  {
    const View vw = st.surface.state().view;
    dv_spectrum::set_active(rs.running && (vw == View::live || vw == View::signal) && st.surface.active());
  }
  pd.channel_hz = rs.channel_hz;
  pd.p25_valid = false;
  if (run && (rs.mask & dv_radio::kMaskP25)) {                    // P25 receiver health for the SIGNAL diagnostics
    const p25core::Snapshot sn = dv_p25::snapshot();
    pd.p25_valid = true;
    pd.p25_sync = sn.frame_sync;
    pd.p25_cqpsk = sn.selected_modulation == p25core::Modulation::cqpsk;
    pd.p25_lock_permille = static_cast<uint16_t>(std::clamp(sn.lock_quality_percent * 10.0f, 0.0f, 1000.0f));
    pd.p25_rate_x10 = static_cast<uint16_t>(std::clamp(sn.decode_rate_hz * 10.0f, 0.0f, 65535.0f));
    pd.p25_tsbk_good = sn.tsbk_good; pd.p25_tsbk_failed = sn.tsbk_failed; pd.p25_nid_good = sn.nid_good;
  }
  pd.cfo = (dmr_fresh && sd.dev_valid) ? live_monitor::Metric{true, sd.cfo_tenths_hz} : live_monitor::Metric{false, 0};
  uint32_t spec_why = 0;                          // diagnostics: why the spectrum is not valid right now (0 = valid)
  if (!run) spec_why = rs.running ? 1 : 2;       // 1: nothing scanning/following, 2: receiver not running
  else if (!dv_spectrum::active()) spec_why = 3;
  else if (rs.channel_hz == 0) spec_why = 4;
  if (run && dv_spectrum::active() && rs.channel_hz != 0) {
    dv_spectrum::Frame& f = st.spec;
    // The spectrum belongs to the channel, not to the decoder epoch: a decoder reset does not restart the waterfall.
    // A read can fail while the analyser is in the middle of writing a frame (it runs on the other core): keep the last good frame then.
    // Treating that as "no spectrum" restarted the waterfall.
    const bool got = dv_spectrum::read(&f);
    if (got) g_spec_read_ok = true; else ++g_spec_read_fail;
    if ((got || f.seq != 0) && f.channel_hz == rs.channel_hz && static_cast<int32_t>(t - f.t_ms) <= 8000) {   // signed: the analyser may stamp a frame just after t was taken
      pd.spectrum_valid = true;
      if (static_cast<int32_t>(t - f.t_ms) > static_cast<int32_t>(g_spec_age_max)) g_spec_age_max = static_cast<uint32_t>(t - f.t_ms);
      pd.spectrum_epoch = rs.epoch;
      pd.spectrum_ms = f.t_ms;
      pd.spectrum_seq = f.seq;
      pd.center_hz = f.center_hz;
      pd.span_hz = f.span_hz;
      pd.calibrated_dbm = false;                  // dBFS of the 8-bit samples: relative, not dBm at the antenna
      pd.floor = -950;
      pd.ceiling = -150;
      for (size_t i = 0; i < live_monitor::bins; ++i) {   // the LIVE monitor's compact trace: max over the source bins of each of its 141
        const size_t first = i * dv_spectrum::kBins / live_monitor::bins;
        const size_t last = std::max(first + 1, (i + 1) * dv_spectrum::kBins / live_monitor::bins);
        int16_t best = dv_spectrum::kFloorTenths;
        for (size_t k = first; k < last && k < dv_spectrum::kBins; ++k) best = std::max(best, f.live[k]);
        pd.power[i] = best;
      }
      for (size_t i = 0; i < live_monitor::hi_bins; ++i) { pd.spec_live[i] = f.live[i]; pd.spec_avg[i] = f.avg[i]; pd.spec_peak[i] = f.peak[i]; }
      pd.noise_tenths = f.noise_tenths;
      pd.strongest_tenths = f.strongest_tenths;
      pd.strongest_offset_hz = f.strongest_offset_hz;
      pd.rbw_hz = f.rbw_hz;
      pd.clip_permille = f.clip_permille;
      pd.iq_count = f.iq_count;
      for (size_t i = 0; i < live_monitor::iq_points; ++i) { pd.iq_i[i] = f.iq_i[i]; pd.iq_q[i] = f.iq_q[i]; }
    } else {
      spec_why = !f.seq ? 5 : f.channel_hz != rs.channel_hz ? 6 : 7;   // 5: no frame yet / read failed, 6: frame is for another channel, 7: frame older than 1.5 s
    }
  }
  {
    static bool was_valid = false;
    if (was_valid && !pd.spectrum_valid) { ++g_spec_drop[spec_why < 8 ? spec_why : 7]; g_spec_drop_ms = t; }
    was_valid = pd.spectrum_valid;
  }
  if (dmr_fresh && sd.dev_valid) {
    pd.dev = {true, sd.dev_tenths_hz};
  } else if (diag_fresh && sd.disc_valid && sd.disc_rms_tenths_hz > 0) {
    pd.dev = {true, sd.disc_rms_tenths_hz};
  } else {
    pd.dev = {false, 0};
  }
  pd.snr = (dmr_fresh && sd.snr_valid) ? live_monitor::Metric{true, sd.snr_tenths_db}
                                       : live_monitor::Metric{false, 0};
  if (voice_ber_fresh) {
    pd.ber = {true, static_cast<int32_t>(vp.engine.stats.ber_tenths_pct)};
  } else if (data_ber_fresh) {
    pd.ber = {true, sd.ber_tenths_pct};
  } else {
    pd.ber = {false, 0};
  }
  if (pd.dev.valid || pd.snr.valid || pd.ber.valid) {
    pd.metric_epoch = rs.epoch;
    pd.metric_ms = t;
  } else {
    pd.metric_epoch = 0;
    pd.metric_ms = 0;
  }

  if (diag_fresh && sd.symbols_valid && !sd.disc_valid && sd.symbol_count > 0u) {
    pd.symbol_valid = true;
    pd.symbol_epoch = sd.epoch;
    pd.symbol_ms = sd.updated_ms;
    pd.symbol_seq = sd.symbol_seq;
    pd.symbol_protocol = Protocol::dmr;
    pd.extent_hz = sd.symbol_extent_hz;
    pd.symbol_count = std::min<uint8_t>(sd.symbol_count, static_cast<uint8_t>(live_monitor::points));
    pd.reference_count = 4;
    for (uint8_t i = 0; i < pd.symbol_count; ++i) pd.deviation[i] = sd.symbols[i];
    for (uint8_t i = 0; i < 4u; ++i) pd.reference[i] = sd.reference[i];
  } else if (diag_fresh && sd.symbols_valid && sd.disc_valid && sd.symbol_count > 0u) {
    pd.symbol_valid = true;
    pd.symbol_epoch = sd.epoch;
    pd.symbol_ms = sd.updated_ms;
    pd.symbol_seq = sd.symbol_seq;
    pd.symbol_protocol = Protocol::unknown;   // unclassified live RF FM discriminator baseline
    pd.extent_hz = sd.symbol_extent_hz;
    pd.symbol_count = std::min<uint8_t>(sd.symbol_count, static_cast<uint8_t>(live_monitor::points));
    pd.reference_count = 0;
    for (uint8_t i = 0; i < pd.symbol_count; ++i) pd.deviation[i] = sd.symbols[i];
  } else {
    pd.symbol_valid = false;
    pd.symbol_count = 0;
    pd.reference_count = 0;
  }
}

// The shared direct-tune number pad (the one FM, AM and Home use), offered to the dashboard through two small wrappers.
void keypad_draw(const char* title, const char* hint, const char* unit, const char* entry) {
#if ORCSDR_BOARD_COREP4X
  freq_keypad::draw(cui::kHeaderH, 0x0000, title, hint, unit, entry);
#else
  freq_keypad::draw(104, 0x0000, title, hint, unit, entry);
#endif
}
int keypad_touch(int x, int y, char* entry, size_t n) {
  switch (freq_keypad::handle_touch(x, y, entry, n)) {
    case freq_keypad::Result::changed: return 1;
    case freq_keypad::Result::cancelled: return 2;
    case freq_keypad::Result::submitted: return 3;
    default: return 0;
  }
}
const KeypadOps g_keypad_ops{keypad_draw, keypad_touch};

void install_radio_hooks() {
  dv_radio::Hooks h;
  h.device_ready = g_hooks.receiver_ready;
  h.tune = g_hooks.tune;
  h.release = g_hooks.release;
  h.block_info = g_hooks.block_info;
  h.guard_configured = g_hooks.guard_configured;
  h.applied_center = g_hooks.applied_center;
  h.now_ms = g_hooks.now_ms;
  h.micros = g_hooks.micros;
  h.lost_samples = g_hooks.lost_samples;
  h.utc_epoch = g_hooks.utc_epoch;
  h.raw_iq_tap = dv_spectrum::tap;          // read-only tap on the raw IQ block for the spectrum; a no-op while the analyser is off
  dv_radio::fill_platform_hooks(h);   // decode worker on core 0: the DSP task never decodes
  dv_radio::install(h);
}

// "460.5,461.0:dmr,454.225:nxdn48" (MHz when < 10000, else Hz). Optional protocol per entry: dmr | nxdn48 | nxdn96 | auto
// (auto = rotate the decoders within the dwell). Returns the entry count, 0 on any invalid entry.
size_t parse_plan(const char* csv, uint32_t* out, uint8_t* masks, size_t capacity) {
  size_t n = 0;
  const char* p = csv;
  while (*p) {
    char* end = nullptr;
    const double v = std::strtod(p, &end);
    if (end == p) return 0;
    const double hz = v < 10000.0 ? v * 1e6 : v;
    if (n >= capacity || hz < 1.0 || hz > 4.0e9) return 0;
    uint8_t mask = 0;
    p = end;
    if (*p == ':') {
      ++p;
      if (std::strncmp(p, "dmr", 3) == 0) { mask = dv_radio::kMaskDmr; p += 3; }
      else if (std::strncmp(p, "nxdn48", 6) == 0) { mask = dv_radio::kMaskNxdn48; p += 6; }
      else if (std::strncmp(p, "nxdn96", 6) == 0) { mask = dv_radio::kMaskNxdn96; p += 6; }
      else if (std::strncmp(p, "p25", 3) == 0) { mask = dv_radio::kMaskP25; p += 3; }
      else if (std::strncmp(p, "ysf", 3) == 0) { mask = dv_radio::kMaskYsf; p += 3; }
      else if (std::strncmp(p, "dstar", 5) == 0) { mask = dv_radio::kMaskDstar; p += 5; }
      else if (std::strncmp(p, "auto", 4) == 0) { mask = 0; p += 4; }
      else return 0;
    }
    out[n] = static_cast<uint32_t>(std::llround(hz));
    masks[n++] = mask;
    while (*p == ' ') ++p;
    if (*p == ',') ++p;
    else if (*p) return 0;
  }
  return n;
}

uint8_t mask_for_protocol(Protocol p) {
  switch (p) {
    case Protocol::dmr: return dv_radio::kMaskDmr;
    case Protocol::nxdn48: return dv_radio::kMaskNxdn48;
    case Protocol::nxdn96: return dv_radio::kMaskNxdn96;
    case Protocol::p25_phase1: case Protocol::p25_phase2: return dv_radio::kMaskP25;
    case Protocol::ysf: return dv_radio::kMaskYsf;
    case Protocol::dstar: return dv_radio::kMaskDstar;
    default: return 0;
  }
}
Protocol protocol_for_mask(uint8_t m) {
  if (m == dv_radio::kMaskDmr) return Protocol::dmr;
  if (m == dv_radio::kMaskNxdn48) return Protocol::nxdn48;
  if (m == dv_radio::kMaskNxdn96) return Protocol::nxdn96;
  if (m == dv_radio::kMaskP25) return Protocol::p25_phase1;
  if (m == dv_radio::kMaskYsf) return Protocol::ysf;
  if (m == dv_radio::kMaskDstar) return Protocol::dstar;
  return Protocol::unknown;
}
size_t monitor_option(const State& st) { return 2 + dv::kBandPresetCount + (st.custom_start ? 1 : 0); }     // the last plan option
size_t plan_option_count(const State& st) { return monitor_option(st) + 1; }

// MONITOR list: the frequencies of the systems in the discovery database (newest first, one entry per frequency), optionally limited to one
// protocol and one colour code / RAN. Two protocols on one frequency become one entry that runs both decoders.
size_t build_monitor_list(const State& st, uint32_t* out_hz, uint8_t* out_mask, size_t out_cap) {
  uint32_t hz[dv::kMaxSystems];
  uint8_t mask[dv::kMaxSystems];
  uint32_t hits[dv::kMaxSystems];
  bool is_voice[dv::kMaxSystems]{};
  uint32_t vhits[dv::kMaxSystems]{};
  const size_t cap = dv::kMaxSystems;
  size_t n = 0;
  const uint8_t want = st.mon_proto == 1 ? dv_radio::kMaskDmr : st.mon_proto == 2 ? dv_radio::kMaskNxdn48 : st.mon_proto == 3 ? dv_radio::kMaskNxdn96 : 0;
  for (size_t k = 0; k < st.db.system_count() && n < cap; ++k) {
    const size_t i = st.db.nth_newest_system(k);
    if (i == static_cast<size_t>(-1)) break;
    const dv::SystemRec& r = st.db.system(i);
    if (r.suspected_ghost) continue;
    const uint8_t m = mask_for_protocol(static_cast<Protocol>(r.protocol));
    if (r.frequency_hz == 0 || m == 0) continue;
    if (want && m != want) continue;
    if (r.count < st.mon_min_hits) continue;
    if (st.mon_cc != 255 && !(r.area_kind != dv::AreaKind::none && r.area == st.mon_cc)) continue;
    const bool voiced = (r.role_flags & dv::kRoleVoice) != 0 || r.voice_count > 0 || st.db.talkgroups_of(r.uid) > 0;
    size_t j = 0;
    while (j < n && hz[j] != r.frequency_hz) ++j;
    if (j < n) {
      mask[j] = static_cast<uint8_t>(mask[j] | m);
      hits[j] += r.count;
      vhits[j] += r.voice_count;
      is_voice[j] = is_voice[j] || voiced;
      continue;
    }
    hz[n] = r.frequency_hz; mask[n] = m; hits[n] = r.count; vhits[n] = r.voice_count; is_voice[n++] = voiced;
  }
  // Voice/Mixed channels first (by voice_count then total hits), then Data/Control-only channels.
  for (size_t a = 1; a < n; ++a) {
    const uint32_t h = hits[a], vh = vhits[a], f = hz[a]; const uint8_t m = mask[a]; const bool iv = is_voice[a];
    size_t b = a;
    auto better = [&](size_t idx) {
      if (iv != is_voice[idx]) return iv;
      if (iv && vh != vhits[idx]) return vh > vhits[idx];
      return h > hits[idx];
    };
    while (b > 0 && better(b - 1)) {
      hits[b] = hits[b - 1]; vhits[b] = vhits[b - 1]; hz[b] = hz[b - 1]; mask[b] = mask[b - 1]; is_voice[b] = is_voice[b - 1]; --b;
    }
    hits[b] = h; vhits[b] = vh; hz[b] = f; mask[b] = m; is_voice[b] = iv;
  }
  const size_t take = std::min(n, out_cap);
  for (size_t i = 0; i < take; ++i) { out_hz[i] = hz[i]; out_mask[i] = mask[i]; }
  return take;
}
size_t my_bands_channels(const State& st) {
  size_t n = 0;
  for (size_t i = 0; i < dv::kBandPresetCount; ++i) if ((st.band_mask >> i) & 1U) n += dv::channel_count(dv::kBandPresets[i]);
  return n;
}
size_t my_bands_count(const State& st) {
  size_t n = 0;
  for (size_t i = 0; i < dv::kBandPresetCount; ++i) n += (st.band_mask >> i) & 1U;
  return n;
}

// The scan plan follows the selected option: the saved channel list, a built-in band range, or the custom range.
constexpr uint32_t kDefaultControlHoldMs = 20000, kMonitorControlHoldMs = 6000;      // MONITOR leaves a control-only channel sooner: more visits per minute
constexpr uint32_t kDefaultHoldMs = 4000, kMonitorHoldMs = 9000;      // MONITOR keeps a live channel longer so a reply in a conversation is heard

void apply_plan_option(State& st) {
  if (st.scanner.active()) return;
  const bool is_mon = (st.plan_option == monitor_option(st));
  const bool is_range = (st.plan_option > 0 && !is_mon);
  st.scanner.set_settle_ms(is_mon ? 200u : is_range ? 250u : 250u);         // fast ~200-250 ms settle (R828D retune ~30 ms + USB flush)
  st.scanner.set_dwell_ms(1500u);
  st.scanner.set_quick_lists(is_mon);                                       // MONITOR: fast RF-gated skip (~300 ms quiet, 600 ms carrier)
  st.scanner.set_quick_ms(is_range ? 950u : 600u);                          // an AUTO channel stays past this until each decoder set had its window; a quiet one leaves sooner
  st.scanner.set_hold_ms(is_mon ? kMonitorHoldMs : kDefaultHoldMs);
  st.scanner.set_control_hold_max_ms(is_mon ? 2500u : kDefaultControlHoldMs);
  st.scanner.set_demote(is_mon ? 1 : 0, 5);                                 // MONITOR: control-only channels visited every 5th round
  if (st.plan_option >= plan_option_count(st)) st.plan_option = 0;
  if (st.plan_option == 0 && st.saved_n == 0) st.plan_option = static_cast<uint8_t>(1 + dv::kBandPresetCount);   // an empty saved list cannot be scanned: start on MY BANDS instead of a dead "scanner not connected"
  if (st.plan_option == 0) {
    if (st.saved_n && st.scanner.set_plan(st.saved_hz, st.saved_n)) std::memcpy(st.plan_mask, st.saved_mask, sizeof(st.plan_mask));
    else st.scanner.clear_plan();
  } else if (st.plan_option <= dv::kBandPresetCount) {
    const dv::BandPreset& p = dv::kBandPresets[st.plan_option - 1];
    if (!st.scanner.set_range(p.start_hz, p.step_hz, dv::channel_count(p))) st.scanner.clear_plan();
  } else if (st.plan_option == 1 + dv::kBandPresetCount) {      // MY BANDS: the picked bands scanned in order as one plan
    dv::Segment seg[dv::kMaxSegments];
    size_t n = 0;
    for (size_t i = 0; i < dv::kBandPresetCount && n < dv::kMaxSegments; ++i)
      if ((st.band_mask >> i) & 1U) seg[n++] = {dv::kBandPresets[i].start_hz, dv::kBandPresets[i].step_hz, static_cast<uint32_t>(dv::channel_count(dv::kBandPresets[i]))};
    if (!n || !st.scanner.set_ranges(seg, n)) st.scanner.clear_plan();
  } else if (st.plan_option == monitor_option(st)) {            // MONITOR: only what discovery found
    uint32_t hz[dv::kMaxScanChannels];
    uint8_t mk[dv::kMaxScanChannels];
    size_t n = build_monitor_list(st, hz, mk, dv::kMaxScanChannels);
    // A channel where speech was decoded is visited twice per round (the second time half a round later): a reply in that conversation is caught sooner.
    n = dv::add_revisits(hz, mk, n, dv::kMaxScanChannels, st.voice_hz, st.voice_n);
    if (n && st.scanner.set_plan(hz, n)) { std::memset(st.plan_mask, 0, sizeof(st.plan_mask)); std::memcpy(st.plan_mask, mk, n); }
    else st.scanner.clear_plan();
  } else if (!st.scanner.set_range(st.custom_start, st.custom_step, st.custom_count)) {
    st.scanner.clear_plan();
  }
}

void save_list(State& st) {
  if (!g_hooks.save_plan) return;
  constexpr size_t kCsv = 3900;                       // the settings store holds a string up to 4000 bytes: 128 channels at about 18 bytes each fit
  char* csv = static_cast<char*>(heap_caps_malloc(kCsv, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!csv) return;
  size_t w = 0;
  csv[0] = 0;
  for (size_t i = 0; i < st.saved_n && w + 28 < kCsv; ++i) {
    const uint8_t m = st.saved_mask[i];
    const char* tok = m == dv_radio::kMaskDmr ? "dmr" : m == dv_radio::kMaskNxdn48 ? "nxdn48" : m == dv_radio::kMaskNxdn96 ? "nxdn96" : m == dv_radio::kMaskP25 ? "p25" : m == dv_radio::kMaskYsf ? "ysf" : m == dv_radio::kMaskDstar ? "dstar" : "auto";
    w += static_cast<size_t>(std::snprintf(csv + w, kCsv - w, "%s%lu.%06lu:%s", i ? "," : "", static_cast<unsigned long>(st.saved_hz[i] / 1000000u),
                                           static_cast<unsigned long>(st.saved_hz[i] % 1000000u), tok));
  }
  g_hooks.save_plan(csv);
  heap_caps_free(csv);
}

void load_saved_plan() {
  if (!g_state) return;
  if (!g_hooks.load_plan) {apply_plan_option(*g_state);return;}
  constexpr size_t kCsv = 3900;
  char* csv = static_cast<char*>(heap_caps_malloc(kCsv, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!csv) return;
  const bool have = g_hooks.load_plan(csv, kCsv);
  if (!have) {heap_caps_free(csv);apply_plan_option(*g_state);return;}     // nothing saved yet: still choose a plan that can be scanned
  uint32_t plan[dv::kMaxScanChannels];
  uint8_t masks[dv::kMaxScanChannels];
  const size_t n = parse_plan(csv, plan, masks, dv::kMaxScanChannels);
  heap_caps_free(csv);
  if (!n) {apply_plan_option(*g_state);return;}
  std::memcpy(g_state->saved_hz, plan, sizeof(plan));
  std::memcpy(g_state->saved_mask, masks, sizeof(masks));
  g_state->saved_n = static_cast<uint8_t>(n);
  apply_plan_option(*g_state);
}

void format_utc(uint32_t epoch, char* out, size_t cap) {
  const uint32_t s = epoch % 86400u;
  std::snprintf(out, cap, "%02u:%02u:%02u", static_cast<unsigned>(s / 3600), static_cast<unsigned>((s / 60) % 60),
                static_cast<unsigned>(s % 60));
}

NxdnChannel nxdn_channel(uint8_t rfct) {
  switch (rfct) {
    case 0: return NxdnChannel::rcch;
    case 1: return NxdnChannel::rtch;
    case 2: return NxdnChannel::rdch;
    default: return NxdnChannel::other;
  }
}

void record_confirmed_voice(State& st, bool allow_upgrade) {
  if (st.replaying) return;   // keep recorded-IQ replays out of persistent live Last Heard
  Snapshot& s = st.snapshot;
  const uint32_t hz = s.has_frequency && s.frequency_hz ? s.frequency_hz : st.scanner.status().frequency_hz;
  if (hz == 0 || s.protocol == Protocol::unknown) return;
  Heard h{};
  h.protocol = s.protocol;
  h.evidence = s.evidence != Evidence::none ? s.evidence : Evidence::integrity_valid;
  h.origin = Origin::live;
  h.frequency_hz = hz;
  h.source_id = s.source_id; h.destination_id = s.destination_id;
  h.has_source = s.has_source; h.has_destination = s.has_destination;
  const char* label = s.protocol == Protocol::ysf ? s.ysf_source : s.protocol == Protocol::dstar ? s.dstar_my : s.destination_label;
  std::snprintf(h.label, sizeof(h.label), "%.31s", label);
  h.ran = s.ran; h.ran_valid = s.ran_valid;
  h.colour_code = s.colour_code; h.colour_code_valid = s.colour_code_valid;
  h.timeslot = s.timeslot; h.timeslot_valid = s.timeslot_valid;
  h.group_call = s.group_call;
  const uint32_t clock_utc = g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0;
  if (clock_utc) { h.has_time = true; format_utc(clock_utc, h.time_utc, sizeof(h.time_utc)); }
  if (dv_last_heard::upsert(s.history, s.history_count, kHistory, h, allow_upgrade)) {
    ++s.revision;
    st.heard_dirty = true;
    st.voice_confirmed_epoch = st.call_epoch;
    st.voice_confirmed_hz = hz;
    st.voice_upgrade_pending = !dv_last_heard::has_identity(h);
  }
}

uint8_t entry_mask(const State& st) {
  const auto ss = st.scanner.status();
  return ss.kind == dv::PlanKind::list && ss.index < dv::kMaxScanChannels ? st.plan_mask[ss.index] : 0;   // a range always rotates (auto)
}

// Session ledger: the channels that showed activity this visit to the dashboard, with the best evidence each reached.
void ledger_note(State& st, uint32_t hz, Protocol pr, uint8_t level, bool is_new) {
  size_t i = 0;
  while (i < st.led_n && !(st.led_hz[i] == hz && st.led_proto[i] == static_cast<uint8_t>(pr))) ++i;
  if (i == st.led_n) {
    if (st.led_n == 64) return;                     // a very long scan: later channels are still decoded, just not counted here
    st.led_hz[i] = hz; st.led_proto[i] = static_cast<uint8_t>(pr); st.led_level[i] = 0; st.led_new[i] = is_new; ++st.led_n;
    st.led_seen[i] = 0;
    st.cand_dirty = true;
  }
  if (level > st.led_level[i]) { st.led_level[i] = level; st.cand_dirty = true; }
  if (st.led_seen[i] < 65535) { ++st.led_seen[i]; st.cand_dirty = true; }
  st.led_utc[i] = g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0;
}

// The discovered-signals list (newest first, kScanHits long): one entry per (protocol, frequency). Evidence only ever rises, and every
// field comes from the event that produced it; a sync-only entry carries no identity at all.
void upsert_hit(State& st, Protocol pr, uint32_t hz, Evidence ev, const dv_radio::Event* e, bool is_new, uint32_t clock_utc) {
  Snapshot& s = st.snapshot;
  size_t i = 0;
  while (i < s.scan_hit_count && !(s.scan_hits[i].protocol == pr && s.scan_hits[i].frequency_hz == hz)) ++i;
  ScanHit h{};
  if (i < s.scan_hit_count) h = s.scan_hits[i];
  else {
    h.protocol = pr; h.frequency_hz = hz; h.has_frequency = true; h.is_new = is_new;
    if (clock_utc) format_utc(clock_utc, h.first_time, sizeof(h.first_time));
  }
  if (ev > h.evidence) h.evidence = ev;
  if (e) {
    if (e->colour_code_valid) { h.colour_code = e->colour_code; h.colour_code_valid = true; }
    if (e->slot_valid) { h.timeslot = e->slot; h.timeslot_valid = true; }
    if (e->ran_valid) { h.ran = e->ran; h.ran_valid = true; }
    if (e->nxdn_rf_valid) { h.nxdn_channel = nxdn_channel(e->nxdn_rf_channel); h.nxdn_channel_valid = true; }
    if (e->evidence == Evidence::identity_valid) {
      h.source_id = e->source_id; h.has_source = e->has_source; h.destination_id = e->destination_id; h.has_destination = e->has_destination;
      h.group_call = e->group_call;
    }
  }
  if (!st.visit_counted) { if (h.seen_count < 65535) ++h.seen_count; st.visit_counted = true; }   // once per visit to the channel
  if (clock_utc) format_utc(clock_utc, h.last_time, sizeof(h.last_time));
  size_t from = i < s.scan_hit_count ? i : (s.scan_hit_count < kScanHits ? s.scan_hit_count++ : kScanHits - 1);
  for (size_t k = from; k > 0; --k) s.scan_hits[k] = s.scan_hits[k - 1];
  s.scan_hits[0] = h;
  ledger_note(st, hz, pr, ev == Evidence::identity_valid ? 3 : ev == Evidence::integrity_valid ? 2 : 1, is_new);
}

// What the four system rows show: DISCOVER lists the newest systems; the Systems page has its own page, filter and sort.
uint32_t system_list_key(const State& st) {
  const UiState& u = st.surface.state();
  if (u.view == View::discover) return 1u | (static_cast<uint32_t>(u.disc_offset) << 8);
  return (static_cast<uint32_t>(u.system_offset) << 8) | (static_cast<uint32_t>(u.system_filter) << 16) |
         (static_cast<uint32_t>(u.system_sort) << 24);
}

// Rebuild the Systems table and totals from the database that matches what is on screen (live, or the replay's own).
void fill_systems(State& st) {
  Snapshot& s = st.snapshot;
  const dv::Discovery& d = st.show_replay_db ? st.replay_db : st.db;
  s.db_available = true;
  s.db_systems = static_cast<uint16_t>(d.grouped_system_count());
  s.db_talkgroups = static_cast<uint16_t>(d.talkgroup_count());
  s.db_subscribers = static_cast<uint16_t>(d.subscriber_count());
  s.observed_system_count = 0;
  const UiState& u = st.surface.state();
  const bool newest = u.view == View::discover;
  const uint32_t protocols = newest ? dv::kAllProtocols : system_filter_mask(u.system_filter);
  const dv::GroupOrder order = newest ? dv::GroupOrder::newest : static_cast<dv::GroupOrder>(u.system_sort);
  const size_t first = newest ? u.disc_offset : u.system_offset;
  s.systems_hidden = static_cast<uint16_t>(s.db_systems - d.grouped_system_count(protocols));
  st.filled_list_key = system_list_key(st);
  for (size_t n = 0; n < kObservedSystems; ++n) {
    dv::GroupSummary grp{};
    if (!d.nth_ranked_group(first + n, grp, protocols, order)) break;
    const dv::SystemRec& r = d.system(grp.primary_index);
    ObservedSystem& o = s.observed_systems[s.observed_system_count++];
    o = {};
    o.protocol = static_cast<Protocol>(r.protocol);
    o.evidence = static_cast<Evidence>(r.best_evidence);
    o.frequency_hz = r.frequency_hz; o.has_frequency = true;
    if (r.area_kind == dv::AreaKind::colour_code) { o.colour_code = r.area; o.colour_code_valid = true; }
    if (r.area_kind == dv::AreaKind::ran) { o.ran = r.area; o.ran_valid = true; }
    o.slots_seen = r.slots_seen;
    o.heard_count = grp.total_heard;
    o.role_flags = grp.combined_role_flags;
    o.has_sys = r.has_sys;
    o.sys_model = r.sys_model;
    o.net_id = r.net_id;
    o.site_id = r.site_id;
    o.voice_count = grp.total_voice;
    o.network_sites = grp.site_count;
    o.suspected_ghost = r.suspected_ghost;
    o.talkgroup_count = grp.total_talkgroups;
    o.subscriber_count = grp.total_subscribers;
    o.group_site_n = grp.site_listed;
    for (size_t k = 0; k < grp.site_listed && k < ObservedSystem::kSiteSlots; ++k) {
      o.group_site_hz[k] = grp.site_hz[k];
      o.group_site_role[k] = grp.site_role[k];
    }
    if (grp.network_uid == 0u || grp.site_count <= 1u) {
      for (size_t k = 0; k < kTopIds; ++k) {
        const size_t t = d.nth_newest_talkgroup(r.uid, k);
        if (t == static_cast<size_t>(-1)) break;
        o.top_talkgroups[o.top_talkgroup_n++] = d.talkgroup(t).id;
      }
      for (size_t k = 0; k < kTopIds; ++k) {
        const size_t u = d.nth_newest_subscriber(r.uid, k);
        if (u == static_cast<size_t>(-1)) break;
        o.top_subscribers[o.top_subscriber_n++] = d.subscriber(u).id;
      }
    } else {
      for (size_t si = 0; si < d.system_count() && o.top_talkgroup_n < kTopIds; ++si) {
        const dv::SystemRec& m = d.system(si);
        if (m.network_uid != grp.network_uid) continue;
        for (size_t k = 0; k < kTopIds && o.top_talkgroup_n < kTopIds; ++k) {
          const size_t t = d.nth_newest_talkgroup(m.uid, k);
          if (t == static_cast<size_t>(-1)) break;
          const uint32_t id = d.talkgroup(t).id;
          bool dup = false;
          for (size_t q = 0; q < o.top_talkgroup_n; ++q) if (o.top_talkgroups[q] == id) { dup = true; break; }
          if (!dup) o.top_talkgroups[o.top_talkgroup_n++] = id;
        }
      }
      for (size_t si = 0; si < d.system_count() && o.top_subscriber_n < kTopIds; ++si) {
        const dv::SystemRec& m = d.system(si);
        if (m.network_uid != grp.network_uid) continue;
        for (size_t k = 0; k < kTopIds && o.top_subscriber_n < kTopIds; ++k) {
          const size_t u = d.nth_newest_subscriber(m.uid, k);
          if (u == static_cast<size_t>(-1)) break;
          const uint32_t id = d.subscriber(u).id;
          bool dup = false;
          for (size_t q = 0; q < o.top_subscriber_n; ++q) if (o.top_subscribers[q] == id) { dup = true; break; }
          if (!dup) o.top_subscribers[o.top_subscriber_n++] = id;
        }
      }
    }
    if (r.last_utc) format_utc(r.last_utc, o.last_time, sizeof(o.last_time));
  }
}

void log_event(State& st, const dv_radio::Event& e, uint32_t utc) {
  if (!st.log_on || !st.elog.active() || e.replay) return;
  dv_event_log::Entry en;
  en.utc = utc; en.ms = e.t_ms; en.hz = e.frequency_hz;
  en.protocol = e.protocol == Protocol::dmr ? "dmr" : e.protocol == Protocol::nxdn48 ? "nxdn48" : e.protocol == Protocol::nxdn96 ? "nxdn96" : "other";
  en.evidence = e.evidence == Evidence::identity_valid ? "identity" : "integrity";
  en.has_cc = e.colour_code_valid; en.cc = e.colour_code;
  en.has_slot = e.slot_valid; en.slot = e.slot;
  en.has_ran = e.ran_valid; en.ran = e.ran;
  en.has_rf_channel = e.nxdn_rf_valid; en.rf_channel = e.nxdn_rf_channel;
  en.has_data_type = e.has_data_type; en.data_type = e.data_type; en.flco = e.flco; en.feature_id = e.feature_id; en.service_options = e.service_options;
  en.late_entry = e.late_entry;
  en.has_ids = e.has_source && e.has_destination; en.source_id = e.source_id; en.destination_id = e.destination_id; en.group = e.group_call;
  en.info_valid = e.info_valid; if (e.info_valid) for (size_t i = 0; i < 12; ++i) en.info[i] = e.info[i];
  st.elog.add(en, e.t_ms);
}

void apply_p25_settings(State& st) {
  dv_p25_follow::Config c = st.p25f.config();
  c.follow_tdma = dv_p25p2::kLiveAudio;
  c.follow = st.p25_follow;
  c.skip_encrypted = st.p25_skip_enc;
  st.p25f.configure(c);
  dv_p25::configure(st.p25_mod == 1 ? p25core::Modulation::c4fm : st.p25_mod == 2 ? p25core::Modulation::cqpsk : p25core::Modulation::auto_detect, 0.0f, 0.0f);   // 0 = the core's stable default gains
}

// Where a system's files are: the version 3 folder (/orcsdr/systems/<id>/system.cfg + talkgroups.csv) when it exists, else the P25 profile folder.
void system_files(const char* id, char* cfg, size_t cfg_cap, char* csv, size_t csv_cap) {
  char probe[2];
  std::snprintf(cfg, cfg_cap, "/orcsdr/systems/%s/system.cfg", id);
  if (g_hooks.file_load && g_hooks.file_load(cfg, probe, 1) > 0) {
    std::snprintf(csv, csv_cap, "/orcsdr/systems/%s/talkgroups.csv", id);
    return;
  }
  std::snprintf(cfg, cfg_cap, "/orcsdr/p25/%s/profile.cfg", id);
  std::snprintf(csv, csv_cap, "/orcsdr/p25/%s/talkgroups.csv", id);
}

// ---- Talkgroup names: the active P25 profile's `talkgroup=` lines and an optional talkgroups.csv next to it (see dv_names.hpp). Real data only.
size_t names_reload() {
  dv_names::clear();
  if (!g_hooks.file_load) return 0;
  char id[48] = {};
  const size_t idn = g_hooks.file_load("/orcsdr/p25/active.txt", id, sizeof(id) - 1);
  if (idn == 0) return 0;
  id[idn] = '\0';
  for (size_t i = 0; i < idn; ++i) if (id[i] == '\r' || id[i] == '\n') { id[i] = '\0'; break; }
  if (id[0] == '\0' || std::strchr(id, '/') != nullptr || std::strstr(id, "..") != nullptr) return 0;
  char cfg_path[96], csv_path[96];
  system_files(id, cfg_path, sizeof(cfg_path), csv_path, sizeof(csv_path));
  constexpr size_t kBuf = 1024 * 1024;                           // one temporary buffer, freed before returning
#if defined(ESP_PLATFORM)
  char* buf = static_cast<char*>(heap_caps_calloc(1, kBuf, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
  char* buf = static_cast<char*>(std::calloc(1, kBuf));
#endif
  if (!buf) return 0;
  size_t lines = 0;
  size_t n_cfg = g_hooks.file_load(cfg_path, buf, kBuf);
  lines += dv_names::count_lines(buf, n_cfg);
  const size_t n_csv_probe = g_hooks.file_load(csv_path, buf, kBuf);
  lines += dv_names::count_lines(buf, n_csv_probe);
  size_t added = 0;
  if (lines > 0 && dv_names::reserve(lines)) {
    if (n_csv_probe) added += dv_names::parse_talkgroup_csv(buf, n_csv_probe);       // bulk list first ...
    n_cfg = g_hooks.file_load(cfg_path, buf, kBuf);
    added += dv_names::parse_profile_cfg(buf, n_cfg);                                // ... the hand written profile wins duplicates
    dv_names::finalize();
  }
#if defined(ESP_PLATFORM)
  heap_caps_free(buf);
#else
  std::free(buf);
#endif
  return added;
}

// The control channels of the active P25 system profile (`control_channel_hz=` lines, no cap of 8) joined to the saved scan list with the P25 decoder.
// Returns how many were added. Nothing is written unless the user asks (SETUP button or RTL_DV P25 IMPORT).
size_t import_p25_channels(State& st) {
  if (!g_hooks.file_load || !g_hooks.save_plan) return 0;
  char id[48] = {};
  const size_t idn = g_hooks.file_load("/orcsdr/p25/active.txt", id, sizeof(id) - 1);
  if (idn == 0) return 0;
  for (size_t i = 0; i < idn; ++i) if (id[i] == '\r' || id[i] == '\n') { id[i] = '\0'; break; }
  if (id[0] == '\0' || std::strchr(id, '/') != nullptr || std::strstr(id, "..") != nullptr) return 0;
  char path[96], csv_unused[96];
  system_files(id, path, sizeof(path), csv_unused, sizeof(csv_unused));
  constexpr size_t kBuf = 16 * 1024;
  char* buf = static_cast<char*>(heap_caps_calloc(1, kBuf + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!buf) return 0;
  const size_t n = g_hooks.file_load(path, buf, kBuf);
  size_t added = 0;
  const char* p = buf;
  const char* end = buf + n;
  while (p < end) {
    const char* nl = static_cast<const char*>(std::memchr(p, '\n', static_cast<size_t>(end - p)));
    const size_t len = nl ? static_cast<size_t>(nl - p) : static_cast<size_t>(end - p);
    static const char kKey[] = "control_channel_hz=";
    if (len > sizeof(kKey) - 1 && std::strncmp(p, kKey, sizeof(kKey) - 1) == 0) {
      const uint32_t hz = static_cast<uint32_t>(std::strtoul(p + sizeof(kKey) - 1, nullptr, 10));
      if (hz >= dv::kMinChannelHz && hz <= dv::kMaxChannelHz) {
        bool dup = false;
        for (uint8_t i = 0; i < st.saved_n; ++i) {
          const uint32_t d = st.saved_hz[i] >= hz ? st.saved_hz[i] - hz : hz - st.saved_hz[i];
          if (d <= 6250u) { dup = true; break; }
        }
        if (!dup && st.saved_n < dv::kMaxScanChannels) { st.saved_hz[st.saved_n] = hz; st.saved_mask[st.saved_n] = dv_radio::kMaskP25; ++st.saved_n; ++added; }
      }
    }
    if (!nl) break;
    p = nl + 1;
  }
  // A version 3 folder may also carry sites.csv: its control channels (any number, not the 8 of the old profile format) join the list too.
  {
    char sites_path[96];
    std::snprintf(sites_path, sizeof(sites_path), "/orcsdr/systems/%s/sites.csv", id);
    constexpr size_t kSitesBuf = 256 * 1024;
    char* sb = static_cast<char*>(heap_caps_calloc(1, kSitesBuf, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    uint32_t* fr = static_cast<uint32_t*>(heap_caps_calloc(dv::kMaxScanChannels, sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (sb && fr) {
      const size_t sn = g_hooks.file_load(sites_path, sb, kSitesBuf);
      const size_t nfreq = sn ? dv_sites::parse_control_frequencies(sb, sn, fr, dv::kMaxScanChannels) : 0;
      for (size_t k = 0; k < nfreq && st.saved_n < dv::kMaxScanChannels; ++k) {
        bool dup = false;
        for (uint8_t i = 0; i < st.saved_n; ++i) {
          const uint32_t d = st.saved_hz[i] >= fr[k] ? st.saved_hz[i] - fr[k] : fr[k] - st.saved_hz[i];
          if (d <= 6250u) { dup = true; break; }
        }
        if (!dup) { st.saved_hz[st.saved_n] = fr[k]; st.saved_mask[st.saved_n] = dv_radio::kMaskP25; ++st.saved_n; ++added; }
      }
    }
    if (sb) heap_caps_free(sb);
    if (fr) heap_caps_free(fr);
  }
  heap_caps_free(buf);
  if (added) { save_list(st); if (st.plan_option == 0) apply_plan_option(st); ++st.snapshot.revision; }
  return added;
}

// ---- P25 trunk following (dv_p25_follow.hpp): on a P25 control channel a clear grant sends the receiver to the voice channel and it comes back after the call.
dv_p25_follow::Activity p25_activity(bool tdma) {   // the grant's baseline and the later ticks must read the same receiver
  if (tdma) {
    const dv_p25p2::Activity p = dv_p25p2::activity();
    return {p.voice_bursts, p.privacy, p.privacy != 0, p.encrypted, p.checked};
  }
  const p25core::Snapshot sn = dv_p25::snapshot();
  dv_p25_follow::Activity a;
  a.voice_frames = sn.voice_frames;
  a.es_total = sn.encryption_sync_good + sn.encryption_sync_failed;
  a.es_valid = sn.voice_encryption.valid;
  a.es_encrypted = sn.voice_encryption.encrypted;
  return a;
}

void p25_apply(State& st, const dv_p25_follow::Action& act) {
  using K = dv_p25_follow::Action::Kind;
  if (act.kind == K::go_voice) {
    dv_voice_service::note_p25_call(st.p25f.talkgroup(), st.p25f.source());   // label the voiced call with the grant's talkgroup and source
    st.scanner.pause();                                         // keeps the scan position; no tuning while the call is followed
    if (st.p25f.tdma()) {
      st.p25_tdma.channel = st.p25f.slot();
      st.p25_tdma.talkgroup = st.p25f.talkgroup();
      st.p25_tdma.source = st.p25f.source();
      dv_p25p2::arm(st.p25_tdma);
    }
    if (dv_radio::tune_channel(act.hz)) {
      dv_radio::set_protocol_mask(dv_radio::kMaskP25);
      dv_radio::request_decoder_reset();                        // a different channel: the P25 receiver starts clean on it
      ++st.snapshot.revision;
    } else {
      const uint32_t ch = st.p25f.control_hz();                 // the voice channel was refused: stay on the control channel
      st.p25f.stop(); st.p25f.start(ch);
      st.scanner.resume(now());
    }
  } else if (act.kind == K::go_control) {
    dv_p25p2::disarm();
    (void)dv_radio::tune_channel(act.hz);
    dv_radio::set_protocol_mask(dv_radio::kMaskP25);
    dv_radio::request_decoder_reset();
    if (!st.disc_paused) st.scanner.resume(now());
    ++st.snapshot.revision;
  }
}

// P25 events steer the follower: an identity on the channel we are tuned to means "this is a P25 control channel", a grant starts a call.
void p25_on_event(State& st, const dv_radio::Event& e) {
  if (e.protocol != Protocol::p25_phase1 && e.protocol != Protocol::p25_phase2) return;
  if (st.p25f.phase() == dv_p25_follow::Phase::voice) return;
  if (e.p25_identity && e.wacn && !e.replay) { st.sys_wacn = e.wacn; st.sys_id = e.sysid; st.sys_hz = e.frequency_hz; }
  if (st.disc_paused) return;                                   // PAUSE: a grant does not move the receiver
  if (st.p25f.phase() == dv_p25_follow::Phase::off && (st.scanner.active() || st.follow_on) && !e.replay) {
    st.p25f.start(e.frequency_hz);
    st.p25_visit_ms = now();
    st.rot_pinned = true;                                       // stay on P25 here: rotating decoders would reset its sync every 300 ms
  }
  if (e.grant_hz != 0 && e.has_destination) {
    dv_p25_follow::Grant g;
    g.voice_hz = e.grant_hz; g.talkgroup = static_cast<uint16_t>(e.destination_id); g.source = e.source_id;
    g.encrypted = e.encrypted; g.tdma = e.protocol == Protocol::p25_phase2;
    if (g.tdma) {   // the TDMA receiver needs the system's identity to unscramble, and the grant's logical channel
      if (!e.p25_identity || !e.nac_valid || !e.slot_valid) return;
      g.slot = static_cast<uint8_t>(e.slot - 1u);
      st.p25_tdma = {e.wacn, e.sysid, e.nac, 0, 0, 0};
    }
    p25_apply(st, st.p25f.on_grant(g, now(), p25_activity(g.tdma)));
  }
}

constexpr uint32_t kP25DwellMs[5] = {15000u, 30000u, 60000u, 120000u, 0u};   // SETUP choices: time on a P25 control channel before the scan list moves on (0 = never; a busy system holds the scanner then)

void service_p25_trunk(State& st) {
  if (st.p25f.phase() != dv_p25_follow::Phase::voice) dv_p25p2::disarm();   // however the call was left
  if (st.p25_delete_armed && static_cast<int32_t>(now() - st.p25_delete_until_ms) >= 0) { st.p25_delete_armed = false; ++st.snapshot.revision; }   // the confirmation window closed
  if (st.p25f.phase() == dv_p25_follow::Phase::off) return;
  if (!st.scanner.active() && !st.follow_on) { st.p25f.stop(); st.rot_pinned = false; return; }
  if (st.disc_paused) return;                                   // PAUSE holds the receiver on this call or control channel
  if (st.p25f.phase() == dv_p25_follow::Phase::voice) { p25_apply(st, st.p25f.tick(now(), p25_activity(st.p25f.tdma()))); return; }
  if (st.p25f.phase() == dv_p25_follow::Phase::control && !st.follow_on && st.scanner.plan_count() > 1 && kP25DwellMs[st.p25_dwell_index < 5 ? st.p25_dwell_index : 1] != 0 && now() - st.p25_visit_ms >= kP25DwellMs[st.p25_dwell_index < 5 ? st.p25_dwell_index : 1]) {
    st.p25f.stop(); st.rot_pinned = false;                      // other entries want their turn: leave the control channel
    st.scanner.skip(now());
  }
}

void note_event(State& st, const dv_radio::Event& e) {
  Snapshot& s = st.snapshot;
  const uint32_t clock_utc = g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0;
  log_event(st, e, clock_utc);
  p25_on_event(st, e);
  const bool identity = e.evidence == Evidence::identity_valid;
  // Discovery: validated observations only. Replays go to their own RAM table, never the persistent one.
  const bool to_replay_table = e.replay && !st.learn_replay;
  dv::Discovery& table = to_replay_table ? st.replay_db : st.db;
  const dv::DmrControlInfo ctrl = st.mbc_tracker.on_event(e);
  const auto rs_now = dv_radio::status();
  const uint16_t lvl_milli = static_cast<uint16_t>(std::min<uint32_t>(rs_now.level_milli, 65535u));
  const dv::Observation obs = dv::observation_from(e, clock_utc, ctrl, lvl_milli);
  const bool existed = table.find_system(obs.protocol, obs.frequency_hz, obs.area, obs.area_kind) != static_cast<size_t>(-1);
  table.record(obs);
  const size_t rec_idx = table.find_system(obs.protocol, obs.frequency_hz, obs.area, obs.area_kind);
  const bool rec_ghost = (rec_idx != static_cast<size_t>(-1)) && table.system(rec_idx).suspected_ghost;
  if (ctrl.is_grant && ctrl.has_harvest_hz) {
    table.link_granted_channel(obs.protocol, e.frequency_hz, ctrl.harvest_hz);
  }
  st.live_role_flags = static_cast<uint8_t>(st.live_role_flags | ctrl.role_flags);
  if (ctrl.has_sys) {
    st.live_has_sys = true;
    st.live_sys_model = ctrl.model;
    st.live_net_id = ctrl.net_id;
    st.live_site_id = ctrl.site_id;
    if (st.live_ctrl_since_ms == 0u && st.live_role_flags == dv::kRoleControl) {
      st.live_ctrl_since_ms = now();
    }
  }
  if (st.disc_running && !e.replay && e.evidence >= Evidence::integrity_valid && e.frequency_hz) {
    uint8_t k = 0;
    while (k < st.disc_n && !(st.disc_hz[k] == e.frequency_hz && st.disc_proto[k] == static_cast<uint8_t>(e.protocol))) ++k;
    if (k == st.disc_n && st.disc_n < State::kDiscMax) {
      st.disc_hz[k] = e.frequency_hz; st.disc_proto[k] = static_cast<uint8_t>(e.protocol);
      st.disc_seen[k] = 0; st.disc_role_flags[k] = 0; st.disc_ghost[k] = false; ++st.disc_n;
    }
    if (k < st.disc_n) {
      if (st.disc_seen[k] < 255) ++st.disc_seen[k];
      st.disc_role_flags[k] = static_cast<uint8_t>(st.disc_role_flags[k] | obs.role_flags);
      if (rec_ghost) st.disc_ghost[k] = true;
    }
    // Auto-harvest verified neighbor / granted frequencies into the DISCOVER queue.
    if (st.disc_phase == 2 && ctrl.has_harvest_hz &&
        ctrl.harvest_hz >= dv::kMinChannelHz && ctrl.harvest_hz <= dv::kMaxChannelHz) {
      bool dup = false;
      for (uint8_t h = 0; h < st.hot_n; ++h) {
        const uint32_t d = st.hot_hz[h] >= ctrl.harvest_hz ? (st.hot_hz[h] - ctrl.harvest_hz) : (ctrl.harvest_hz - st.hot_hz[h]);
        if (d <= 6250u) { dup = true; break; }
      }
      if (!dup && st.hot_n < dv_survey::kMaxHot) {
        st.hot_hz[st.hot_n++] = ctrl.harvest_hz;
        ++st.disc_neighbors;
      }
    }
  }
  st.show_replay_db = to_replay_table;
  upsert_hit(st, e.protocol, e.frequency_hz, e.evidence, &e, !existed, clock_utc);
  // A later control burst on the same channel must not wipe a verified call off the Live view for a few seconds.
  const uint32_t t = now();
  if (!identity && st.have_identity && e.frequency_hz == st.identity_freq && t - st.last_identity_ms < kIdentityStickyMs) {
    fill_systems(st);
    ++s.revision;
    return;
  }
  if (identity) { st.have_identity = true; st.last_identity_ms = t; st.identity_freq = e.frequency_hz; }
  // Live call = the newest verified event on the CURRENT channel visit; a retune clears it (no stale metadata).
  s.protocol = e.protocol;
  s.evidence = e.evidence;
  s.origin = e.replay ? Origin::real_iq_replay : Origin::live;
  s.frequency_hz = e.frequency_hz;
  s.has_frequency = true;
  s.source_id = e.source_id; s.has_source = e.has_source;
  s.destination_id = e.destination_id; s.has_destination = e.has_destination;
  s.group_call = e.group_call;
  s.colour_code = e.colour_code; s.colour_code_valid = e.colour_code_valid;
  s.timeslot = e.slot; s.timeslot_valid = e.slot_valid;
  s.ran = e.ran; s.ran_valid = e.ran_valid;
  {                                                                        // a name for a P25 talkgroup, only when a file on the SD card has one
    const char* nm = (e.protocol == Protocol::p25_phase1 || e.protocol == Protocol::p25_phase2) && e.has_destination ? dv_names::find(e.destination_id) : nullptr;
    if (nm && nm[0]) {
      std::snprintf(s.destination_label, sizeof(s.destination_label), "%s", nm);
    } else {
      s.destination_label[0] = '\0';
    }
  }
  s.ysf_fich_valid = e.ysf_fich_valid; s.ysf_fich_raw = e.ysf_fich_raw;
  std::snprintf(s.ysf_source, sizeof(s.ysf_source), "%s", e.ysf_source);
  std::snprintf(s.ysf_destination, sizeof(s.ysf_destination), "%s", e.ysf_destination);
  s.dstar_header_valid = e.dstar_header_valid;
  std::snprintf(s.dstar_my, sizeof(s.dstar_my), "%s", e.dstar_my);
  std::snprintf(s.dstar_ur, sizeof(s.dstar_ur), "%s", e.dstar_ur);
  std::snprintf(s.dstar_rpt1, sizeof(s.dstar_rpt1), "%s", e.dstar_rpt1);
  std::snprintf(s.dstar_rpt2, sizeof(s.dstar_rpt2), "%s", e.dstar_rpt2);
  s.nac = e.nac; s.nac_valid = e.nac_valid ? 1u : 0u;                      // P25 network access code (valid once a NID passed its check)
  s.is_encrypted = e.encrypted; s.encryption_known = e.protocol == Protocol::p25_phase1 || e.protocol == Protocol::p25_phase2 ? identity : false;
  s.nxdn = {};
  if (e.nxdn_rf_valid) {
    s.nxdn.channel = nxdn_channel(e.nxdn_rf_channel);
    s.nxdn.channel_valid = true;     // topology (Type-C / Type-D) stays unknown: never inferred from a RAN
  }
  st.have_call = true;
  st.call_epoch = e.epoch;
  // Last Heard tracks confirmed voice only: upgrade a pending ID-unknown row only while it belongs to this same active call.
  if (st.voice_upgrade_pending && !e.replay && e.epoch == st.voice_confirmed_epoch && e.frequency_hz == st.voice_confirmed_hz) {
    record_confirmed_voice(st, true);
  }
  fill_systems(st);
  ++s.revision;
}

void clear_call(State& st) {
  Snapshot& s = st.snapshot;
  s.protocol = Protocol::unknown; s.evidence = Evidence::none;
  s.source_id = s.destination_id = 0; s.has_source = s.has_destination = s.group_call = false;
  s.colour_code = s.timeslot = s.ran = 0; s.colour_code_valid = s.timeslot_valid = s.ran_valid = false;
  s.destination_label[0] = '\0';
  s.ysf_fich_valid = false; s.ysf_fich_raw = 0; s.ysf_source[0] = '\0'; s.ysf_destination[0] = '\0';
  s.dstar_header_valid = false; s.dstar_my[0] = s.dstar_ur[0] = s.dstar_rpt1[0] = s.dstar_rpt2[0] = '\0';
  s.nxdn = {};
  st.mbc_tracker.reset();
  st.live_role_flags = 0; st.live_has_sys = false; st.live_sys_model = 0; st.live_net_id = 0; st.live_site_id = 0; st.live_ctrl_since_ms = 0;
  s.live_role_flags = 0; s.live_has_sys = false; s.live_sys_model = 0; s.live_net_id = 0; s.live_site_id = 0;
  st.have_call = false;
  st.have_identity = false;
  st.voice_upgrade_pending = false;
  st.voice_confirmed_epoch = 0;
  st.voice_confirmed_hz = 0;
  st.visit_sync_logged = st.visit_counted = false;
  st.plot.symbol_valid = false;
  st.plot.symbol_count = 0;
  st.plot.reference_count = 0;
  st.plot.dev = {};
  st.plot.snr = {};
  st.plot.ber = {};
  st.plot.metric_epoch = 0;
  st.plot.metric_ms = 0;
  const auto rs0 = dv_radio::status();
  st.base_dmr = rs0.dmr_acquisitions; st.base_n48 = rs0.nxdn48_frames; st.base_n96 = rs0.nxdn96_frames;   // sync evidence is judged against these
  ++s.revision;
}

ScanPhase map_phase(dv::ScanState state) {
  switch (state) {
    case dv::ScanState::idle: return ScanPhase::idle;
    case dv::ScanState::tuning:
    case dv::ScanState::settling: return ScanPhase::settling;
    case dv::ScanState::sampling: return ScanPhase::scanning;
    case dv::ScanState::holding: return ScanPhase::holding;
    case dv::ScanState::paused: return ScanPhase::paused;
    case dv::ScanState::failed: return ScanPhase::failed;
  }
  return ScanPhase::unavailable;
}

// Rebuild only the facts the firmware can prove. Fields owned by event notes (live call, history, systems) are kept.
bool receiver_ok_for_discover(const State&) { return g_hooks.receiver_ready && g_hooks.receiver_ready(); }

void refresh(State& st) {
  Snapshot& s = st.snapshot;
  uint32_t rl_t = g_hooks.micros ? g_hooks.micros() : 0;
  auto rlap = [&](int k) {
    if (!g_hooks.micros) return;
    const uint32_t t1 = g_hooks.micros();
    if (t1 - rl_t > st.tick_sec_max_us[k]) st.tick_sec_max_us[k] = t1 - rl_t;
    rl_t = t1;
  };
  const bool ready = g_hooks.receiver_ready && g_hooks.receiver_ready();
  rlap(6);
  const auto ss = st.scanner.status();
  const auto rs = dv_radio::status();
  const auto sd = dv_radio::signal_diag();
  const auto vp = dv_voice_service::snapshot();
  rlap(7);
  Receiver rx = ready ? Receiver::ready : Receiver::disconnected;
  if (ready && rs.running && rs.link == dv_radio::Link::receiving) rx = Receiver::receiving;
  if (st.replaying) rx = Receiver::receiving;
  if (ss.state == dv::ScanState::paused) rx = st.p25f.phase() == dv_p25_follow::Phase::voice ? Receiver::receiving : Receiver::paused;
  if (ss.state == dv::ScanState::failed && ready) rx = Receiver::error;
  const bool can_scan = ready && st.scanner.plan_count() > 0 && !st.replaying;
  const bool can_follow = ready && !st.replaying;
  const ScanPhase phase = ready || ss.state == dv::ScanState::idle ? map_phase(ss.state) : ScanPhase::unavailable;
  const bool active = st.scanner.active();
  ScanStatus scan;
  scan.phase = can_scan || active ? phase : ScanPhase::unavailable;
  scan.planned = static_cast<uint16_t>(ss.count);
  scan.visited = static_cast<uint16_t>(ss.count ? ss.visited % (ss.count + 1) : 0);
  scan.current_frequency_hz = ss.frequency_hz;
  scan.current_frequency_valid = active && ss.frequency_hz != 0;
  scan.validated_hits = ss.holds;
  scan.progress_valid = active && ss.count > 0;     // the position in a repeating plan; not a completion percentage
  // Plan facts: what the scanner is actually working through.
  scan.mode = ss.count == 0 ? ScanMode::unavailable : ss.kind == dv::PlanKind::range ? ScanMode::frequency_range : ScanMode::channel_list;
  scan.channel_index = active && ss.count ? static_cast<uint16_t>(ss.index + 1) : 0;
  scan.passes = ss.passes;
  if (st.disc_running && st.disc_phase != 0) {
    scan.passes = st.disc_passes_done;
    if (st.disc_phase == 2 && st.hot_n > 0) {
      scan.planned = st.hot_n;
      scan.visited = static_cast<uint16_t>(std::min<uint32_t>(st.hot_n, st.batch_base + ss.visited));
      scan.channel_index = active && ss.count ? static_cast<uint16_t>(st.batch_base + ss.index + 1) : 0;
    }
  }
  scan.plan_option = st.plan_option;
  scan.plan_options = static_cast<uint8_t>(plan_option_count(st));
  if (ss.count == 0) std::snprintf(scan.plan_name, sizeof(scan.plan_name), "%s", st.plan_option == 0 ? "SAVED LIST" : "");
  else if (st.plan_option == 0) std::snprintf(scan.plan_name, sizeof(scan.plan_name), "SAVED LIST");
  else if (st.plan_option <= dv::kBandPresetCount) std::snprintf(scan.plan_name, sizeof(scan.plan_name), "%s", dv::kBandPresets[st.plan_option - 1].name);
  else if (st.plan_option == 1 + dv::kBandPresetCount) std::snprintf(scan.plan_name, sizeof(scan.plan_name), "MY BANDS (%u)", static_cast<unsigned>(my_bands_count(st)));
  else if (st.plan_option == monitor_option(st)) {
    const char* pn = st.mon_proto == 1 ? "DMR" : st.mon_proto == 2 ? "NXDN48" : st.mon_proto == 3 ? "NXDN96" : "ALL";
    const unsigned cnt = static_cast<uint8_t>(ss.count);          // at most 16: the narrow type bounds the text for the compiler
    if (st.mon_cc != 255) std::snprintf(scan.plan_name, sizeof(scan.plan_name), "MONITOR %s CC%u (%u)", pn, static_cast<unsigned>(st.mon_cc), cnt);
    else std::snprintf(scan.plan_name, sizeof(scan.plan_name), "MONITOR %s (%u)", pn, cnt);
  }
  else std::snprintf(scan.plan_name, sizeof(scan.plan_name), "CUSTOM RANGE");
  if (ss.kind == dv::PlanKind::range && ss.count) {
    scan.range_start_hz = ss.range_start_hz; scan.range_step_hz = ss.range_step_hz;
    scan.range_end_hz = ss.range_end_hz;
  }
  scan.est_pass_seconds = static_cast<uint32_t>(ss.count * (ss.kind == dv::PlanKind::range ? 700u + 600u : 700u + 1500u) / 1000u);   // settle + quick or full dwell per channel; an estimate (a busy channel takes longer)
  scan.saved_channels = st.saved_n;
  scan.saved_capacity = dv::kMaxScanChannels;
  // Evidence on the current channel: sync-level means a decoder reported synchronisation since this visit began (never an identity).
  bool synced = false;
  Protocol sync_protocol = Protocol::unknown;
  if (active && !st.have_call) {
    if (rs.dmr_acquisitions > st.base_dmr) { synced = true; sync_protocol = Protocol::dmr; }
    else if (rs.nxdn96_frames > st.base_n96) { synced = true; sync_protocol = Protocol::nxdn96; }
    else if (rs.nxdn48_frames > st.base_n48) { synced = true; sync_protocol = Protocol::nxdn48; }
  }
  if (synced && ss.frequency_hz) st.visit_had_dv = true;
  if (synced && !st.visit_sync_logged && ss.frequency_hz) {
    st.visit_sync_logged = true;
    upsert_hit(st, sync_protocol, ss.frequency_hz, Evidence::sync, nullptr, true, g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0);
  }
  const Evidence cur_evidence = st.have_call ? s.evidence : synced ? Evidence::sync : Evidence::none;
  if (ss.state == dv::ScanState::failed) scan.stage = ScanStage::error;
  else if (ss.state == dv::ScanState::paused) scan.stage = st.p25f.phase() == dv_p25_follow::Phase::voice ? ScanStage::hold : ScanStage::paused;   // a followed P25 call is a hold, not a pause
  else if (ss.state == dv::ScanState::holding) scan.stage = ScanStage::hold;
  else if (active) scan.stage = !st.have_call ? (synced ? ScanStage::sync : ScanStage::scanning)
                                              : (s.evidence == Evidence::identity_valid ? ScanStage::identity : ScanStage::integrity);
  else scan.stage = can_scan ? ScanStage::ready : ScanStage::unavailable;
  for (uint8_t i = 0; i < st.led_n; ++i) {
    if (st.led_level[i] >= 2) { ++scan.validated; if (st.led_new[i]) ++scan.new_this_session; }
    else ++scan.candidates;
  }
  const bool diag = rs.running;
  const int32_t level = rs.level_milli > 0 ? static_cast<int32_t>(std::lround(200.0 * std::log10(rs.level_milli / 1000.0))) : 0;
  const bool trace_on = st.follow_on || st.scanner.active();
  if (!trace_on && s.rf_trace_on) { std::memset(st.follow_trace, 0, sizeof(st.follow_trace)); ++s.revision; }
  if (trace_on && static_cast<uint32_t>(now() - st.follow_trace_ms) >= 100u) {      // one RF level sample every tenth of a second, oldest first
    st.follow_trace_ms = now();
    std::memmove(st.follow_trace, st.follow_trace + 1, sizeof(st.follow_trace) - 1);
    const int v = rs.level_milli > 0 ? (level + 600) * 255 / 600 : 0;                         // -60 dB .. 0 dB over 0..255
    st.follow_trace[sizeof(st.follow_trace) - 1] = static_cast<uint8_t>(v < 1 ? 1 : v > 255 ? 255 : v);
    ++s.revision;
  }
  if (s.follow_active != st.follow_on || s.follow_lost != st.follow_lost || s.follow_frequency_hz != st.follow_hz || s.rf_trace_on != trace_on) ++s.revision;
  s.rf_trace_on = trace_on;
  s.follow_active = st.follow_on; s.follow_lost = st.follow_lost; s.follow_frequency_hz = st.follow_on ? st.follow_hz : 0;
  s.follow_protocol = static_cast<Protocol>(st.follow_proto); s.follow_area = st.follow_area; s.follow_area_valid = st.follow_area_valid;
  std::memcpy(s.follow_trace, st.follow_trace, sizeof(s.follow_trace));
  const bool saved_flags_changed = [&] {
    bool ch = false;
    for (size_t i = 0; i < s.scan_hit_count && i < kScanHits; ++i) {
      bool sv = false;
      for (uint8_t k = 0; k < st.saved_n; ++k) sv = sv || st.saved_hz[k] == s.scan_hits[i].frequency_hz;
      if (sv != s.scan_hits[i].saved) { s.scan_hits[i].saved = sv; ch = true; }
    }
    return ch;
  }();
  const uint32_t crc_fail = sd.dmr_crc_failures;
  const uint32_t fec_corr = sd.dmr_fec_corrected + static_cast<uint32_t>(vp.running ? vp.engine.stats.total_corrected_bits : 0ull);
  const bool changed = s.receiver != rx || s.scan.phase != scan.phase || s.scan.visited != scan.visited ||
      s.scan.current_frequency_hz != scan.current_frequency_hz || s.can_scan != can_scan || s.can_follow != can_follow || s.can_hold != active ||
      s.scan_on_hold != ss.manual_hold || s.sync_count != rs.dmr_acquisitions + rs.nxdn48_frames + rs.nxdn96_frames ||
      s.integrity_frames != rs.events || s.iq_drops != rs.loss_events || s.crc_failures != crc_fail ||
      s.fec_corrected != fec_corr || s.diagnostics_valid != diag ||
      s.relative_level_valid != (rs.level_milli > 0) || (rs.level_milli > 0 && std::abs(s.relative_level_tenths_db - level) >= 10) ||
      s.scan.stage != scan.stage || s.scan.mode != scan.mode || s.scan.channel_index != scan.channel_index ||
      s.scan.validated != scan.validated || s.scan.candidates != scan.candidates || s.scan.new_this_session != scan.new_this_session ||
      s.scan.passes != scan.passes || s.scan.plan_option != scan.plan_option || s.scan.plan_options != scan.plan_options ||
      s.scan.saved_channels != scan.saved_channels || std::strcmp(s.scan.plan_name, scan.plan_name) != 0 ||
      s.scan.planned != scan.planned || s.scan.est_pass_seconds != scan.est_pass_seconds || s.evidence != cur_evidence ||
      saved_flags_changed;
  s.receiver = rx;
  s.scan = scan;
  s.can_scan = can_scan;
  s.can_follow = can_follow;
  s.can_hold = s.can_skip = active;
  s.scan_on_hold = ss.manual_hold;
  s.sync_count = rs.dmr_acquisitions + rs.nxdn48_frames + rs.nxdn96_frames;
  s.integrity_frames = rs.events;
  s.iq_drops = rs.loss_events;
  s.crc_failures = crc_fail;
  s.fec_corrected = fec_corr;
  s.diagnostics_valid = diag;
  s.relative_level_valid = rs.level_milli > 0;
  s.relative_level_tenths_db = level;
  s.last_heard_available = true;
  s.systems_available = true;
  s.can_save_channel = g_hooks.save_plan != nullptr;     // the saved list is the existing `dv_plan` setting
  if (!st.have_call) { s.evidence = cur_evidence; if (synced) s.protocol = sync_protocol; }
  if (!st.have_call && ss.frequency_hz && active) {      // show the channel being examined; identity stays unknown
    s.frequency_hz = ss.frequency_hz; s.has_frequency = true;
  }
  if (system_list_key(st) != st.filled_list_key) {      // paged, filtered, sorted, or the other list came on screen: refill the rows
    fill_systems(st);
    ++s.revision;
  }
  {
    uint16_t found = 0, cand = 0, d_voice = 0, d_ctrl = 0;
    for (uint8_t i = 0; i < st.disc_n; ++i) {
      if (st.disc_seen[i] >= State::kDiscFound) {
        if (!st.disc_ghost[i]) ++found;
        if (st.disc_role_flags[i] & dv::kRoleVoice) ++d_voice;
        else if (st.disc_role_flags[i] & dv::kRoleControl) ++d_ctrl;
      } else {
        ++cand;
      }
    }
    const bool run = st.disc_running && (st.disc_phase == 1 || st.scanner.active());
    if (!run) { st.disc_running = false; st.disc_phase = 0; st.disc_paused = false; }
    const bool can_disc = st.band_mask != 0 && receiver_ok_for_discover(st);
    const bool sv = st.disc_phase == 1;
    const uint16_t sv_done = sv ? static_cast<uint16_t>(std::min<uint32_t>(st.survey.windows_done(), 65535u)) : 0;
    const uint16_t sv_total = sv ? static_cast<uint16_t>(std::min<uint32_t>(st.survey.windows_total(), 65535u)) : 0;
    const uint16_t sv_hot = static_cast<uint16_t>(st.disc_phase ? (sv ? st.survey.hot_count() : st.hot_n) : 0);
    const uint16_t sv_rate = static_cast<uint16_t>(st.disc_phase ? st.survey.rate() / 1000u : 0);
    const uint32_t sv_center = sv ? st.survey.current_center_hz() : 0;
    const uint16_t sv_pass = static_cast<uint16_t>(std::min<uint32_t>(st.survey_passes, 65535u));
    if (s.discover_running != run || s.discover_paused != st.disc_paused || s.discover_mode != st.disc_mode || s.discover_found != found || s.discover_candidates != cand || s.discover_saved != st.disc_saved ||
        s.discover_skipped != st.disc_skipped || s.discover_can_start != can_disc || s.discover_phase != st.disc_phase ||
        s.discover_voice != d_voice || s.discover_ctrl != d_ctrl || s.discover_neighbors != st.disc_neighbors ||
        s.live_role_flags != st.live_role_flags || s.live_has_sys != st.live_has_sys ||
        s.live_net_id != st.live_net_id || s.live_site_id != st.live_site_id ||
        s.survey_done != sv_done || s.survey_total != sv_total || s.survey_hot != sv_hot || s.survey_rate_khz != sv_rate ||
        s.survey_center_hz != sv_center || s.survey_passes != sv_pass)
      ++s.revision;
    s.discover_running = run; s.discover_paused = st.disc_paused; s.discover_mode = run ? st.disc_mode : 0u; s.discover_found = found; s.discover_candidates = cand;
    s.discover_voice = d_voice; s.discover_ctrl = d_ctrl; s.discover_neighbors = st.disc_neighbors;
    s.live_role_flags = st.live_role_flags; s.live_has_sys = st.live_has_sys;
    s.live_sys_model = st.live_sys_model; s.live_net_id = st.live_net_id; s.live_site_id = st.live_site_id;
    s.discover_saved = st.disc_saved; s.discover_skipped = st.disc_skipped; s.discover_can_start = can_disc;
    {
      uint32_t mhz[dv::kMaxScanChannels];
      uint8_t mmk[dv::kMaxScanChannels];
      const uint16_t mn = static_cast<uint16_t>(build_monitor_list(st, mhz, mmk, dv::kMaxScanChannels));
      const bool msel = st.plan_option == monitor_option(st);
      if (s.monitor_proto != st.mon_proto || s.monitor_entries != mn || s.monitor_selected != msel) ++s.revision;
      s.monitor_proto = st.mon_proto; s.monitor_entries = mn; s.monitor_selected = msel;
    }
    s.discover_phase = st.disc_phase; s.survey_done = sv_done; s.survey_total = sv_total; s.survey_hot = sv_hot;
    s.survey_rate_khz = sv_rate; s.survey_center_hz = sv_center; s.survey_passes = sv_pass;
  }
  if (changed) ++s.revision;
  rlap(8);
  refresh_voice(s, vp);
  refresh_plot(st, rs, sd, vp);
  rlap(9);
  {
    const uint32_t sp = s.voice.speech_frames;
    const uint32_t hz = st.scanner.status().frequency_hz;
    if (sp > st.voice_last_speech && hz) {
      size_t k = 0;
      while (k < st.voice_n && st.voice_hz[k] != hz) ++k;
      if (k == st.voice_n && st.voice_n < 4) st.voice_hz[st.voice_n++] = hz;
      record_confirmed_voice(st, st.voice_upgrade_pending && st.call_epoch == st.voice_confirmed_epoch && hz == st.voice_confirmed_hz);
    }
    if (s.voice.phase == VoicePhase::call_ended || s.voice.phase == VoicePhase::listening) st.voice_upgrade_pending = false;
    st.voice_last_speech = sp;
  }
  {
    const bool can = g_hooks.file_save && g_hooks.file_save_result && g_hooks.flag_store;
    const bool on = dv_voice_service::save_speech();
    if (s.can_save_speech != can || s.save_speech != on || s.speech_files != st.speech_files) ++s.revision;
    if (s.save_iq != dv_radio::iq_enabled() || s.iq_files != st.iq_files) ++s.revision;
    s.save_iq = dv_radio::iq_enabled(); s.iq_files = st.iq_files;
    s.can_save_speech = can; s.save_speech = on; s.speech_files = st.speech_files;
    if (s.save_log != st.log_on || (st.log_on && (st.elog.lines() >> 4) != (s.log_lines >> 4))) ++s.revision;      // the count moves the button text: update it every 16 lines at most
    s.save_log = st.log_on; s.log_lines = st.elog.lines();
    s.p25_follow = st.p25_follow; s.p25_skip_encrypted = st.p25_skip_enc; s.p25_modulation = st.p25_mod; s.p25_dwell_index = st.p25_dwell_index;
    std::snprintf(s.p25_system, sizeof(s.p25_system), "%s", st.p25_system);
    s.p25_delete_armed = st.p25_delete_armed;
    const uint16_t ch = static_cast<uint16_t>(std::min<size_t>(my_bands_channels(st), 65535));
    const uint16_t mins = static_cast<uint16_t>((my_bands_channels(st) * 1300u + 59999u) / 60000u);
    if (s.band_mask != st.band_mask || s.band_channels != ch || s.band_minutes != mins) ++s.revision;
    s.band_mask = st.band_mask; s.band_channels = ch; s.band_minutes = mins;
  }
}

void stop_scan(State& st) {
  st.p25f.stop(); st.rot_pinned = false;
  st.scanner.stop();
  dv_radio::stop();                 // gives the sample rate back to the receiver owner
  clear_call(st);
}

void stop_replay(State& st);
bool start_scan(State& st) {
  stop_replay(st);
  if (!g_hooks.receiver_ready || !g_hooks.receiver_ready() || st.scanner.plan_count() == 0) return false;
  install_radio_hooks();
  if (!dv_radio::start()) return false;
  if (!st.scanner.start(now())) { dv_radio::stop(); return false; }
  clear_call(st);
  return true;
}

void stop_replay(State& st) {
  if (!st.replaying && !st.replay_done) return;
  if (g_hooks.replay_close) g_hooks.replay_close();
  st.replaying = false;
  st.replay_done = false;
  dv_radio::stop();
}

// Feed the recorded file at real-time pace (240 kS/s CU8 = 480 bytes/ms) from the UI task. Never touches the receiver.
void pump_replay(State& st) {
  if (!st.replaying) return;
  // Real-time pace, bounded work per tick. If the UI task ever falls behind, the clock is re-anchored instead of bursting
  // through the backlog: a replay must never starve the main loop.
  const uint32_t t = now();
  uint64_t due = static_cast<uint64_t>(t - st.replay_start_ms) * 480u;
  if (due > st.replay_fed + 65536u) {
    st.replay_start_ms = t - static_cast<uint32_t>(st.replay_fed / 480u);
    due = st.replay_fed;
  }
  for (int i = 0; i < 4 && st.replay_fed < due; ++i) {
    const size_t n = g_hooks.replay_read ? g_hooks.replay_read(st.replay_buf, sizeof(st.replay_buf)) : 0;
    if (n == 0) {                                   // end of file (or a read error: treated the same, visibly stopped)
      if (g_hooks.replay_close) g_hooks.replay_close();
      st.replaying = false;
      st.replay_done = true;
      return;
    }
    dv_radio::feed_replay(st.replay_buf, n);
    st.replay_fed += n;
  }
}

bool start_replay(State& st, const char* path, uint32_t channel_hz) {
  if (!g_hooks.replay_open || !g_hooks.replay_read || channel_hz == 0) return false;
  stop_replay(st);
  if (st.scanner.active()) { st.scanner.stop(); }
  dv_radio::stop();
  install_radio_hooks();
  if (!dv_radio::start()) return false;
  if (!g_hooks.replay_open(path)) { dv_radio::stop(); return false; }
  if (!dv_radio::begin_replay(channel_hz)) { g_hooks.replay_close(); dv_radio::stop(); return false; }
  clear_call(st);
  st.replay_db.clear();             // a replay starts from an empty RAM table; the persistent database is untouched
  st.show_replay_db = true;
  fill_systems(st);
  st.replay_fed = 0;
  st.replay_start_ms = now();
  st.replaying = true;
  st.replay_done = false;
  return true;
}

// ---- DISCOVER with the wideband pre-screen -------------------------------------------------------------------------------------
// Survey the picked bands at the highest loss-free sample rate (many channels per tune), keep the channels clearly above the noise
// floor, decode those in batches of the saved-list size, then survey again. The decoders only ever see occupied channels.
// Prioritize high-yield digital-voice bands (VHF/UHF Business, Public Safety, 800/900) before ham/gov bands.
size_t my_bands_segments(const State& st, dv::Segment* seg, bool fine_625 = false) {
  static constexpr size_t kOrder[dv::kBandPresetCount] = {1, 2, 4, 9, 10, 11, 5, 8, 0, 3, 6, 7};
  size_t n = 0;
  for (size_t idx = 0; idx < dv::kBandPresetCount && n < dv::kMaxSegments; ++idx) {
    const size_t i = kOrder[idx];
    if ((st.band_mask >> i) & 1U) {
      const auto& p = dv::kBandPresets[i];
      const uint32_t step = fine_625 ? 6250u : p.step_hz;
      const uint32_t cnt = static_cast<uint32_t>((p.end_hz - p.start_hz) / step) + 1u;
      seg[n++] = {p.start_hz, step, cnt};
    }
  }
  return n;
}

bool skip_non_dv(uint32_t hz, void* ctx) noexcept {
  const State* st = static_cast<const State*>(ctx);
  if (!st || hz == 0) return false;
  for (uint16_t i = 0; i < st->non_dv_n; ++i) {
    if (st->non_dv_hz[i] == hz) return st->non_dv_cool[i] > 0u;
  }
  return false;
}

void note_disc_leave(State& st, uint32_t hz, bool had_dv) noexcept {
  if (hz == 0) return;
  if (had_dv) {
    for (uint16_t i = 0; i < st.non_dv_n; ++i) {
      if (st.non_dv_hz[i] == hz) { st.non_dv_misses[i] = 0; st.non_dv_cool[i] = 0; break; }
    }
    return;
  }
  // Never cool a channel already known to the persistent DB or session ledger.
  for (size_t i = 0; i < st.db.system_count(); ++i) {
    if (st.db.system(i).frequency_hz == hz) return;
  }
  for (uint8_t i = 0; i < st.led_n; ++i) {
    if (st.led_hz[i] == hz) return;
  }
  uint16_t slot = st.non_dv_n;
  for (uint16_t i = 0; i < st.non_dv_n; ++i) {
    if (st.non_dv_hz[i] == hz) { slot = i; break; }
  }
  if (slot == st.non_dv_n) {
    if (st.non_dv_n < State::kNonDvCap) {
      ++st.non_dv_n;
    } else {
      // Evict the entry with the lowest miss/cool priority.
      slot = 0;
      for (uint16_t i = 1; i < State::kNonDvCap; ++i) {
        if (st.non_dv_cool[i] < st.non_dv_cool[slot] ||
            (st.non_dv_cool[i] == st.non_dv_cool[slot] && st.non_dv_misses[i] < st.non_dv_misses[slot])) {
          slot = i;
        }
      }
    }
    st.non_dv_hz[slot] = hz;
    st.non_dv_misses[slot] = 0;
    st.non_dv_cool[slot] = 0;
  }
  if (st.non_dv_misses[slot] < 255u) ++st.non_dv_misses[slot];
  // After 2 consecutive non-DV visits, cool for 4 survey passes (re-checked on the 5th) so deeper channels get a turn.
  if (st.non_dv_misses[slot] >= 2u) st.non_dv_cool[slot] = 5u;
}

bool survey_pass(State& st) {
  for (uint16_t i = 0; i < st.non_dv_n; ++i) {
    if (st.non_dv_cool[i] > 0u) --st.non_dv_cool[i];
  }
  dv::Segment seg[dv::kMaxSegments];
  const bool deep = (st.disc_mode == 2u);
  dv_survey::Config cfg{};
  if (deep) {
    cfg.margin_db = 4.5f;
    cfg.frames = 16;
    cfg.peak_hold = true;
    cfg.capture_ms_max = 1400;
  } else {
    cfg.margin_db = 7.0f;
    cfg.frames = 8;
    cfg.peak_hold = false;
    cfg.capture_ms_max = 900;
  }
  st.survey.set_config(cfg);
  const size_t n = my_bands_segments(st, seg, deep);
  return n && st.sv_work && st.survey.start(seg, n, now(), st.sv_rate_idx);
}

bool begin_survey(State& st) {
  if (!g_hooks.tune || !g_hooks.lost_samples) return false;                 // no way to know a window was clean: use the plain sweep
  if (!st.sv_work) {
    void* mem = heap_caps_calloc(1, sizeof(dv_survey::Work), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!mem) return false;
    st.sv_work = static_cast<dv_survey::Work*>(mem);
    dv_survey::init(*st.sv_work);
  }
  st.survey.attach(st.sv_work);
  st.survey.set_skip_filter(&skip_non_dv, &st);
  dv_survey::install(&st.survey);
  st.sv_rate_idx = 0; st.survey_passes = 0; st.disc_passes_done = 0;
  st.hot_n = 0; st.hot_at = 0; st.batch_base = 0; st.sv_failed = false;
  st.non_dv_n = 0; st.visit_had_dv = false; st.last_disc_hz = 0;
  std::memset(st.non_dv_hz, 0, sizeof(st.non_dv_hz));
  std::memset(st.non_dv_misses, 0, sizeof(st.non_dv_misses));
  std::memset(st.non_dv_cool, 0, sizeof(st.non_dv_cool));
  stop_replay(st);
  install_radio_hooks();
  if (!dv_radio::start()) return false;                                     // the decoders are ready when the first hot channel is found
  clear_call(st);
  return survey_pass(st);
}

bool start_batch(State& st) {
  uint32_t plan[dv::kMaxScanChannels];
  size_t n = 0;
  while (n < dv::kMaxScanChannels && st.hot_at + n < st.hot_n) { plan[n] = st.hot_hz[st.hot_at + n]; ++n; }
  st.batch_base = st.hot_at;
  st.hot_at = static_cast<uint16_t>(st.hot_at + n);
  std::memset(st.plan_mask, 0, sizeof(st.plan_mask));                       // every protocol decoder rotates through each dwell
  const bool deep = (st.disc_mode == 2u);
  st.scanner.stop();
  st.scanner.set_settle_ms(250u);                                           // fast 250 ms settle (4+ USB blocks at 240 kS/s)
  st.scanner.set_quick_lists(true);                                         // survey-confirmed channels: quiet/ended bursts exit in 100 ms; analog exits after quick_ms
  st.scanner.set_dwell_ms(deep ? 2600u : 1500u);
  st.scanner.set_quick_ms(st.mask_override ? 600u : (deep ? 2450u : 950u)); // FAST: 1 full 3-proto cycle of processed IQ (quick waits for it); DEEP: longer
  st.scanner.set_control_hold_max_ms(deep ? 2500u : 2000u);                 // DISCOVER reads Net/Site + MBCs and moves on instead of stalling 20 s on silent CTRL
  if (!n || !st.scanner.set_plan(plan, n)) return false;
  install_radio_hooks();
  if (!dv_radio::start()) return false;                                     // a failed scan may have stopped it
  clear_call(st);
  return st.scanner.start(now());
}

void survey_release(State& st) {
  if (st.sv_rate_held && g_hooks.release) g_hooks.release();                // the survey's rate goes back to the normal one
  st.sv_rate_held = false;
}

void stop_discover(State& st) {
  st.survey.stop();
  st.disc_phase = 0;
  st.disc_running = false;
  st.disc_paused = false;
  st.last_disc_hz = 0;
  st.visit_had_dv = false;
  st.scanner.stop();
  st.scanner.set_quick_lists(false);
  dv_radio::stop();
  survey_release(st);
  apply_plan_option(st);                                                    // the scan plan goes back to MY BANDS
}

// The survey could not run cleanly (no rate stayed loss-free): the plain sweep of the picked bands takes over, and the page says so.
void survey_fallback(State& st) {
  st.sv_failed = true;
  st.survey.stop();
  st.disc_phase = 0;
  st.scanner.stop();
  dv_radio::stop();
  survey_release(st);
  apply_plan_option(st);
  if (!start_scan(st)) st.disc_running = false;
}

void run_discover(State& st) {
  if (st.disc_paused) return;
  if (st.disc_phase == 1) {
    uint32_t hz = 0, rate = 0;
    if (st.survey.service(now(), g_hooks.lost_samples ? g_hooks.lost_samples() : 0, &hz, &rate)) {
      const bool ok = g_hooks.tune && g_hooks.tune(hz, rate);
      if (ok) st.sv_rate_held = true;
      st.survey.tune_result(ok, now());
    }
    if (st.survey.failed()) { survey_fallback(st); return; }
    if (st.survey.finished()) {
      st.sv_rate_idx = st.survey.rate_index();                              // later passes start at the rate that worked
      ++st.survey_passes;
      st.hot_n = static_cast<uint16_t>(std::min<size_t>(st.survey.hot_count(), dv_survey::kMaxHot));
      for (uint16_t i = 0; i < st.hot_n; ++i) st.hot_hz[i] = st.survey.hot(i).hz;
      st.hot_at = 0;
      st.batch_base = 0;
      if (st.hot_n == 0) { ++st.disc_passes_done; if (!survey_pass(st)) survey_fallback(st); return; }   // a quiet pass: look again
      st.disc_phase = 2;
      if (!start_batch(st)) { st.disc_phase = 1; if (!survey_pass(st)) survey_fallback(st); }
    }
  } else if (st.disc_phase == 2) {
    const bool batch_done = !st.scanner.active() || st.scanner.status().passes >= 1;     // every channel of this batch was examined once
    if (batch_done) {
      note_disc_leave(st, st.last_disc_hz, st.visit_had_dv);
      st.last_disc_hz = 0;
      st.visit_had_dv = false;
      if (st.hot_at < st.hot_n && start_batch(st)) return;                  // the next batch of occupied channels
      ++st.disc_passes_done;
      st.scanner.stop();
      st.disc_phase = 1;                                                    // all of them checked: survey again
      if (!survey_pass(st)) survey_fallback(st);
    }
  }
}

// ---- DEVELOPMENT capture: tune, record the raw stream into 4 MB segments, write each through the shared SD writer, then the sidecar ----
// Returns nullptr when started, otherwise the reason it was refused.
const char* capture_begin(State& st, uint32_t center_hz, uint32_t rate, uint32_t seconds) {
  if (st.cap_phase || st.scanner.active() || st.disc_phase || st.replaying) return "busy: a scan, discovery, replay or capture is running";
  if (!g_hooks.tune || !g_hooks.file_save || !g_hooks.file_save_result) return "no tune or card hook";
  if (!g_hooks.receiver_ready || !g_hooks.receiver_ready()) return "no receiver";
  if (!st.cap_mem) st.cap_mem = static_cast<uint8_t*>(heap_caps_malloc(dv_capture::kMemBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!st.cap_mem) return "no memory for the 10 MB capture buffer";
  dv_radio::stop();                                                         // the decoders are not part of a raw capture
  if (!g_hooks.tune(center_hz, rate)) return "the receiver owner refused the tune or rate";
  st.sv_rate_held = true;                                                   // the rate is released at the end
  st.cap.attach(st.cap_mem);
  st.cap_center = center_hz; st.cap_rate = rate; st.cap_seconds = seconds;
  st.cap_saving = false;
  st.cap_settle_until = now() + 500;
  st.cap_phase = 1;
  dv_capture::install(&st.cap);
  return nullptr;
}

void capture_end(State& st) {
  st.cap.abort();
  dv_capture::install(nullptr);
  survey_release(st);
  st.cap_phase = 0;
  st.cap_saving = false;
}

void run_capture(State& st) {
  if (!st.cap_phase) return;
  if (st.cap_phase == 1 && static_cast<int32_t>(now() - st.cap_settle_until) >= 0) {
    dv_capture::Config c;
    c.center_hz = st.cap_center; c.rate = st.cap_rate; c.seconds = st.cap_seconds; c.utc = g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0;
    if (!st.cap.start(c, now())) { capture_end(st); return; }
    st.cap_phase = 2;
  }
  if (st.cap_phase == 2) st.cap.service(now());
  if (st.cap_saving) {
    const int r = g_hooks.file_save_result();
    if (r == 0) return;
    if (st.cap_phase == 3) { capture_end(st); return; }                    // the sidecar is on the card: finished
    st.cap.write_done(r == 1);
    st.cap_saving = false;
  }
  if (st.db_saving || st.rec_saving || st.heard_saving) return;             // the writer is shared: never two jobs at once
  if (st.cap_phase == 2 && st.cap.state() == dv_capture::State::done) {
    char path[96];
    const size_t n = st.cap.sidecar(st.cap_json, sizeof(st.cap_json));
    if (n && st.cap.sidecar_path(path, sizeof(path)) && g_hooks.file_save(path, nullptr, 0, st.cap_json, n)) { st.cap_phase = 3; st.cap_saving = true; }
    else if (!n) capture_end(st);
    return;
  }
  if (st.cap_phase == 2) {
    const uint8_t* d = nullptr; size_t n = 0; char path[96];
    if (st.cap.next(&d, &n, path, sizeof(path))) {
      if (g_hooks.file_save(path, nullptr, 0, d, n)) { st.cap.write_started(); st.cap_saving = true; }     // writer busy: asked again next tick
    }
  }
}

void run_scanner(State& st) {
  if (st.disc_phase) run_discover(st);
  if (st.cap_phase) run_capture(st);
  pump_replay(st);
  const auto rs = dv_radio::status();
  if (rs.loss_events != st.last_loss_events) {
    st.last_loss_events = rs.loss_events;
    st.scanner.stream_discontinuity(now());
  }
  dv::ScanInputs in;
  in.receiver_ready = g_hooks.receiver_ready && g_hooks.receiver_ready();
  in.verified_ms = rs.verified_ms;
  in.candidate = rs.candidate;
  in.identity_ms = rs.identity_ms;
  in.voice_ms = rs.voice_ms;
  in.landing_known = rs.metadata;
  in.landed = rs.landed;
  in.control_only_ready = (st.disc_phase == 2) && (st.live_role_flags == dv::kRoleControl) &&
                          st.live_has_sys && st.live_ctrl_since_ms != 0u &&
                          (now() - st.live_ctrl_since_ms >= 1500u);
  const bool fast_mon = (!st.disc_running && (st.plan_option == monitor_option(st) || (st.follow_on && st.follow_group_n > 1u)));
  const auto cur_ss = st.scanner.status();
  in.rf_quiet = st.rf_quiet.judge(cur_ss, rs, fast_mon, st.disc_phase == 0);
  // An "auto" entry cannot run every decoder at once (NXDN48 alone needs more than one core on the Tab5): it rotates them
  // through the dwell, restarting the decoder set at each switch so no decoder bridges a window it did not see.
  const uint32_t rot_ms = (st.disc_running && st.disc_mode == 2u) ? 400u : 300u;
  const auto rotating = [&st]() { return st.scanner.active() && !st.mask_override && !st.rot_pinned && entry_mask(st) == 0; };
  in.rotation_pending = rotating() && st.rotation.cycle_pending(rs.visit_listen_ms, rot_ms, rs.candidate_mask);
  dv::ScanStep step = st.scanner.service(now(), in);
  if (st.window_judge && !st.disc_running && !st.cap_phase) {   // pass quiet channels; a bounded number per tick
    for (int n = 0; n < 32 && step.tune && dv_radio::channel_quiet(step.tune_hz) && st.scanner.skip_quiet(now()); ++n)
      step = st.scanner.service(now(), in);
  }
  if (step.tune) {
    if (st.disc_phase == 2 && st.last_disc_hz != 0) note_disc_leave(st, st.last_disc_hz, st.visit_had_dv);
    const bool sweep = st.window_reuse && !st.disc_running && !st.cap_phase && cur_ss.kind == dv::PlanKind::range;
    const bool ok = dv_radio::tune_channel(step.tune_hz, sweep ? cur_ss.range_step_hz : 0u);
    const auto acq = dv_radio::acq_status();
    st.scanner.retune_result(ok, now(), ok && dv_radio::last_tune_reused() && (!acq.metadata || acq.landed));
    if (ok) {
      clear_call(st);                // new channel visit: nothing from the previous channel carries over
      st.visit_had_dv = false;
      st.last_disc_hz = (st.disc_phase == 2) ? step.tune_hz : 0;
      const uint8_t entry = entry_mask(st);
      st.rotation.restart();
      st.p25f.stop(); st.rot_pinned = false;     // a new channel visit: any P25 control-channel state belongs to the old channel
      dv_radio::set_protocol_mask(st.mask_override ? st.mask_override : entry ? entry : st.rotation.mask());
    }
  }
  if (rotating() && st.scanner.status().state == dv::ScanState::sampling && st.rotation.advance(rs.visit_listen_ms, rot_ms, rs.candidate_mask)) {
    dv_radio::set_protocol_mask(st.rotation.mask());
    dv_radio::request_decoder_reset();
  }
  if (!st.scanner.active() && dv_radio::running() && st.scanner.status().state != dv::ScanState::idle) {
    dv_radio::stop();               // failed (receiver removed / retune refused): release the rate, keep the reason visible
  }
  dv_radio::Event e;
  const uint32_t channel_hz = st.replaying || st.replay_done ? rs.channel_hz : st.scanner.status().frequency_hz;
  while (dv_radio::pop_event(&e)) {
    if (e.frequency_hz == channel_hz) { st.visit_had_dv = true; note_event(st, e); }   // an event from a previous channel visit is stale: dropped
  }
}

void leave_to_home() {
  close();
  if (g_hooks.go_home) g_hooks.go_home();
}

bool full_draw() {
  g_state->surface.enter();
  M5.Display.fillScreen(TFT_BLACK);
  return g_state->surface.draw(M5.Display, g_state->snapshot, overlay(), g_hooks.header_controls);
}

// Adds a verified signal's frequency (with its protocol's decoder) to the saved channel list. The renderer only offers this for a
// selected signal with integrity-validated evidence and a frequency; it is checked again here because serial calls it too.
bool save_hit(State& st, uint8_t index) {
  Snapshot& s = st.snapshot;
  if (!g_hooks.save_plan || index >= s.scan_hit_count || index >= kScanHits) return false;
  const ScanHit& h = s.scan_hits[index];
  if (h.evidence < Evidence::integrity_valid || !h.has_frequency) return false;
  for (uint8_t i = 0; i < st.saved_n; ++i) if (st.saved_hz[i] == h.frequency_hz) return false;
  if (st.saved_n >= dv::kMaxScanChannels) return false;
  st.saved_hz[st.saved_n] = h.frequency_hz;
  st.saved_mask[st.saved_n] = mask_for_protocol(h.protocol);
  ++st.saved_n;
  save_list(st);
  if (st.plan_option == 0) apply_plan_option(st);        // a no-op while scanning: the new channel joins the next time the list is loaded
  ++s.revision;
  return true;
}

void step_plan(State& st, int dir) {
  if (st.scanner.active()) return;
  const size_t n = plan_option_count(st);
  st.plan_option = static_cast<uint8_t>((st.plan_option + n + (dir > 0 ? 1 : n - 1)) % n);
  apply_plan_option(st);
  ++st.snapshot.revision;
}

// SAVE TO LIST: channels found in the last discovery run (at least State::kDiscFound sightings) join the saved scan list, each with
// its protocol's decoder. Nothing is written unless the user taps SAVE TO LIST; a full list skips the rest and says so.
void save_found(State& st) {
  if (!g_hooks.save_plan) return;
  uint16_t added = 0, skipped = 0;
  for (uint8_t i = 0; i < st.disc_n; ++i) {
    if (st.disc_seen[i] < State::kDiscFound || st.disc_ghost[i]) continue;
    bool have = false;
    for (uint8_t k = 0; k < st.saved_n; ++k) have = have || st.saved_hz[k] == st.disc_hz[i];
    if (have) continue;
    const uint8_t mask = mask_for_protocol(static_cast<Protocol>(st.disc_proto[i]));
    if (st.saved_n >= dv::kMaxScanChannels || mask == 0) { ++skipped; continue; }
    st.saved_hz[st.saved_n] = st.disc_hz[i];
    st.saved_mask[st.saved_n] = mask;
    ++st.saved_n;
    ++added;
  }
  if (added) save_list(st);
  st.disc_saved = added;
  st.disc_skipped = skipped;
  if (added && st.plan_option == 0) apply_plan_option(st);
}

// ---- FOLLOW: one channel, listened to continuously. A one-channel plan never retunes; the control-only release and the demotion are off. ----
bool follow_arm(State& st) {
  std::memset(st.plan_mask, 0, sizeof(st.plan_mask));
  if (st.follow_group_n > 1u) {
    if (!st.scanner.set_plan(st.follow_group_hz, st.follow_group_n)) return false;
    std::memcpy(st.plan_mask, st.follow_group_mask, st.follow_group_n);
    st.scanner.set_settle_ms(200u);
    st.scanner.set_quick_lists(true);
    st.scanner.set_quick_ms(600u);
    st.scanner.set_hold_ms(kMonitorHoldMs);
    st.scanner.set_control_hold_max_ms(2500u);
    st.scanner.set_demote(1, 5);
    return start_scan(st);
  }
  const uint32_t plan[1] = {st.follow_hz};
  if (!st.scanner.set_plan(plan, 1)) return false;
  st.plan_mask[0] = mask_for_protocol(static_cast<Protocol>(st.follow_proto));
  st.scanner.set_settle_ms(700u);
  st.scanner.set_control_hold_max_ms(60000);
  st.scanner.set_demote(0, 3);
  st.scanner.set_quick_lists(false);
  return start_scan(st);
}
bool follow_begin(State& st, uint32_t hz, Protocol pr, uint8_t area, bool area_valid,
                  const uint32_t* grp_hz = nullptr, const uint8_t* grp_mask = nullptr, uint8_t grp_n = 0) {
  if (hz == 0 || (mask_for_protocol(pr) == 0 && pr != Protocol::unknown)) return false;      // unknown = a frequency typed in: every decoder rotates through the dwell
  if (st.disc_phase) stop_discover(st);
  const bool was_scanning = st.scanner.active();
  if (was_scanning) stop_scan(st);
  if (!st.follow_on) st.follow_resume = was_scanning;
  st.follow_hz = hz; st.follow_proto = static_cast<uint8_t>(pr); st.follow_area = area; st.follow_area_valid = area_valid;
  st.follow_group_n = 0;
  if (grp_hz && grp_mask && grp_n > 1u) {
    st.follow_group_n = static_cast<uint8_t>(std::min<uint8_t>(grp_n, 16u));
    std::memcpy(st.follow_group_hz, grp_hz, st.follow_group_n * sizeof(uint32_t));
    std::memcpy(st.follow_group_mask, grp_mask, st.follow_group_n);
  }
  std::memset(st.follow_trace, 0, sizeof(st.follow_trace));
  st.follow_on = true;
  st.follow_lost = !follow_arm(st);                 // if the receiver is not ready yet, service_follow() keeps trying
  st.follow_retry_ms = now();
  ++st.snapshot.revision;
  return true;
}
void follow_end(State& st) {
  if (!st.follow_on) return;
  st.follow_on = false; st.follow_lost = false; st.follow_group_n = 0;
  stop_scan(st);
  apply_plan_option(st);                            // the plan that was selected before FOLLOW
  if (st.follow_resume) (void)start_scan(st);
  ++st.snapshot.revision;
}
// Called every tick: if the receiver stopped (USB hiccup, retune refused), try again every 3 s and say so on the screen.
void service_follow(State& st) {
  if (!st.follow_on) return;
  const bool running = st.scanner.active();
  const uint32_t t = now();
  if (running) { if (st.follow_lost) { st.follow_lost = false; ++st.snapshot.revision; } return; }
  if (!st.follow_lost) { st.follow_lost = true; ++st.snapshot.revision; }
  if (t - st.follow_retry_ms < 3000u) return;
  st.follow_retry_ms = t;
  st.scanner.stop();
  if (follow_arm(st)) { st.follow_lost = false; ++st.snapshot.revision; }
}

// MATCH: look the tuned frequency up, using what the decoder has verified (mode and NAC).
void run_match(State& st) {
  Snapshot& s = st.snapshot;
  // The channel being received (a followed P25 call is not where the snapshot's identity came from).
  const auto radio = dv_radio::status();
  const uint32_t hz = radio.running && radio.channel_hz ? radio.channel_hz
                      : s.has_frequency && s.frequency_hz ? s.frequency_hz : st.scanner.status().frequency_hz;
  // What was decoded counts only for the channel it came from.
  const bool verified = s.evidence >= Evidence::integrity_valid && s.has_frequency && s.frequency_hz == hz;
  uint8_t emission = 0;
  if (verified && (s.protocol == Protocol::p25_phase1 || s.protocol == Protocol::p25_phase2)) emission = freq_match::kEmissionP25;
  else if (verified && s.protocol == Protocol::dmr) emission = freq_match::kEmissionDmr;
  else if (verified && (s.protocol == Protocol::nxdn48 || s.protocol == Protocol::nxdn96)) emission = freq_match::kEmissionNxdn;
#if ORCSDR_BOARD_COREP4X
  freq_match_view::draw_searching(M5.Display, cui::kLeft, compact::kStrip.y, cui::kWidth, cui::kTabsY - 6 - compact::kStrip.y);
#else
  freq_match_view::draw_searching(M5.Display, layout::kContent.x, layout::kContent.y, layout::kContent.w, layout::kContent.h);
#endif
  st.match_channel = channel_of(st, hz);       // USE names this channel, wherever the receiver has gone by then
  st.surface.set_match_used(0);
  st.surface.set_match(freq_match_service::run(hz, freq_match::Context::land_mobile, emission,
                                               verified && s.nac_valid ? s.nac : 0));
  ++s.revision;
}

void apply_radio_action(State& st, const Action& a) {
  switch (a.kind) {
    case ActionKind::toggle_match: run_match(st); return;
    case ActionKind::use_match: {
      const freq_match::Report* r = st.surface.state().match_report;
      // Not while an abandoned save blocks the card: the pick would replace names that are not loaded yet.
      if (!r || a.value >= r->row_count || !st.match_channel.freq_hz || st.persist_blocked) { ++g_unapplied_actions; return; }
      st.picks.pick(st.match_channel, r->rows[a.value].name);
      st.picks_dirty = true;
      st.picks_next_ms = now();
      st.surface.set_match_used(static_cast<uint8_t>(a.value + 1));
      apply_picks(st);
      ++st.snapshot.revision;
      return;
    }
    case ActionKind::follow_system: {
      const Snapshot& s = st.snapshot;
      if (a.value >= s.observed_system_count || a.value >= kObservedSystems || !s.observed_systems[a.value].has_frequency) { ++g_unapplied_actions; return; }
      const ObservedSystem& o = s.observed_systems[a.value];
      const bool nx = o.protocol == Protocol::nxdn48 || o.protocol == Protocol::nxdn96;
      uint32_t ghz[16]{}; uint8_t gmk[16]{}; uint8_t gn = 0;
      if (o.network_sites > 1u) {
        const dv::Discovery& d = st.show_replay_db ? st.replay_db : st.db;
        const size_t idx = d.find_system(static_cast<uint8_t>(o.protocol), o.frequency_hz, nx ? o.ran : o.colour_code,
                                         nx ? dv::AreaKind::ran : dv::AreaKind::colour_code);
        const uint16_t net_uid = (idx != static_cast<size_t>(-1)) ? d.system(idx).network_uid : 0u;
        if (net_uid != 0u) {
          // Voice/Mixed sites first, then other confirmed sites in the same verified group.
          for (int pass = 0; pass < 2; ++pass) {
            for (size_t i = 0; i < d.system_count() && gn < 16u; ++i) {
              const dv::SystemRec& r = d.system(i);
              if (r.suspected_ghost || r.network_uid != net_uid || r.frequency_hz == 0u) continue;
              const bool voiced = (r.role_flags & dv::kRoleVoice) != 0u || r.voice_count > 0u || d.talkgroups_of(r.uid) > 0u;
              if ((pass == 0) != voiced) continue;
              const uint8_t mk = mask_for_protocol(static_cast<Protocol>(r.protocol));
              if (!mk) continue;
              bool dup = false;
              for (uint8_t k = 0; k < gn; ++k) if (ghz[k] == r.frequency_hz) { dup = true; break; }
              if (!dup) { ghz[gn] = r.frequency_hz; gmk[gn++] = mk; }
            }
          }
        }
      }
      if (!follow_begin(st, o.frequency_hz, o.protocol, nx ? o.ran : o.colour_code, nx ? o.ran_valid : o.colour_code_valid,
                        gn > 1u ? ghz : nullptr, gn > 1u ? gmk : nullptr, gn)) ++g_unapplied_actions;
      return;
    }
    case ActionKind::follow_history: {
      const Snapshot& s = st.snapshot;
      if (a.value >= s.history_count || a.value >= kHistory || !can_listen(s.history[a.value])) { ++g_unapplied_actions; return; }
      const Heard h = s.history[a.value];            // copied: stopping the scan can reorder the list
      const bool nx = h.protocol == Protocol::nxdn48 || h.protocol == Protocol::nxdn96;
      if (!follow_begin(st, h.frequency_hz, h.protocol, nx ? h.ran : h.colour_code, nx ? h.ran_valid : h.colour_code_valid)) ++g_unapplied_actions;
      return;
    }
    case ActionKind::follow_stop: follow_end(st); return;
    case ActionKind::tune_frequency:                 // a typed frequency (shared number pad): stay on that one channel with every decoder rotating
      if (a.arg < 24000000u || a.arg > 1766000000u || !follow_begin(st, a.arg, Protocol::unknown, 0, false)) ++g_unapplied_actions;
      return;
    default: break;
  }
  if (st.follow_on && (a.kind == ActionKind::scan || a.kind == ActionKind::discover_start)) follow_end(st);   // a scan or discovery ends FOLLOW first
  switch (a.kind) {
    case ActionKind::scan:
      if (st.disc_phase) stop_discover(st);
      else if (st.scanner.active()) stop_scan(st);
      else if (st.db.system_count() == 0 && st.saved_n == 0 && st.band_mask != 0 && receiver_ok_for_discover(st))
        apply_radio_action(st, Action{ActionKind::discover_start, 1});        // nothing is known yet and nothing was saved: there is nothing to listen on, so DISCOVER first (FAST)
      else (void)start_scan(st);
      break;
    case ActionKind::toggle_hold:
      st.scanner.toggle_manual_hold();
      if (st.p25f.phase() != dv_p25_follow::Phase::off) {          // on a P25 system HOLD also binds the talkgroup: the one playing, or the next one followed
        if (st.p25f.held_tg() != 0 || st.p25f.hold_pending()) st.p25f.release_hold();
        else if (st.p25f.phase() == dv_p25_follow::Phase::voice) st.p25f.hold_tg(st.p25f.talkgroup());
        else st.p25f.hold_next();
      }
      break;
    case ActionKind::skip_frequency: st.scanner.skip(now()); break;
    case ActionKind::plan_prev: step_plan(st, -1); break;
    case ActionKind::plan_next: step_plan(st, +1); break;
    case ActionKind::discover_start: {
      if (st.band_mask == 0 || !receiver_ok_for_discover(st)) { ++g_unapplied_actions; return; }
      if (st.disc_phase) stop_discover(st);
      if (st.scanner.active()) stop_scan(st);
      st.disc_mode = (a.value >= 1u && a.value <= 3u) ? a.value : 1u;        // 1=FAST, 2=DEEP, 3=EXHAUSTIVE
      st.plan_option = static_cast<uint8_t>(1 + dv::kBandPresetCount);       // MY BANDS: the bands picked in SETUP
      apply_plan_option(st);
      st.disc_n = 0; st.disc_saved = 0; st.disc_skipped = 0; st.disc_neighbors = 0; st.disc_paused = false;
      if (st.disc_mode != 3u && begin_survey(st)) { st.disc_phase = 1; st.disc_running = true; break; }
      stop_scan(st);                                                         // EXHAUSTIVE mode (or pre-screen unavailable): direct channel-by-channel sweep
      st.sv_failed = (st.disc_mode != 3u);
      dv::Segment seg[dv::kMaxSegments];
      const size_t sn = my_bands_segments(st, seg, false);
      if (sn) (void)st.scanner.set_ranges(seg, sn);
      st.scanner.set_settle_ms(250u);
      st.scanner.set_quick_ms(950u);
      st.scanner.set_control_hold_max_ms(2000u);
      if (!start_scan(st)) { ++g_unapplied_actions; return; }
      st.disc_running = true;
      break;
    }
    case ActionKind::monitor_filter:                 // SETUP > MONITOR: next protocol filter (ALL, DMR, NXDN48, NXDN96) and select the MONITOR plan; START is on SCAN
      if (st.scanner.active()) { ++g_unapplied_actions; return; }
      st.mon_proto = static_cast<uint8_t>((st.mon_proto + 1) % 4);
      st.plan_option = static_cast<uint8_t>(monitor_option(st));
      apply_plan_option(st);
      break;
    case ActionKind::discover_stop: if (st.disc_phase) stop_discover(st); else { stop_scan(st); st.disc_running = false; } break;
    case ActionKind::discover_save: save_found(st); break;
    case ActionKind::discover_pause:
      if (!st.disc_running) { ++g_unapplied_actions; return; }
      st.disc_paused = !st.disc_paused;
      if (st.disc_paused) st.scanner.pause();
      else {
        if (st.disc_phase == 1) st.survey.resume(now());
        st.p25_visit_ms = now();                           // paused time is not time spent on a P25 control channel
        if (st.p25f.phase() != dv_p25_follow::Phase::voice) st.scanner.resume(now());   // a followed call keeps the scan paused until it ends
      }
      break;
    case ActionKind::toggle_band: {
      if (a.value == kBandToggleAll) {
        st.band_mask = static_cast<uint16_t>((1u << dv::kBandPresetCount) - 1u);
      } else if (a.value == kBandToggleNone) {
        st.band_mask = 0u;
      } else if (a.value < dv::kBandPresetCount) {
        st.band_mask = static_cast<uint16_t>(st.band_mask ^ (1u << a.value));
      } else {
        ++g_unapplied_actions; return;
      }
      if (g_hooks.u32_store) g_hooks.u32_store("dv_bands", st.band_mask);
      if (st.plan_option == 1 + dv::kBandPresetCount) apply_plan_option(st);      // the plan follows the picker (a no-op while scanning)
      ++st.snapshot.revision;
      break;
    }
    case ActionKind::toggle_save_iq: {
      if (!g_hooks.flag_store) { ++g_unapplied_actions; return; }
      const bool on = !dv_radio::iq_enabled();
      dv_radio::iq_set_enabled(on);
      g_hooks.flag_store("dv_iq", dv_radio::iq_enabled());
      ++st.snapshot.revision;
      break;
    }
    case ActionKind::next_p25_system: {
      if (!g_hooks.p25_profile) { ++g_unapplied_actions; return; }
      char nm[40] = {};
      if (g_hooks.p25_profile(true, nm, sizeof(nm))) {
        std::snprintf(st.p25_system, sizeof(st.p25_system), "%s", nm);
        apply_p25_settings(st);                                 // the profile switch reconfigures the shared receiver: put the DV settings back
        (void)names_reload();                                   // the new system's talkgroup names
        ++st.snapshot.revision;
      }
      break;
    }
    case ActionKind::cycle_p25_dwell:
      st.p25_dwell_index = static_cast<uint8_t>((st.p25_dwell_index + 1u) % 5u);
      if (g_hooks.u32_store) g_hooks.u32_store("dv_p25", (st.p25_follow ? 1u : 0u) | (st.p25_skip_enc ? 2u : 0u) | (static_cast<uint32_t>(st.p25_mod) << 2) | (static_cast<uint32_t>(st.p25_dwell_index) << 4) | 128u);
      ++st.snapshot.revision;
      break;
    case ActionKind::import_p25_profile:
    case ActionKind::delete_p25_profile: {
      if (!g_hooks.p25_profile_op) { ++g_unapplied_actions; return; }
      if (a.kind == ActionKind::delete_p25_profile) {
        if (!st.p25_delete_armed) {         // first tap: arm, the second tap confirms
          st.p25_delete_armed = true; st.p25_delete_until_ms = now() + 4000u; ++st.snapshot.revision; break;
        }
      }
      st.p25_delete_armed = false;
      char nm[40] = {};
      if (g_hooks.p25_profile_op(a.kind == ActionKind::import_p25_profile ? 1 : 2, nm, sizeof(nm))) {
        std::snprintf(st.p25_system, sizeof(st.p25_system), "%s", nm);
        apply_p25_settings(st);
        (void)names_reload();
      }
      ++st.snapshot.revision;
      break;
    }
    case ActionKind::import_p25_channels:
      (void)import_p25_channels(st);
      break;
    case ActionKind::toggle_p25_follow:
    case ActionKind::toggle_p25_skip_encrypted:
    case ActionKind::cycle_p25_modulation: {
      if (a.kind == ActionKind::toggle_p25_follow) st.p25_follow = !st.p25_follow;
      else if (a.kind == ActionKind::toggle_p25_skip_encrypted) st.p25_skip_enc = !st.p25_skip_enc;
      else st.p25_mod = static_cast<uint8_t>((st.p25_mod + 1u) % 3u);
      apply_p25_settings(st);
      if (g_hooks.u32_store) g_hooks.u32_store("dv_p25", (st.p25_follow ? 1u : 0u) | (st.p25_skip_enc ? 2u : 0u) | (static_cast<uint32_t>(st.p25_mod) << 2) | (static_cast<uint32_t>(st.p25_dwell_index) << 4) | 128u);
      ++st.snapshot.revision;
      break;
    }
    case ActionKind::toggle_log_data: {
      if (!g_hooks.flag_store || !g_hooks.file_save) { ++g_unapplied_actions; return; }
      st.log_on = !st.log_on;
      g_hooks.flag_store("dv_log", st.log_on);
      ++st.snapshot.revision;
      break;
    }
    case ActionKind::toggle_save_speech: {
      if (!g_hooks.flag_store) { ++g_unapplied_actions; return; }
      const bool on = !dv_voice_service::save_speech();
      dv_voice_service::set_save_speech(on);
      g_hooks.flag_store("dv_rec", on);
      ++st.snapshot.revision;
      break;
    }
    case ActionKind::set_listen:
      if (a.value > 3) { ++g_unapplied_actions; return; }
      dv_voice_service::set_listen(static_cast<dv_voice::Listen>(a.value));
      st.snapshot.voice.listen = static_cast<ListenMode>(a.value);
      ++st.snapshot.audio_revision;
      return;
    case ActionKind::save_channel: if (!save_hit(st, a.value)) { ++g_unapplied_actions; return; } break;
    default: ++g_unapplied_actions; return;     // save / setup: no owner yet, never faked
  }
  ++st.actions_applied;
  ++st.snapshot.revision;
}
// The discovery database and Last Heard from the card.
void load_saved(State& st) {
  if (g_hooks.db_load) {
    if (!g_persist) g_persist = static_cast<char*>(heap_caps_malloc(dv::kMaxSerializedBytes + 64, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (g_persist) {
      const size_t n = g_hooks.db_load(g_persist, dv::kMaxSerializedBytes);
      if (n && n <= dv::kMaxSerializedBytes) (void)st.db.parse(g_persist, n);     // a corrupt file leaves the table empty
    }
  }
  st.db_saved_revision = st.db.revision();
  st.db_saved_structure = st.db.structure_revision();
  if (g_hooks.file_load) {
    if (!g_heard_buf) g_heard_buf = static_cast<char*>(heap_caps_malloc(dv_last_heard::kMaxSerializedBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (g_heard_buf) {
      const size_t n = g_hooks.file_load(dv_last_heard::kStoragePath, g_heard_buf, dv_last_heard::kMaxSerializedBytes);
      if (n && n <= dv_last_heard::kMaxSerializedBytes)
        st.snapshot.history_count = static_cast<uint8_t>(dv_last_heard::deserialize(g_heard_buf, n, st.snapshot.history, kHistory));
    }
  }
  if (g_hooks.file_load) {
    if (!g_picks_buf) g_picks_buf = static_cast<char*>(heap_caps_malloc(picked_names::kFileBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (g_picks_buf) {
      const size_t n = g_hooks.file_load(kPicksPath, g_picks_buf, picked_names::kFileBytes);
      if (n && n <= picked_names::kFileBytes) st.picks.load(g_picks_buf, n);
    }
  }
}
}  // namespace

void install(const Hooks& hooks) { g_hooks = hooks; }

void open() {
  if (g_state && g_state->background) {        // back from Home with the receiver still running: just show the screen again
    g_state->background = false;
    g_state->surface.set_plot(&g_state->plot);
    g_state->surface.set_keypad(&g_keypad_ops);
    screens::begin_transition(screens::Id::digital_voice, now());
    screens::finish_transition();
    if (!full_draw()) {
      ++g_open_failed;
      leave_to_home();
    }
    return;
  }
  if (!ensure_state()) {
    ++g_open_failed;
    if (g_hooks.go_home) g_hooks.go_home();
    return;
  }
  new (&g_state->snapshot) Snapshot();
  g_state->scanner = dv::Scanner();
  if (g_hooks.u32_load) g_state->band_mask = static_cast<uint16_t>(g_hooks.u32_load("dv_bands", g_state->band_mask) & ((1u << dv::kBandPresetCount) - 1u));
  start_voice_service();
  load_saved_plan();
  if (g_hooks.u32_load) {                       // P25 options from the last visit (default: follow on, skip encrypted on, demodulator AUTO)
    const uint32_t v = g_hooks.u32_load("dv_p25", 3u);
    g_state->p25_follow = (v & 1u) != 0; g_state->p25_skip_enc = (v & 2u) != 0; g_state->p25_mod = static_cast<uint8_t>((v >> 2) % 3u); g_state->p25_dwell_index = (v & 128u) && ((v >> 4) & 7u) < 5u ? static_cast<uint8_t>((v >> 4) & 7u) : 1u;   // bit 7 says the dwell was chosen; older saved values keep the 30 s default
  }
  if (g_hooks.p25_profile) { char nm[40] = {}; if (g_hooks.p25_profile(false, nm, sizeof(nm))) std::snprintf(g_state->p25_system, sizeof(g_state->p25_system), "%s", nm); }
  apply_p25_settings(*g_state);
  (void)names_reload();                         // talkgroup names from the SD card (empty when there are none: nothing is invented)
  g_state->db.clear();
  // A save abandoned by the last visit may still be reading the load buffers and writing the files: tick() loads once it
  // has finished, so opening never waits on the card.
  g_state->persist_blocked = g_hooks.save_orphaned && g_hooks.save_orphaned();
  if (!g_state->persist_blocked) load_saved(*g_state);
  else { g_state->db_saved_revision = g_state->db.revision(); g_state->db_saved_structure = g_state->db.structure_revision(); }
  fill_systems(*g_state);
  g_state->surface.set_plot(&g_state->plot);
  g_state->surface.set_keypad(&g_keypad_ops);
  refresh(*g_state);
  g_state->snapshot.revision = 1;
  screens::begin_transition(screens::Id::digital_voice, now());
  screens::finish_transition();
  if (!full_draw()) {
    ++g_open_failed;
    leave_to_home();
  }
}

void hide() {
  if (!g_state) return;
  // Nothing to keep when the receiver is not running: leave exactly as before.
  if (!dv_radio::running()) { close(); return; }
  g_state->background = true;                  // tick() keeps scanning and decoding; drawing is skipped (the screen is not ours)
  dv_spectrum::stop();                         // give the shared RF analyser back
  g_state->surface.leave();                    // not an active screen any more (other screens ask active())
}

bool in_background() { return g_state != nullptr && g_state->background; }

void close() {
  if (!g_state) return;
  dv_spectrum::stop();                         // give the shared RF analyser back before the receiver goes
  stop_replay(*g_state);
  service_persistence(*g_state, true);        // flush what was learned; the buffer outlives this call
  g_state->scanner.stop();
  service_candidates(*g_state, true);          // hands the last ledger to the writer; the buffer is global and outlives the screen
  for (uint32_t t0 = now(); (g_state->db_saving || g_state->cand_saving) && now() - t0 < 1500u;) {
    if (g_state->db_saving && g_hooks.db_save_result && g_hooks.db_save_result() != 0) g_state->db_saving = false;
    if (g_state->cand_saving && g_hooks.file_save_result && g_hooks.file_save_result() != 0) g_state->cand_saving = false;
  }
  service_last_heard(*g_state, true);          // flushes confirmed-voice Last Heard to SD; the buffer is global and outlives the screen
  // The writer is shared: a finished job nobody takes blocks every later card save until a reboot.
  for (uint32_t t0 = now(); g_state->heard_saving && now() - t0 < 2500u;) service_last_heard(*g_state, false);
  g_state->picks_next_ms = now();
  service_picks(*g_state);
  for (uint32_t t0 = now(); g_state->picks_saving && now() - t0 < 1500u;) service_picks(*g_state);
  g_state->survey.stop();
  dv_survey::install(nullptr);
  if (g_state->cap_phase) capture_end(*g_state);
  if (g_state->cap_mem) { heap_caps_free(g_state->cap_mem); g_state->cap_mem = nullptr; }
  for (uint32_t t0 = now(); now() - t0 < 20u;) {}                            // a block mid-copy in the DSP task finishes before the work memory goes
  if (g_state->sv_work) { heap_caps_free(g_state->sv_work); g_state->sv_work = nullptr; }
  for (uint32_t t0 = now(); g_state->log_saving && now() - t0 < 2500u;) {          // a log segment being written: the writer reads the buffer
    const int r = g_hooks.file_save_result ? g_hooks.file_save_result() : 2;
    if (r != 0) { g_state->elog.release(r == 1); g_state->log_saving = false; }
  }
  if (!g_state->log_saving) {
    if (g_state->elog_a) { heap_caps_free(g_state->elog_a); g_state->elog_a = nullptr; }
    if (g_state->elog_b) { heap_caps_free(g_state->elog_b); g_state->elog_b = nullptr; }
  }
  for (uint32_t t0 = now(); g_state->rec_saving && now() - t0 < (g_state->rec_is_iq ? 20000u : 2500u);) {   // let a recording being written finish: the writer reads the buffer
    const int r = g_hooks.file_save_result ? g_hooks.file_save_result() : 2;
    if (r != 0) {
      if (g_state->rec_is_iq) dv_radio::iq_release(r == 1); else dv_voice_service::speech_release(r == 1);
      g_state->rec_saving = false;
    }
  }
  dv_voice_service::stop();                   // releases the analogue audio path before the receiver is given back
  dv_radio::stop();
  survey_release(*g_state);                   // the survey's wide rate, if it still holds one
  g_state->surface.leave();
  // A save that outlasted its wait above has nobody left to collect it, which would block every later card save.
  if ((g_state->db_saving || g_state->cand_saving || g_state->heard_saving || g_state->log_saving ||
       g_state->rec_saving || g_state->cap_saving || g_state->picks_saving) && g_hooks.save_abandon)
    g_hooks.save_abandon();
  free_state();
}

namespace {
void service_persistence(State& st, bool final_flush) {
  if (st.persist_blocked || !g_hooks.db_save || !g_hooks.db_save_result) return;
  if (st.db_saving) {
    const int r = g_hooks.db_save_result();
    if (r == 0) return;
    st.db_saving = false;
    if (r == 1) ++st.db_saves; else ++st.db_save_failures;
  }
  if (st.db.revision() == st.db_saved_revision) return;
  // A new system, talkgroup or unit is written within 15 s; plain re-hearing (counts, last-seen) at most every 10 minutes.
  const uint32_t since = now() - st.db_last_save_ms;
  const bool structural = st.db.structure_revision() != st.db_saved_structure;
  if (!final_flush && (structural ? since < 15000u : since < 600000u)) return;
  if (!g_persist) g_persist = static_cast<char*>(heap_caps_malloc(dv::kMaxSerializedBytes + 64, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_persist) return;
  const size_t n = st.db.serialize(g_persist, dv::kMaxSerializedBytes + 64);
  if (n && g_hooks.db_save(g_persist, n)) {
    st.db_saving = true;
    st.db_saved_revision = st.db.revision();
    st.db_saved_structure = st.db.structure_revision();
    st.db_last_save_ms = now();
  }
}
}  // namespace

// Finished speech recordings go to the card through the same background writer as the discovery database (never both at once).
// Data log: lines are collected in two PSRAM buffers; a segment goes to the shared writer when half full or 30 s old (and, once the log is
// switched off, whatever is left). One writer job at a time: if it is busy the segment waits for the next tick.
void service_event_log(State& st, bool final_flush) {
  if (!g_hooks.file_save || !g_hooks.file_save_result) return;
  if (st.log_saving) {
    const int r = g_hooks.file_save_result();
    if (r == 0) return;
    st.elog.release(r == 1);
    st.log_saving = false;
    return;
  }
  if (st.log_on && !st.elog.active()) {                                       // first use: two 32 KiB buffers in PSRAM
    st.elog_a = static_cast<char*>(heap_caps_malloc(32768, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    st.elog_b = static_cast<char*>(heap_caps_malloc(32768, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (st.elog_a && st.elog_b) st.elog.begin(st.elog_a, st.elog_b, 32768, g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0);
    else { if (st.elog_a) heap_caps_free(st.elog_a); if (st.elog_b) heap_caps_free(st.elog_b); st.elog_a = st.elog_b = nullptr; st.log_on = false; }
    return;
  }
  if (!st.elog.active()) return;
  if (st.db_saving || st.rec_saving || st.cand_saving || st.heard_saving) return;   // the writer is shared: never two jobs at once
  const char* data = nullptr;
  size_t n = 0;
  char name[72];
  if (!st.elog.ready(&data, &n, name, sizeof(name), now(), final_flush || !st.log_on)) return;
  if (g_hooks.file_save(name, nullptr, 0, data, n)) { st.elog.saving(); st.log_saving = true; }   // busy: offered again on the next tick
}

void service_speech_save(State& st) {
  if (!g_hooks.file_save || !g_hooks.file_save_result) return;
  if (st.rec_saving) {
    const int r = g_hooks.file_save_result();
    if (r == 0) return;
    if (st.rec_is_iq) { dv_radio::iq_release(r == 1); if (r == 1) ++st.iq_files; }
    else { dv_voice_service::speech_release(r == 1); if (r == 1) ++st.speech_files; }
    st.rec_saving = false;
    return;
  }
  if (st.db_saving || st.heard_saving) return;
  const int16_t* pcm = nullptr;
  size_t n = 0;
  char name[72];
  uint8_t header[dv_speech_rec::kHeaderBytes];
  if (dv_voice_service::speech_ready(&pcm, &n, name, sizeof(name), header)) {
    if (g_hooks.file_save(name, header, sizeof(header), pcm, n * sizeof(int16_t))) { st.rec_saving = true; st.rec_is_iq = false; }   // busy: retried on the next tick
    return;
  }
  const uint8_t* iq = nullptr;
  size_t iq_bytes = 0;
  if (dv_radio::iq_ready(&iq, &iq_bytes, name, sizeof(name)) && g_hooks.file_save(name, nullptr, 0, iq, iq_bytes)) {
    dv_radio::iq_saving();
    st.rec_saving = true; st.rec_is_iq = true;
  }
}

namespace {
// Candidate log. One CSV per session; the buffer is a global that is never freed because the shared writer may still be reading it after the screen closes.
char* g_cand_buf = nullptr;
constexpr size_t kCandBytes = 4096;
size_t candidates_csv(const State& st, char* out, size_t cap) {
  size_t w = static_cast<size_t>(std::snprintf(out, cap, "frequency_hz,protocol,best_evidence,times_noted,last_utc\n"));
  for (uint8_t i = 0; i < st.led_n && w + 80 < cap; ++i) {
    const char* lv = st.led_level[i] >= 3 ? "identity" : st.led_level[i] == 2 ? "integrity" : "sync_only";
    w += static_cast<size_t>(std::snprintf(out + w, cap - w, "%lu,%s,%s,%u,%lu\n", static_cast<unsigned long>(st.led_hz[i]), protocol_name(static_cast<Protocol>(st.led_proto[i])), lv,
                                          static_cast<unsigned>(st.led_seen[i]), static_cast<unsigned long>(st.led_utc[i])));
  }
  return w;
}
void service_candidates(State& st, bool final_flush) {
  if (!g_hooks.file_save || !g_hooks.file_save_result) return;
  if (st.cand_saving) {
    const int r = g_hooks.file_save_result();
    if (r == 0) return;
    st.cand_saving = false;
    if (r == 1) ++st.cand_saves; else { ++st.cand_failures; st.cand_dirty = true; }     // a failed write is tried again even if nothing new arrives
    return;
  }
  if (!st.cand_dirty || st.led_n == 0) return;
  if (!final_flush && now() - st.cand_last_ms < 30000u) return;
  if (st.db_saving || st.rec_saving || st.cap_saving || st.cap_phase || st.heard_saving) return;   // the writer is shared: never two jobs at once
  if (st.persist_blocked) return;
  if (!g_cand_buf) g_cand_buf = static_cast<char*>(heap_caps_malloc(kCandBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_cand_buf) return;
  if (st.cand_session_utc == 0) st.cand_session_utc = g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0;
  char path[48];
  std::snprintf(path, sizeof(path), "/orcsdr/logs/dv_cand_%lu.csv", static_cast<unsigned long>(st.cand_session_utc ? st.cand_session_utc : 1u));
  const size_t n = candidates_csv(st, g_cand_buf, kCandBytes);
  if (g_hooks.file_save(path, nullptr, 0, g_cand_buf, n)) { st.cand_saving = true; st.cand_dirty = false; st.cand_last_ms = now(); }     // writer busy: tried again next tick
}
void service_last_heard(State& st, bool final_flush) {
  if (!g_hooks.file_save || !g_hooks.file_save_result) return;
  if (st.heard_saving) {
    const int r = g_hooks.file_save_result();
    if (r == 0) return;
    st.heard_saving = false;
    if (r == 1) ++st.heard_saves; else { ++st.heard_save_failures; st.heard_dirty = true; }
    return;
  }
  if (st.persist_blocked || !st.heard_dirty || st.snapshot.history_count == 0) return;
  if (!final_flush && now() - st.heard_last_save_ms < 10000u) return;
  if (st.db_saving || st.rec_saving || st.cap_saving || st.cap_phase || st.log_saving || st.cand_saving) return;
  if (!g_heard_buf) g_heard_buf = static_cast<char*>(heap_caps_malloc(dv_last_heard::kMaxSerializedBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_heard_buf) return;
  const size_t n = dv_last_heard::serialize(st.snapshot.history, st.snapshot.history_count, g_heard_buf, dv_last_heard::kMaxSerializedBytes);
  if (n && g_hooks.file_save(dv_last_heard::kStoragePath, nullptr, 0, g_heard_buf, n)) {
    st.heard_saving = true; st.heard_dirty = false; st.heard_last_save_ms = now();
  }
}
}  // namespace

void tick() {
  if (!g_state) return;
  {
    const uint32_t t_now = now();
    if (g_state->tick_last_ms) {
      const uint32_t gap = t_now - g_state->tick_last_ms;
      if (gap > g_state->tick_gap_max_ms) g_state->tick_gap_max_ms = gap;
      if (gap >= 100u) ++g_state->tick_slow;
    }
    g_state->tick_last_ms = t_now; ++g_state->tick_n;
  }
  // The abandoned save has finished: load now, unless this visit has already heard something (then stay blocked, so the
  // files are never replaced by less than they hold).
  if (g_state->persist_blocked && !g_hooks.save_orphaned() && g_state->db.revision() == g_state->db_saved_revision &&
      !g_state->heard_dirty && g_state->snapshot.history_count == 0) {
    load_saved(*g_state);
    g_state->persist_blocked = false;
    fill_systems(*g_state);
    ++g_state->snapshot.revision;
  }
  const uint32_t t_tick0 = g_hooks.micros ? g_hooks.micros() : 0;
  uint32_t cur_us[6]{};
  auto lap = [&](int k, uint32_t& t0) {
    if (!g_hooks.micros) return;
    const uint32_t t1 = g_hooks.micros();
    cur_us[k] = t1 - t0;
    if (t1 - t0 > g_state->tick_sec_max_us[k]) g_state->tick_sec_max_us[k] = t1 - t0;
    t0 = t1;
  };
  uint32_t t_lap = t_tick0;
  service_speech_save(*g_state); service_event_log(*g_state, false); lap(0, t_lap);
  service_candidates(*g_state, false); service_last_heard(*g_state, false); lap(1, t_lap);
  service_persistence(*g_state, false); service_picks(*g_state); lap(2, t_lap);
  service_follow(*g_state);
  service_p25_trunk(*g_state);
  run_scanner(*g_state); lap(3, t_lap);
  refresh(*g_state); apply_picks(*g_state); lap(4, t_lap);
  // update() also returns true when it correctly drew nothing; count only real model changes as repaints.
  const uint32_t t_render = g_hooks.micros ? g_hooks.micros() : 0;
  const bool drew = g_state->snapshot.revision != g_painted_revision;
  if (g_state->surface.update(M5.Display, g_state->snapshot, overlay()) && drew) {
    if (g_hooks.micros) {
      const uint32_t dt = g_hooks.micros() - t_render;
      g_render_us_total += dt; ++g_render_n; if (dt > g_render_us_max) g_render_us_max = dt;
      const size_t vi = static_cast<size_t>(g_state->surface.state().view) & 7u;
      ++g_state->rv_n[vi]; g_state->rv_total[vi] += dt; if (dt > g_state->rv_max[vi]) g_state->rv_max[vi] = dt; if (dt >= 100000u) ++g_state->rv_slow[vi];
    }
    g_painted_revision = g_state->snapshot.revision;
    ++g_repaints;
    screens::note_visible_update(screens::Id::digital_voice);
  }
  lap(5, t_lap);
  if (g_hooks.micros && g_hooks.micros() - t_tick0 >= 100000u) {
    uint32_t* r = g_state->slow_ring[g_state->slow_head]; g_state->slow_head = static_cast<uint8_t>((g_state->slow_head + 1) % 12);
    r[0] = now(); for (int k = 0; k < 6; ++k) r[k + 1] = cur_us[k] / 1000u;
  }
  if (g_hooks.micros) { const uint32_t busy = g_hooks.micros() - t_tick0; if (busy > g_state->tick_busy_max_us) g_state->tick_busy_max_us = busy; }
}

void draw(bool static_panel) {
  if (!g_state) return;
  if (static_panel) {
    screens::begin_transition(screens::Id::digital_voice, now());
    screens::finish_transition();
    if (!full_draw()) leave_to_home();
    return;
  }
  tick();
}

void touch(int32_t x, int32_t y) {
  if (!g_state) return;
  const Action action = g_state->surface.touch(x, y, g_state->snapshot, overlay());
  if (action.kind != ActionKind::none) apply_radio_action(*g_state, action);
}

bool active() { return g_state != nullptr && g_state->surface.active(); }

void describe(char* out, size_t size) {
  if (!out || size == 0) return;
  if (!g_state) {
    std::snprintf(out, size, "RTL_DV_UI open=0 open_failed=%lu", static_cast<unsigned long>(g_open_failed));
    return;
  }
  const UiState& ui = g_state->surface.state();
  const auto ss = g_state->scanner.status();
  std::snprintf(out, size,
                "RTL_DV_UI open=1 view=%u density=%u receiver=%s scan=%s plan=%u idx=%u visited=%lu holds=%lu passes=%lu "
                "manual_hold=%d can_scan=%u hist=%u systems=%u rev=%lu repaints=%lu applied=%lu unapplied=%lu "
                "db_sys=%u db_tg=%u db_units=%u db_saves=%lu db_save_fail=%lu db_saving=%d stage=%u mode=%u opt=%u/%u render_n=%lu render_avg_us=%lu render_max_us=%lu quick_skips=%lu control_releases=%lu segments=%u bands=0x%04x disc_run=%d disc_phase=%u disc_mode=%u sv_fail=%d sv_rate=%lu sv_done=%lu sv_tot=%lu sv_hot=%u sv_pass=%lu sv_skip=%lu non_dv=%u",
                static_cast<unsigned>(ui.view), static_cast<unsigned>(ui.density),
                receiver_name(g_state->snapshot.receiver), scan_phase_name(g_state->snapshot.scan.phase),
                static_cast<unsigned>(ss.count), static_cast<unsigned>(ss.index), static_cast<unsigned long>(ss.visited),
                static_cast<unsigned long>(ss.holds),
                static_cast<unsigned long>(g_state->disc_running && g_state->disc_phase != 0 ? g_state->disc_passes_done : ss.passes),
                ss.manual_hold ? 1 : 0,
                g_state->snapshot.can_scan ? 1u : 0u, static_cast<unsigned>(g_state->snapshot.history_count),
                static_cast<unsigned>(g_state->snapshot.observed_system_count),
                static_cast<unsigned long>(g_state->snapshot.revision), static_cast<unsigned long>(g_repaints),
                static_cast<unsigned long>(g_state->actions_applied), static_cast<unsigned long>(g_unapplied_actions),
                static_cast<unsigned>(g_state->db.system_count()), static_cast<unsigned>(g_state->db.talkgroup_count()),
                static_cast<unsigned>(g_state->db.subscriber_count()), static_cast<unsigned long>(g_state->db_saves),
                static_cast<unsigned long>(g_state->db_save_failures), g_state->db_saving ? 1 : 0,
                static_cast<unsigned>(g_state->snapshot.scan.stage), static_cast<unsigned>(g_state->snapshot.scan.mode),
                static_cast<unsigned>(g_state->plan_option), static_cast<unsigned>(plan_option_count(*g_state)),
                static_cast<unsigned long>(g_render_n), static_cast<unsigned long>(g_render_n ? g_render_us_total / g_render_n : 0),
                static_cast<unsigned long>(g_render_us_max), static_cast<unsigned long>(ss.quick_skips), static_cast<unsigned long>(ss.control_releases),
                static_cast<unsigned>(ss.segments), static_cast<unsigned>(g_state->band_mask),
                g_state->disc_running ? 1 : 0, static_cast<unsigned>(g_state->disc_phase), static_cast<unsigned>(g_state->disc_mode),
                g_state->sv_failed ? 1 : 0, static_cast<unsigned long>(g_state->survey.rate()),
                static_cast<unsigned long>(g_state->survey.windows_done()), static_cast<unsigned long>(g_state->survey.windows_total()),
                static_cast<unsigned>(g_state->disc_phase == 1 ? g_state->survey.hot_count() : g_state->hot_n),
                static_cast<unsigned long>(g_state->survey_passes), static_cast<unsigned long>(g_state->survey.skipped_channels()),
                static_cast<unsigned>(g_state->non_dv_n));
}

// ---- Scheduler probe (diagnostic): which task runs on each core, sampled every millisecond by a task on the other core. ----
#if defined(ESP_PLATFORM)
namespace {
struct ProbeSlot { char name[16]; uint32_t n; uint32_t max_run; };
constexpr int kProbeSlots = 24;
ProbeSlot* g_probe_tab[2] = {nullptr, nullptr};      // [core] = what ran on that core
uint32_t g_probe_total[2] = {0, 0};
volatile bool g_probe_run = false;
TaskHandle_t g_probe_task[2] = {nullptr, nullptr};
void probe_main(void* arg) {
  const int me = static_cast<int>(reinterpret_cast<intptr_t>(arg));
  const int other = 1 - me;
  int last_k = -1; uint32_t run_len = 0;
  while (g_probe_run) {
    TaskHandle_t h = xTaskGetCurrentTaskHandleForCore(other);
    const char* nm = h ? pcTaskGetName(h) : "?";
    ProbeSlot* tab = g_probe_tab[other];
    if (tab) {
      int k = 0;
      while (k < kProbeSlots && tab[k].n && std::strncmp(tab[k].name, nm, 15) != 0) ++k;
      if (k < kProbeSlots) {
        if (!tab[k].n) std::snprintf(tab[k].name, sizeof(tab[k].name), "%s", nm);
        ++tab[k].n;
        run_len = (k == last_k) ? run_len + 1 : 1;                 // consecutive samples of the same task: how long it held the core
        last_k = k;
        if (run_len > tab[k].max_run) tab[k].max_run = run_len;
      }
      ++g_probe_total[other];
    }
    vTaskDelay(1);
  }
  g_probe_task[me] = nullptr;
  vTaskDelete(nullptr);
}
bool probe_command(const char* op, void (*write_line)(const char*)) {
  if (std::strcmp(op, "START") == 0) {
    if (g_probe_run) { write_line("RTL_DV_PROBE_OK already running"); return true; }
    for (int c = 0; c < 2; ++c) {
      if (!g_probe_tab[c]) g_probe_tab[c] = static_cast<ProbeSlot*>(heap_caps_calloc(kProbeSlots, sizeof(ProbeSlot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (!g_probe_tab[c]) { write_line("RTL_DV_PROBE_ERROR no memory"); return true; }
      std::memset(g_probe_tab[c], 0, kProbeSlots * sizeof(ProbeSlot)); g_probe_total[c] = 0;
    }
    g_probe_run = true;
    for (int c = 0; c < 2; ++c) xTaskCreatePinnedToCore(probe_main, "dvprobe", 3072, reinterpret_cast<void*>(static_cast<intptr_t>(c)), configMAX_PRIORITIES - 1, &g_probe_task[c], c);
    write_line("RTL_DV_PROBE_OK started");
    return true;
  }
  if (std::strcmp(op, "STOP") == 0) { g_probe_run = false; write_line("RTL_DV_PROBE_OK stopping"); return true; }
  if (std::strcmp(op, "DUMP") == 0) {
    for (int c = 0; c < 2; ++c) {
      if (!g_probe_tab[c]) continue;
      char line[120];
      std::snprintf(line, sizeof(line), "RTL_DV_PROBE core=%d samples=%lu", c, static_cast<unsigned long>(g_probe_total[c]));
      write_line(line);
      for (int k = 0; k < kProbeSlots && g_probe_tab[c][k].n; ++k) {
        TaskHandle_t th = xTaskGetHandle(g_probe_tab[c][k].name);
        std::snprintf(line, sizeof(line), "RTL_DV_PROBE core=%d task=%s stack_free_hwm=%lu share_permille=%lu max_run_ms=%lu", c, g_probe_tab[c][k].name,
                      static_cast<unsigned long>(th ? uxTaskGetStackHighWaterMark(th) : 0),
                      static_cast<unsigned long>(g_probe_total[c] ? static_cast<uint64_t>(g_probe_tab[c][k].n) * 1000u / g_probe_total[c] : 0),
                      static_cast<unsigned long>(g_probe_tab[c][k].max_run));
        write_line(line);
      }
    }
    return true;
  }
  return false;
}
}  // namespace
#endif

bool handle_command(const char* command, bool authenticated, void (*write_line)(const char*)) {
  if (!command || !write_line || std::strncmp(command, "RTL_DV ", 7) != 0) return false;
  const char* arg = command + 7;
  char line[768];
  if (std::strncmp(arg, "AUDIO", 5) == 0) {
    return dv_voice_service::handle_command(arg, authenticated, write_line);
  }
  if (std::strcmp(arg, "SPEC") == 0) {          // the spectrum producer: is it on, how fresh is the newest frame, how many blocks did it have to drop
    if (!g_state) { write_line("RTL_DV_SPEC open=0"); return true; }
    State& st = *g_state;
    const bool have = dv_spectrum::read(&st.spec);
    std::snprintf(line, sizeof(line), "RTL_DV_SPEC active=%d have=%d seq=%lu age_ms=%lu epoch=%lu channel_hz=%lu center_hz=%lu fft=%u rbw_hz=%u drops=%lu",
                  dv_spectrum::active() ? 1 : 0, have ? 1 : 0, static_cast<unsigned long>(have ? st.spec.seq : 0u),
                  static_cast<unsigned long>(have ? static_cast<uint32_t>(now() - st.spec.t_ms) : 0u), static_cast<unsigned long>(have ? st.spec.epoch : 0u),
                  static_cast<unsigned long>(have ? st.spec.channel_hz : 0u), static_cast<unsigned long>(have ? st.spec.center_hz : 0u),
                  static_cast<unsigned>(have ? st.spec.fft_size : 0u), static_cast<unsigned>(have ? st.spec.rbw_hz : 0u), static_cast<unsigned long>(dv_spectrum::input_drops()));
    write_line(line);
    const uint32_t pn = signal_view::g_prof_n ? signal_view::g_prof_n : 1u;      // average microseconds per graph repaint: trace compose, trace+waterfall+small split
    std::snprintf(line, sizeof(line), "RTL_DV_SPEC_WHY drop_not_scanning=%lu drop_rx_stopped=%lu drop_inactive=%lu drop_nochan=%lu drop_noframe=%lu drop_other_chan=%lu drop_stale=%lu read_fail=%lu max_age_ms=%lu last_ms=%lu wf_restart_stream=%lu wf_restart_invalid=%lu wf_restart_first=%lu",
                  static_cast<unsigned long>(g_spec_drop[1]), static_cast<unsigned long>(g_spec_drop[2]), static_cast<unsigned long>(g_spec_drop[3]), static_cast<unsigned long>(g_spec_drop[4]), static_cast<unsigned long>(g_spec_drop[5]), static_cast<unsigned long>(g_spec_drop[6]), static_cast<unsigned long>(g_spec_drop[7]), static_cast<unsigned long>(g_spec_read_fail), static_cast<unsigned long>(g_spec_age_max), static_cast<unsigned long>(g_spec_drop_ms),
                  static_cast<unsigned long>(signal_view::g_restart[0]), static_cast<unsigned long>(signal_view::g_restart[1]), static_cast<unsigned long>(signal_view::g_restart[2]));
    write_line(line);
    std::snprintf(line, sizeof(line), "RTL_DV_SPEC_PROF repaints=%lu trace_us=%lu spectrum_rest_us=%lu small_plots_us=%lu", static_cast<unsigned long>(signal_view::g_prof_n),
                  static_cast<unsigned long>(signal_view::g_prof_us[0] / pn), static_cast<unsigned long>(signal_view::g_prof_us[1] / pn), static_cast<unsigned long>(signal_view::g_prof_us[2] / pn));
    write_line(line);
    signal_view::g_prof_us[0] = signal_view::g_prof_us[1] = signal_view::g_prof_us[2] = 0; signal_view::g_prof_n = 0;
    return true;
  }
  if (std::strcmp(arg, "STATUS") == 0) {
    describe(line, sizeof(line));
    write_line(line);
    dv_radio::format_status(line, sizeof(line));
    write_line(line);
    {
      const auto d = dv_radio::dstar_stats_time();     // cost of the D-STAR decoder on the worker
      std::snprintf(line, sizeof(line), "RTL_DV_DSTAR_CPU us=%llu samples=%llu core_permille=%llu", static_cast<unsigned long long>(d.us),
                    static_cast<unsigned long long>(d.samples), static_cast<unsigned long long>(d.samples ? d.us * 48ull / d.samples : 0ull));
      write_line(line);
      const auto y = dv_radio::ysf_stats_time();       // cost of the System Fusion decoder on the worker
      std::snprintf(line, sizeof(line), "RTL_DV_YSF_CPU us=%llu samples=%llu core_permille=%llu", static_cast<unsigned long long>(y.us),
                    static_cast<unsigned long long>(y.samples), static_cast<unsigned long long>(y.samples ? y.us * 48ull / y.samples : 0ull));
      write_line(line);
    }
    return true;
  }
  if (!authenticated) {
    write_line("RTL_DV_ERROR auth_required");
    return true;
  }
  if (!g_state) {
    write_line("RTL_DV_ERROR dashboard_not_open (RTL_UI OPEN DIGITAL_VOICE first)");
    return true;
  }
  State& st = *g_state;
  if (std::strncmp(arg, "CAPTURE", 7) == 0) {            // development: record the raw live stream to the card
    const char* a = arg + 7;
    while (*a == ' ') ++a;
    char line[300];
    if (std::strcmp(a, "STOP") == 0) { st.cap.stop(); write_line("RTL_DV_CAPTURE_OK stopping (remaining segments are written)"); return true; }
    if (*a == 0 || std::strcmp(a, "STATUS") == 0) {
      std::snprintf(line, sizeof(line), "RTL_DV_CAPTURE phase=%u center_hz=%lu rate=%lu captured=%llu dropped=%llu drop_events=%lu wrong_rate=%lu written=%lu failed=%lu writing=%d",
                    static_cast<unsigned>(st.cap_phase), static_cast<unsigned long>(st.cap.center_hz()), static_cast<unsigned long>(st.cap.rate()),
                    static_cast<unsigned long long>(st.cap.bytes_captured()), static_cast<unsigned long long>(st.cap.bytes_dropped()),
                    static_cast<unsigned long>(st.cap.drop_events()), static_cast<unsigned long>(st.cap.wrong_rate_blocks()),
                    static_cast<unsigned long>(st.cap.segments_written()), static_cast<unsigned long>(st.cap.segments_failed()), st.cap_saving ? 1 : 0);
      write_line(line);
      return true;
    }
    char* end = nullptr;
    const double mhz = std::strtod(a, &end);
    const long ksps = std::strtol(end, &end, 10);
    const long secs = std::strtol(end, &end, 10);
    const uint32_t rate = static_cast<uint32_t>(ksps * 1000);
    const bool rate_ok = rate == 240000 || rate == 1024000 || rate == 1536000 || rate == 2048000 || rate == 2400000 || rate == 2560000;
    if (!rate_ok || mhz < 24.0 || mhz > 1766.0 || secs < 1 || secs > static_cast<long>(dv_capture::kMaxSeconds)) {
      write_line("RTL_DV_CAPTURE_INVALID use RTL_DV CAPTURE <MHz> <ksps: 240|1024|1536|2048|2400|2560> <seconds 1-120> | STOP | STATUS  (scan and discovery stopped)");
      return true;
    }
    const char* why = capture_begin(st, static_cast<uint32_t>(std::llround(mhz * 1e6)), rate, static_cast<uint32_t>(secs));
    if (why) std::snprintf(line, sizeof(line), "RTL_DV_CAPTURE_REFUSED %s", why);
    else std::snprintf(line, sizeof(line), "RTL_DV_CAPTURE_OK started (files /orcsdr/captures/cap_*.cu8 + .json; status: RTL_DV CAPTURE STATUS)");
    write_line(line);
    ++st.snapshot.revision;
    return true;
  }
  if (std::strcmp(arg, "CANDIDATES") == 0) {            // the session ledger (every channel that showed activity, with the best evidence), and where it is saved
    char line[160];
    std::snprintf(line, sizeof(line), "RTL_DV_CANDIDATES n=%u saves=%lu failures=%lu saving=%d dirty=%d file=/orcsdr/logs/dv_cand_%lu.csv", static_cast<unsigned>(st.led_n), static_cast<unsigned long>(st.cand_saves),
                  static_cast<unsigned long>(st.cand_failures), st.cand_saving ? 1 : 0, st.cand_dirty ? 1 : 0, static_cast<unsigned long>(st.cand_session_utc));
    write_line(line);
    for (uint8_t i = 0; i < st.led_n; ++i) {
      std::snprintf(line, sizeof(line), "RTL_DV_CAND %u hz=%lu proto=%s level=%u seen=%u utc=%lu", static_cast<unsigned>(i), static_cast<unsigned long>(st.led_hz[i]),
                    protocol_name(static_cast<Protocol>(st.led_proto[i])), static_cast<unsigned>(st.led_level[i]), static_cast<unsigned>(st.led_seen[i]), static_cast<unsigned long>(st.led_utc[i]));
      write_line(line);
    }
    return true;
  }
#if defined(ESP_PLATFORM)
  if (std::strncmp(arg, "PROBE ", 6) == 0) { if (probe_command(arg + 6, write_line)) return true; }
#endif
  if (std::strncmp(arg, "ACQ", 3) == 0 && (arg[3] == '\0' || arg[3] == ' ')) {   // driver acquisition path: RTL_DV ACQ ...
    if (g_hooks.acq_command) g_hooks.acq_command(arg + 3, write_line);
    else write_line("RTL_DV_ACQ_ERROR not available");
    return true;
  }
  if (std::strncmp(arg, "REUSE", 5) == 0) {                // sweep inside the captured window: RTL_DV REUSE ON|OFF|JUDGE|STATUS
    dv_reuse::command(arg + 5, st.window_reuse, st.window_judge,
                      {dv_radio::window_moves(), st.scanner.status().window_skips, dv_judge::blocks(), dv_judge::us_avg(), dv_judge::us_max()}, write_line);
    if (st.window_judge != dv_judge::on() && !dv_judge::set(st.window_judge)) { st.window_judge = false; write_line("RTL_DV_REUSE_ERROR no memory"); }
    return true;
  }
  if (std::strncmp(arg, "WINDOW", 6) == 0) { dv_window_probe::command(arg + 6, write_line); return true; }   // dev measurement
  if (std::strncmp(arg, "SETTLE", 6) == 0) { dv_settle_probe::command(arg + 6, write_line); return true; }   // dev measurement
  if (std::strncmp(arg, "LOG", 3) == 0) {                  // data log: RTL_DV LOG ON | OFF | STATUS
    const char* q = arg + 3;
    while (*q == ' ') ++q;
    if (std::strcmp(q, "ON") == 0 || std::strcmp(q, "OFF") == 0) {
      if (!g_hooks.flag_store || !g_hooks.file_save) { write_line("RTL_DV_LOG_ERROR no storage"); return true; }
      st.log_on = std::strcmp(q, "ON") == 0; g_hooks.flag_store("dv_log", st.log_on); ++st.snapshot.revision;
    }
    char line[160];
    std::snprintf(line, sizeof(line), "RTL_DV_LOG on=%d active=%d lines=%lu dropped=%lu segments_saved=%lu segments_failed=%lu bytes_saved=%lu saving=%d session=%lu", st.log_on ? 1 : 0, st.elog.active() ? 1 : 0,
                  static_cast<unsigned long>(st.elog.lines()), static_cast<unsigned long>(st.elog.dropped()), static_cast<unsigned long>(st.elog.segments_saved()),
                  static_cast<unsigned long>(st.elog.segments_failed()), static_cast<unsigned long>(st.elog.bytes_saved()), st.log_saving ? 1 : 0, static_cast<unsigned long>(st.elog.session()));
    write_line(line);
    return true;
  }
  if (std::strncmp(arg, "RENDER", 6) == 0) {              // repaint cost per view: RTL_DV RENDER | RESET
    if (std::strstr(arg, "RESET")) {
      for (int i = 0; i < 8; ++i) { st.rv_n[i] = st.rv_max[i] = st.rv_slow[i] = 0; st.rv_total[i] = 0; }
      st.tick_n = st.tick_gap_max_ms = st.tick_slow = st.tick_busy_max_us = 0; st.tick_last_ms = 0;
      for (int i = 0; i < 10; ++i) st.tick_sec_max_us[i] = 0;
      std::memset(st.slow_ring, 0, sizeof(st.slow_ring)); st.slow_head = 0;
      write_line("RTL_DV_RENDER_OK reset"); return true;
    }
    for (int i = 0; i < 12; ++i) {
      const uint32_t* r = st.slow_ring[i];
      if (!r[0]) continue;
      char sl[120];
      std::snprintf(sl, sizeof(sl), "RTL_DV_SLOW t=%lu speech=%lu cand=%lu persist=%lu scanner=%lu refresh=%lu draw=%lu", static_cast<unsigned long>(r[0]), static_cast<unsigned long>(r[1]),
                    static_cast<unsigned long>(r[2]), static_cast<unsigned long>(r[3]), static_cast<unsigned long>(r[4]), static_cast<unsigned long>(r[5]), static_cast<unsigned long>(r[6]));
      write_line(sl);
    }
    { char tl[220]; std::snprintf(tl, sizeof(tl), "RTL_DV_TICKS n=%lu gap_max_ms=%lu gaps_100ms=%lu tick_busy_max_us=%lu sec_us=%lu/%lu/%lu/%lu/%lu/%lu refresh_us=%lu/%lu/%lu/%lu", static_cast<unsigned long>(st.tick_n),
                                  static_cast<unsigned long>(st.tick_gap_max_ms), static_cast<unsigned long>(st.tick_slow), static_cast<unsigned long>(st.tick_busy_max_us),
                                  static_cast<unsigned long>(st.tick_sec_max_us[0]), static_cast<unsigned long>(st.tick_sec_max_us[1]), static_cast<unsigned long>(st.tick_sec_max_us[2]),
                                  static_cast<unsigned long>(st.tick_sec_max_us[3]), static_cast<unsigned long>(st.tick_sec_max_us[4]), static_cast<unsigned long>(st.tick_sec_max_us[5]),
                                  static_cast<unsigned long>(st.tick_sec_max_us[6]), static_cast<unsigned long>(st.tick_sec_max_us[7]), static_cast<unsigned long>(st.tick_sec_max_us[8]), static_cast<unsigned long>(st.tick_sec_max_us[9])); write_line(tl); }
    for (int i = 0; i < 8; ++i) {
      char line[120];
      std::snprintf(line, sizeof(line), "RTL_DV_RENDER view=%d n=%lu avg_us=%lu max_us=%lu slow100ms=%lu", i, static_cast<unsigned long>(st.rv_n[i]),
                    static_cast<unsigned long>(st.rv_n[i] ? st.rv_total[i] / st.rv_n[i] : 0), static_cast<unsigned long>(st.rv_max[i]), static_cast<unsigned long>(st.rv_slow[i]));
      write_line(line);
    }
    return true;
  }
  if (std::strncmp(arg, "FOLLOW", 6) == 0) {              // stay on one channel: RTL_DV FOLLOW <hz> | STOP
    const char* q = arg + 6;
    while (*q == ' ') ++q;
    if (std::strcmp(q, "STOP") == 0) { follow_end(st); write_line("RTL_DV_FOLLOW_OK stopped"); return true; }
    char* endp = nullptr;
    const unsigned long hz = std::strtoul(q, &endp, 10);
    if (endp == q || hz < 24000000ul || hz > 1766000000ul) { write_line("RTL_DV_FOLLOW_INVALID use RTL_DV FOLLOW <hz> | STOP"); return true; }
    Protocol pr = Protocol::dmr; uint8_t area = 0; bool av = false;
    for (size_t i = 0; i < st.db.system_count(); ++i) {                       // the protocol and area of a known system on that frequency
      const dv::SystemRec& r = st.db.system(i);
      if (r.frequency_hz == hz) { pr = static_cast<Protocol>(r.protocol); area = r.area; av = r.area_kind != dv::AreaKind::none; break; }
    }
    if (!follow_begin(st, static_cast<uint32_t>(hz), pr, area, av)) { write_line("RTL_DV_FOLLOW_REFUSED"); return true; }
    char line[96];
    std::snprintf(line, sizeof(line), "RTL_DV_FOLLOW_OK hz=%lu proto=%u lost=%d", hz, static_cast<unsigned>(st.follow_proto), st.follow_lost ? 1 : 0);
    write_line(line);
    return true;
  }
  if (std::strncmp(arg, "MONITOR", 7) == 0) {            // scan only the discovered systems: RTL_DV MONITOR [ALL|DMR|NXDN48|NXDN96] [CC n|RAN n]
    const char* a = arg + 7;
    while (*a == ' ') ++a;
    char line[300];
    if (*a) {
      if (st.scanner.active()) { write_line("RTL_DV_MONITOR_REFUSED stop the scan first"); return true; }
      char w1[12] = {0};
      int used = 0;
      const int k = std::sscanf(a, "%11s%n", w1, &used);
      const uint8_t proto = std::strcmp(w1, "DMR") == 0 ? 1 : std::strcmp(w1, "NXDN48") == 0 ? 2 : std::strcmp(w1, "NXDN96") == 0 ? 3 : 0;
      const char* r = a + (k == 1 ? used : 0);
      while (*r == ' ') ++r;
      long cc = -1, minh = -1;
      bool bad = k != 1 || (proto == 0 && std::strcmp(w1, "ALL") != 0);
      while (!bad && *r) {                                    // optional, in any order: "CC n" / "CC13", "RAN n" / "RAN2", "MIN n" (minimum hits)
        const bool is_min = std::strncmp(r, "MIN", 3) == 0;
        if (std::strncmp(r, "CC", 2) == 0) r += 2; else if (std::strncmp(r, "RAN", 3) == 0 || is_min) r += 3; else { bad = true; break; }
        while (*r == ' ') ++r;
        char* end = nullptr;
        const long v = std::strtol(r, &end, 10);
        if (end == r || v < 0 || (is_min ? v > 1000000 : v > 63)) { bad = true; break; }
        (is_min ? minh : cc) = v;
        r = end;
        while (*r == ' ') ++r;
      }
      if (bad) {
        write_line("RTL_DV_MONITOR_INVALID use RTL_DV MONITOR [ALL|DMR|NXDN48|NXDN96] [CC n | RAN n] [MIN hits]");
        return true;
      }
      st.mon_proto = proto;
      st.mon_cc = cc >= 0 ? static_cast<uint8_t>(cc) : 255;
      st.mon_min_hits = minh >= 0 ? static_cast<uint16_t>(std::min<long>(minh, 65535)) : 1;
      st.plan_option = static_cast<uint8_t>(monitor_option(st));
      apply_plan_option(st);
      ++st.snapshot.revision;
    }
    std::snprintf(line, sizeof(line), "RTL_DV_MONITOR hold_ms=%lu control_hold_ms=%lu proto=%u cc=%u min_hits=%u entries=%u selected=%d", static_cast<unsigned long>(st.scanner.hold_ms()), static_cast<unsigned long>(st.scanner.control_hold_max_ms()), static_cast<unsigned>(st.mon_proto), static_cast<unsigned>(st.mon_cc), static_cast<unsigned>(st.mon_min_hits),
                  static_cast<unsigned>(st.plan_option == monitor_option(st) ? st.scanner.plan_count() : 0u), st.plan_option == monitor_option(st) ? 1 : 0);
    write_line(line);
    if (st.plan_option == monitor_option(st))
      for (size_t i = 0; i < st.scanner.plan_count(); ++i) {
        std::snprintf(line, sizeof(line), "RTL_DV_MONITOR_ENTRY %u hz=%lu mask=%u", static_cast<unsigned>(i), static_cast<unsigned long>(st.scanner.plan_at(i)), static_cast<unsigned>(st.plan_mask[i]));
        write_line(line);
      }
    return true;
  }
  if (std::strcmp(arg, "DB CLEAR") == 0) {      // owner action: forget everything learned (and the file at the next save)
    st.db.clear(); st.replay_db.clear(); fill_systems(st); ++st.snapshot.revision;
    write_line("RTL_DV_DB_OK cleared");
    return true;
  }
  if (std::strcmp(arg, "DB LEARN_REPLAY ON") == 0 || std::strcmp(arg, "DB LEARN_REPLAY OFF") == 0) {
    st.learn_replay = std::strcmp(arg, "DB LEARN_REPLAY ON") == 0;
    write_line(st.learn_replay ? "RTL_DV_DB_OK replay_learning_on (recorded captures now feed the persistent database)"
                               : "RTL_DV_DB_OK replay_learning_off");
    return true;
  }
  if (std::strcmp(arg, "DB SAVE") == 0) {
    service_persistence(st, true);
    write_line(st.db_saving ? "RTL_DV_DB_OK save_started" : "RTL_DV_DB_OK nothing_to_save_or_busy");
    return true;
  }
  if (std::strncmp(arg, "PLAN ", 5) == 0) {
    uint32_t plan[dv::kMaxScanChannels];
    uint8_t masks[dv::kMaxScanChannels];
    const size_t n = parse_plan(arg + 5, plan, masks, dv::kMaxScanChannels);
    if (n == 0 || st.scanner.active() || !st.scanner.set_plan(plan, n)) {
      write_line("RTL_DV_PLAN_INVALID use RTL_DV PLAN <MHz[:dmr|nxdn48|nxdn96|p25|ysf|dstar|auto],... 1-16 entries, 24 MHz..1.766 GHz, scan stopped>");
      return true;
    }
    std::memcpy(st.plan_mask, masks, sizeof(masks));
    std::memcpy(st.saved_hz, plan, sizeof(plan));          // PLAN replaces the saved channel list and selects it
    std::memcpy(st.saved_mask, masks, sizeof(masks));
    st.saved_n = static_cast<uint8_t>(n);
    st.plan_option = 0;
    if (g_hooks.save_plan) g_hooks.save_plan(arg + 5);
    std::snprintf(line, sizeof(line), "RTL_DV_PLAN_OK channels=%u", static_cast<unsigned>(n));
    write_line(line);
    ++st.snapshot.revision;
    return true;
  }
  if (std::strncmp(arg, "RANGE ", 6) == 0) {         // RTL_DV RANGE <start MHz> <end MHz> <step kHz>: a custom scan range, selected immediately
    double a = 0, b = 0, k = 0;
    if (std::sscanf(arg + 6, "%lf %lf %lf", &a, &b, &k) != 3 || st.scanner.active() || k < 6.25 || b < a) {
      write_line("RTL_DV_RANGE_INVALID use RTL_DV RANGE <start MHz> <end MHz> <step kHz>, step >= 6.25, scan stopped");
      return true;
    }
    const uint32_t start = static_cast<uint32_t>(std::llround(a * 1e6)), step = static_cast<uint32_t>(std::llround(k * 1e3));
    const size_t count = static_cast<size_t>(std::llround((b - a) * 1e6 / step)) + 1;
    if (!st.scanner.set_range(start, step, count)) { write_line("RTL_DV_RANGE_INVALID outside 24 MHz..1.766 GHz or more than 12288 channels"); return true; }
    st.custom_start = start; st.custom_step = step; st.custom_count = count;
    st.plan_option = static_cast<uint8_t>(2 + dv::kBandPresetCount);
    std::snprintf(line, sizeof(line), "RTL_DV_RANGE_OK channels=%u est_pass_s=%u", static_cast<unsigned>(count), static_cast<unsigned>(count * 2200u / 1000u));
    write_line(line);
    ++st.snapshot.revision;
    return true;
  }
  if (std::strncmp(arg, "PRESET ", 7) == 0) {       // RTL_DV PRESET <n>: 0 = saved list, 1..N = built-in band range (same as the PLAN buttons)
    const int n = std::atoi(arg + 7);
    if (st.scanner.active() || n < 0 || static_cast<size_t>(n) >= plan_option_count(st)) { write_line("RTL_DV_PRESET_INVALID stop the scan; 0..N"); return true; }
    st.plan_option = static_cast<uint8_t>(n);
    apply_plan_option(st);
    std::snprintf(line, sizeof(line), "RTL_DV_PRESET_OK option=%d channels=%u", n, static_cast<unsigned>(st.scanner.plan_count()));
    write_line(line);
    ++st.snapshot.revision;
    return true;
  }
  if (std::strncmp(arg, "SAVE ", 5) == 0) {         // RTL_DV SAVE <discovered-signal index>: same handler as the SAVE button
    const bool ok = save_hit(st, static_cast<uint8_t>(std::atoi(arg + 5)));
    write_line(ok ? "RTL_DV_SAVE_OK added to the saved channel list" : "RTL_DV_SAVE_REFUSED needs a verified signal with a frequency, not already saved, list not full");
    return true;
  }
  if (std::strcmp(arg, "P25 IMPORT") == 0) {         // add the active P25 profile's control channels to the saved scan list
    const size_t n = import_p25_channels(st);
    std::snprintf(line, sizeof(line), "RTL_DV_P25_IMPORT added=%lu saved=%u", static_cast<unsigned long>(n), static_cast<unsigned>(st.saved_n));
    write_line(line);
    return true;
  }
  if (std::strncmp(arg, "NAMES", 5) == 0) {         // RTL_DV NAMES [RELOAD] | NAMES FIND <id>: the talkgroup name table (SD card files, real data only)
    if (std::strncmp(arg, "NAMES RELOAD", 12) == 0) (void)names_reload();
    if (std::strncmp(arg, "NAMES FIND ", 11) == 0) {
      const uint32_t id = static_cast<uint32_t>(std::strtoul(arg + 11, nullptr, 10));
      const char* nm = dv_names::find(id);
      std::snprintf(line, sizeof(line), "RTL_DV_NAMES id=%lu name=\"%s\"", static_cast<unsigned long>(id), nm ? nm : "");
    } else {
      std::snprintf(line, sizeof(line), "RTL_DV_NAMES count=%lu", static_cast<unsigned long>(dv_names::count()));
    }
    write_line(line);
    return true;
  }
  if (std::strcmp(arg, "P25") == 0) {              // Phase 0 measurement: what the P25 stage consumed and what the shared p25core decoded
    const dv_radio::P25Stats ps = dv_radio::p25_stats();
    const p25core::Snapshot sn = p25core::snapshot();
    std::snprintf(line, sizeof(line),
                  "RTL_DV_P25 stack_free_min=%lu mask=%u us=%llu samples=%llu us_per_sample_x1000=%llu mod=%s sync=%d identity=%d nac=%03X wacn=%05lX sysid=%03X nid_good=%lu nid_failed=%lu tsbk_good=%lu tsbk_failed=%lu lock_q=%.1f timing=%.3f carrier_hz=%.1f rate_hz=%.1f grants=%d tg=%u",
#if defined(ESP_PLATFORM)
                  static_cast<unsigned long>(dv_radio::worker_stack_free_min()),
#else
                  0ul,
#endif
                  static_cast<unsigned>(dv_radio::status().mask), static_cast<unsigned long long>(ps.us), static_cast<unsigned long long>(ps.samples),
                  static_cast<unsigned long long>(ps.samples ? ps.us * 1000ull / ps.samples : 0ull), p25core::modulation_name(sn.selected_modulation),
                  sn.frame_sync ? 1 : 0, sn.identity_valid ? 1 : 0, static_cast<unsigned>(sn.nac), static_cast<unsigned long>(sn.wacn), static_cast<unsigned>(sn.system_id),
                  static_cast<unsigned long>(sn.nid_good), static_cast<unsigned long>(sn.nid_failed), static_cast<unsigned long>(sn.tsbk_good), static_cast<unsigned long>(sn.tsbk_failed),
                  static_cast<double>(sn.lock_quality_percent), static_cast<double>(sn.timing_error), static_cast<double>(sn.carrier_error_hz), static_cast<double>(sn.decode_rate_hz),
                  sn.current_grant.valid ? 1 : 0, static_cast<unsigned>(sn.current_grant.talkgroup));
    write_line(line);
    {
      const dv_p25::Stats p2 = dv_p25::stats();
      static const char* const kPhase[] = {"off", "control", "voice"};
      std::snprintf(line, sizeof(line),
                    "RTL_DV_P25_FOLLOW phase=%s control_hz=%lu voice_hz=%lu tg=%u calls=%lu ret_no_voice=%lu ret_hang=%lu hold_tg=%u hold_pending=%d ret_encrypted=%lu events_identity=%lu events_grant=%lu voice_frames=%lu voice_dropped=%lu pinned=%d",
                    kPhase[static_cast<unsigned>(st.p25f.phase())], static_cast<unsigned long>(st.p25f.control_hz()), static_cast<unsigned long>(st.p25f.voice_hz()),
                    static_cast<unsigned>(st.p25f.talkgroup()), static_cast<unsigned long>(st.p25f.calls()), static_cast<unsigned long>(st.p25f.returns_no_voice()),
                    static_cast<unsigned long>(st.p25f.returns_hang()), static_cast<unsigned>(st.p25f.held_tg()), st.p25f.hold_pending() ? 1 : 0, static_cast<unsigned long>(st.p25f.returns_encrypted()), static_cast<unsigned long>(p2.identity_events),
                    static_cast<unsigned long>(p2.grant_events), static_cast<unsigned long>(p2.voice_frames), static_cast<unsigned long>(p2.voice_dropped), st.rot_pinned ? 1 : 0);
      write_line(line);
      const dv_p25p2::Stats tdma = dv_p25p2::stats();
      const dv_p25p2::Activity heard = dv_p25p2::activity();
      std::snprintf(line, sizeof(line), "RTL_DV_P25P2 live=%d armed=%d follows=%lu slots=%lu checked=%lu voice_bursts=%lu released=%lu withheld=%lu dropped=%lu no_memory=%lu",
                    dv_p25p2::kLiveAudio ? 1 : 0, dv_p25p2::armed() ? 1 : 0, static_cast<unsigned long>(tdma.follows), static_cast<unsigned long>(tdma.slots),
                    static_cast<unsigned long>(heard.checked), static_cast<unsigned long>(heard.voice_bursts), static_cast<unsigned long>(tdma.released),
                    static_cast<unsigned long>(tdma.withheld), static_cast<unsigned long>(tdma.dropped), static_cast<unsigned long>(tdma.no_memory));
      write_line(line);
      const dv_p25p2::Load busy = dv_p25p2::load();
      std::snprintf(line, sizeof(line), "RTL_DV_P25P2_LOAD samples=%lu decode_us=%lu chunk_us_max=%lu chunk_samples=%lu frames=%lu synth_us=%lu synth_us_max=%lu",
                    static_cast<unsigned long>(busy.samples), static_cast<unsigned long>(busy.decode_us), static_cast<unsigned long>(busy.chunk_us_max),
                    static_cast<unsigned long>(busy.chunk_samples), static_cast<unsigned long>(busy.frames), static_cast<unsigned long>(busy.synth_us),
                    static_cast<unsigned long>(busy.synth_us_max));
      write_line(line);
    }
    return true;
  }
  if (std::strncmp(arg, "MASK ", 5) == 0) {
    const int m = std::atoi(arg + 5);
    if (m < 1 || m > 63) { write_line("RTL_DV_MASK_INVALID 1..63 (1=DMR 2=NXDN48 4=NXDN96 8=P25 16=YSF 32=D-STAR measurement)"); return true; }
    st.mask_override = static_cast<uint8_t>(m);
    dv_radio::set_protocol_mask(static_cast<uint8_t>(m));
    dv_radio::request_decoder_reset();
    write_line("RTL_DV_MASK_OK (override: forces these decoders on every channel)");
    return true;
  }
  if (std::strncmp(arg, "IQ ", 3) == 0) {          // development IQ capture: RTL_DV IQ ON|OFF|SNAP|STATUS
    const char* op = arg + 3;
    if (std::strcmp(op, "ON") == 0 || std::strcmp(op, "OFF") == 0) {
      dv_radio::iq_set_enabled(op[1] == 'N');
      if (g_hooks.flag_store) g_hooks.flag_store("dv_iq", dv_radio::iq_enabled());
      ++st.snapshot.revision;
    } else if (std::strcmp(op, "SNAP") == 0) {
      if (!dv_radio::iq_enabled()) { write_line("RTL_DV_IQ_REFUSED turn it on first: RTL_DV IQ ON"); return true; }
      dv_radio::iq_snap();
    }
    const auto q = dv_radio::iq_stats();
    std::snprintf(line, sizeof(line), "RTL_DV_IQ enabled=%d triggers=%lu saved=%lu failed=%lu skipped_busy=%lu skipped_cooldown=%lu skipped_limit=%lu files_this_visit=%u",
                  dv_radio::iq_enabled() ? 1 : 0, static_cast<unsigned long>(q.triggers), static_cast<unsigned long>(q.saved), static_cast<unsigned long>(q.failed),
                  static_cast<unsigned long>(q.skipped_busy), static_cast<unsigned long>(q.skipped_cooldown), static_cast<unsigned long>(q.skipped_limit),
                  static_cast<unsigned>(st.iq_files));
    write_line(line);
    return true;
  }
  if (std::strncmp(arg, "DISCOVER ", 9) == 0) {
    const char* op = arg + 9;
    Action a{};
    if (std::strcmp(op, "FAST") == 0) { a.kind = ActionKind::discover_start; a.value = 1; }
    else if (std::strcmp(op, "DEEP") == 0) { a.kind = ActionKind::discover_start; a.value = 2; }
    else if (std::strcmp(op, "FULL") == 0) { a.kind = ActionKind::discover_start; a.value = 3; }
    else if (std::strcmp(op, "STOP") == 0) { a.kind = ActionKind::discover_stop; }
    else if (std::strcmp(op, "PAUSE") == 0) { a.kind = ActionKind::discover_pause; }
    else { write_line("RTL_DV_DISCOVER_INVALID use RTL_DV DISCOVER FAST|DEEP|FULL|STOP|PAUSE"); return true; }
    apply_radio_action(st, a);
    std::snprintf(line, sizeof(line), "RTL_DV_DISCOVER_OK running=%d phase=%u mode=%u sv_fail=%d",
                  st.disc_running ? 1 : 0, static_cast<unsigned>(st.disc_phase),
                  static_cast<unsigned>(st.disc_mode), st.sv_failed ? 1 : 0);
    write_line(line);
    return true;
  }
  if (std::strncmp(arg, "SCAN ", 5) == 0) {
    const char* op = arg + 5;
    if (std::strcmp(op, "START") == 0) {
      write_line(start_scan(st) ? "RTL_DV_SCAN_OK started" : "RTL_DV_SCAN_REFUSED (needs receiver + plan)");
    } else if (std::strcmp(op, "STOP") == 0) { stop_scan(st); write_line("RTL_DV_SCAN_OK stopped");
    } else if (std::strcmp(op, "PAUSE") == 0) { st.scanner.pause(); write_line("RTL_DV_SCAN_OK paused");
    } else if (std::strcmp(op, "RESUME") == 0) { st.scanner.resume(now()); write_line("RTL_DV_SCAN_OK resumed");
    } else if (std::strcmp(op, "HOLD") == 0) { st.scanner.toggle_manual_hold(); write_line("RTL_DV_SCAN_OK hold_toggled");
    } else if (std::strcmp(op, "SKIP") == 0) { st.scanner.skip(now()); write_line("RTL_DV_SCAN_OK skipped");
    } else { write_line("RTL_DV_SCAN_INVALID"); }
    ++st.snapshot.revision;
    return true;
  }
  if (std::strncmp(arg, "REPLAY ", 7) == 0) {
    const char* a = arg + 7;
    if (std::strcmp(a, "STOP") == 0) { stop_replay(st); write_line("RTL_DV_REPLAY_OK stopped"); return true; }
    char path[96];
    unsigned long hz = 0;
    if (std::sscanf(a, "%95s %lu", path, &hz) != 2 || hz < 24000000ul || hz > 1766000000ul) {
      write_line("RTL_DV_REPLAY_INVALID use RTL_DV REPLAY <sd path of 240kS/s CU8, channel 60 kHz above centre> <channel Hz> | STOP");
      return true;
    }
    write_line(start_replay(st, path, static_cast<uint32_t>(hz)) ? "RTL_DV_REPLAY_OK started (events are labelled REPLAY)"
                                                               : "RTL_DV_REPLAY_REFUSED (file or memory)");
    ++st.snapshot.revision;
    return true;
  }
  write_line("RTL_DV_UNKNOWN");
  return true;
}

}  // namespace orcsdr::digital_voice_app
