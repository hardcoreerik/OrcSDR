// CoreP4X 480x480 Digital Voice dashboard: lifecycle, the context strip, the help and MATCH dialogs, and touch routing. The seven
// pages are in digital_voice_pages_compact.inc and digital_voice_live_compact.inc.
#include "digital_voice_compact.hpp"

#include "../core/freq_match.hpp"
#include "dv_bandplan.hpp"
#include "dv_p25p2.hpp"
#include "screen_controller.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orcsdr::digital_voice_ui {
namespace {

using namespace compact;
using live_common::scan_is_running;
static_assert(kBandCount == static_cast<int>(dv::kBandPresetCount) && kListRows == static_cast<int>(kScanHits) &&
              kListRows == static_cast<int>(kObservedSystems));

constexpr screens::Id kOwner = screens::Id::digital_voice;
constexpr const char* kTabs[kTabCount] = {"DISCOV.", "SCAN", "LIVE", "HEARD", "SYSTEMS", "SIGNAL", "SETUP"};
constexpr View kTabView[kTabCount] = {View::discover, View::explore, View::live, View::last_heard,
                                      View::systems, View::signal, View::setup};
constexpr uint8_t kSetupPages = 3;
constexpr uint32_t kMinHz = 24000000u, kMaxHz = 1766000000u;

using Text = char[96];

template <class... Args>
void put(Text& out, const char* format, Args... args) {
  std::snprintf(out, sizeof(out), format, args...);
}
unsigned long ul(uint32_t v) { return static_cast<unsigned long>(v); }

void mhz6(char (&out)[32], uint32_t hz) { std::snprintf(out, sizeof(out), "%lu.%06lu MHz", ul(hz / 1000000u), ul(hz % 1000000u)); }
void mhz4(char (&out)[32], uint32_t hz) {
  std::snprintf(out, sizeof(out), "%lu.%04lu MHz", ul(hz / 1000000u), ul(hz % 1000000u / 100u));
}
// The protocol's area code: DMR colour code, NXDN RAN (RAN 0 is valid).
void area_text(char (&out)[16], Protocol p, uint8_t cc, bool cc_valid, uint8_t ran, bool ran_valid) {
  out[0] = '\0';
  if (p == Protocol::dmr && cc_valid) std::snprintf(out, sizeof(out), "CC%u", cc);
  else if ((p == Protocol::nxdn48 || p == Protocol::nxdn96) && ran_valid) std::snprintf(out, sizeof(out), "RAN %u", ran);
}
bool is_nxdn(Protocol p) { return p == Protocol::nxdn48 || p == Protocol::nxdn96; }
bool is_p25(Protocol p) { return p == Protocol::p25_phase1 || p == Protocol::p25_phase2; }
bool callsign_protocol(Protocol p) { return p == Protocol::ysf || p == Protocol::dstar; }
bool slot_known(bool valid, uint8_t slot) { return valid && (slot == 1 || slot == 2); }
unsigned system_count(const Snapshot& s) {
  return s.systems_available ? std::min<unsigned>(s.observed_system_count, kObservedSystems) : 0;
}
unsigned listed_systems(const Snapshot& s) { return s.db_systems > s.systems_hidden ? s.db_systems - s.systems_hidden : 0u; }
unsigned heard_count(const Snapshot& s) { return s.last_heard_available ? std::min<unsigned>(s.history_count, kHistory) : 0; }
const live_monitor::PlotData& no_plot() {
  static constexpr live_monitor::PlotData none{};      // flash: internal RAM is nearly full
  return none;
}
uint16_t phase_colour(VoicePhase phase) {
  switch (phase) {
    case VoicePhase::decoding: return kGreen;
    case VoicePhase::silence_frame: case VoicePhase::buffering: case VoicePhase::acquiring: case VoicePhase::call_ended: return kCyan;
    case VoicePhase::degraded: case VoicePhase::privacy_unknown: case VoicePhase::muted: return kAmber;
    case VoicePhase::protected_voice: return kRed;
    case VoicePhase::listening: return kWhite;
    default: return kMuted;
  }
}
constexpr const char* kListenNames[4] = {"AUTO", "SLOT 1", "SLOT 2", "MUTE"};
const char* monitor_filter_name(const Snapshot& s) {
  return s.monitor_proto == 1 ? "DMR" : s.monitor_proto == 2 ? "NXDN48" : s.monitor_proto == 3 ? "NXDN96" : "ALL";
}
int cell_at(const cui::Rect& row, int count, int x, int y) {
  for (int i = 0; i < count; ++i)
    if (cell(row, i, count).contains(x, y)) return i;
  return -1;
}

// ---- The (i) help card: the wide screen's words, with what this screen does differently. ----
struct Help {
  const char* title;
  const char* lines[10];
};
const Help& help_for(View v) {
  static constexpr Help kScan{"SCAN", {
      "The scanner steps through channels and listens for digital voice (DMR and NXDN).",
      "MONITOR visits the systems DISCOVERY already found. SAVED LIST visits channels you saved.",
      "SWEEP tries every channel in the bands you picked. The DISCOVER button finds new systems.",
      "START begins scanning. HOLD stays on the channel you hear; press it again to go on.",
      "SKIP moves to the next channel. TYPE chooses what the scan visits.",
      "The coloured words at the top always say which kind of scan is running.",
      "The strip shows the receiver's real signal level, so you can see it is working.",
      "SIGNALS lists what was heard. Tap one for its details; SAVE keeps it.",
      "A channel is only called a system after its data passes its own checks."}};
  static constexpr Help kLive{"LIVE", {
      "This is the radio monitor: what you are listening to right now. Tap the frequency to type one.",
      "It shows the system type, colour code or RAN, and who is talking.",
      "The coloured word says what the scan is doing: MONITOR, HOLD, DISCOVERY, SWEEP or FOLLOWING.",
      "Tap the graphs for the diagnostics and back. A dash means it is not measured.",
      "The row of small labels lights the system type the receiver verified. It is not a selector.",
      "HOLD stays on a channel, SKIP moves on, UNFOLLOW leaves a channel you followed.",
      "REC saves clear calls. AUDIO, FILTER, TUNE and OPTIONS open popups.",
      "Volume is the speaker icon at the top."}};
  static constexpr Help kHeard{"LAST HEARD", {
      "Persistent list of confirmed voice calls heard on the radio, newest first.",
      "Saved to the SD card (/orcsdr/dv_last_heard.tsv) so it survives reboots.",
      "Control channels and data-only bursts are excluded; only decoded voice enters.",
      "CC is the DMR colour code and TS the time slot. Two numbers like 4106011>6011885",
      "are the sending radio and the talkgroup or radio it called.",
      "Tap a row to see its frequency and details. PREV and NEXT page older calls.",
      "LISTEN stays on that call's frequency and shows it on LIVE. You hear it when it next talks."}};
  static constexpr Help kSystems{"SYSTEMS", {
      "Systems found and verified. SHOW filters by protocol; SORT orders best, newest, heard or frequency.",
      "TG and UNITS count the talkgroups and radios seen on it. The time is the last time it was heard.",
      "Tap a system for its details. SAVE CHANNEL adds a scanned signal to your saved list.",
      "FOLLOW stays on that one channel and shows it on LIVE. UNFOLLOW there returns to the scan.",
      "Directory matches are never treated as radio evidence."}};
  static constexpr Help kSignal{"SIGNAL", {
      "Health numbers for the receiver and the decoder. Tap the lower half for numbers or plots.",
      "SYNC EVENTS and INTEGRITY count what the decoder verified.",
      "FEC CORRECTED and CRC FAILURES show how noisy the signal is.",
      "IQ GAPS counts samples the receiver lost. It should stay at zero.",
      "The level is relative to the receiver and is not calibrated."}};
  static constexpr Help kSetup{"SETUP", {
      "Choose the bands to scan, the screen density, and what the scan visits.",
      "MONITOR cycles the protocol filter (all, DMR, NXDN48, NXDN96). START it on the SCAN screen.",
      "SAVE DMR SPEECH saves each clear call as a sound file on the SD card.",
      "LOG DATA saves every verified event, with the raw data bytes, as text lines on the SD card.",
      "SAVE DMR IQ (DEV) keeps raw radio samples around calls. It is large: leave it off.",
      "Third-party calls stay on your card. Nothing is sent anywhere."}};
  static constexpr Help kDiscover{"DISCOVER", {
      "Discovery looks for digital voice systems you have not found yet.",
      "It first surveys your bands quickly to spot busy channels, then decodes those channels.",
      "A channel counts as found after 3 sightings. One or two are only candidates.",
      "SAVE TO LIST adds what was found to your saved list. MONITOR then visits it.",
      "PAUSE holds discovery where it is; RESUME carries on. UP and DOWN page the newest systems.",
      "BANDS picks where to look. BACK returns to the scan."}};
  switch (v) {
    case View::explore: return kScan;
    case View::live: return kLive;
    case View::last_heard: return kHeard;
    case View::systems: return kSystems;
    case View::signal: return kSignal;
    case View::discover: return kDiscover;
    default: return kSetup;
  }
}
int help_pages(const Help& h) {
  int n = 0;
  while (n < 10 && h.lines[n]) ++n;
  return (n + kInfoEntries - 1) / kInfoEntries;
}

}  // namespace

#include "digital_voice_live_compact.inc"
#include "digital_voice_pages_compact.inc"

// ---- Dialogs and the context strip ----
void SurfaceCompact::strip(const Snapshot& s) {
  uint32_t hz = 0;
  char f[32];
  Text sub;
  const View v = view();
  const char* density = state_.density == Density::discovery_first ? "DISCOVERY" : "ANALYSIS";
  const uint16_t origin = s.origin == Origin::live ? kMuted : kAmber;
  if (v == View::explore || v == View::live || v == View::signal) {      // the frequency: tap it to type another
    const bool known = live_common::tuned_frequency(s, &hz) &&
                       (v != View::live || live_monitor::running(s));
    if (known) mhz6(f, hz);
    else std::snprintf(f, sizeof(f), v == View::explore ? "FREQ UNKNOWN" : "-- MHz");
    w_.field(kStripMain, f, known ? kWhite : v == View::explore ? kAmber : kMuted, kTitle);
    put(sub, "TAP TO TUNE  %s  %s", origin_name(s.origin), density);
  } else {
    const char* title = v == View::discover ? "DISCOVER SYSTEMS" : v == View::last_heard ? "CONFIRMED VOICE" :
                        v == View::systems ? "OBSERVED SYSTEMS" : "RECEIVE CONTROLS";
    w_.field(kStripMain, title, kCyan);
    if (v == View::last_heard) put(sub, "%s   SOURCE > DESTINATION", origin_name(s.origin));
    else put(sub, "RECEIVE ONLY  %s  %s", origin_name(s.origin), density);
  }
  w_.field(kStripSub, sub, origin, kSmall);
  w_.button(kMatch, "MATCH", true);
  w_.button(kInfo, "i", true, false, kTitle);
}

void SurfaceCompact::info_page() {
  const Help& h = help_for(view());
  const int pages = help_pages(h);
  Text t;
  put(t, "ABOUT THIS SCREEN: %s", h.title);
  w_.field(kInfoTitle, t, kCyan);
  for (int i = 0; i < kInfoEntries; ++i) {
    const int line = pages_.info * kInfoEntries + i;
    w_.wrapped(info_entry(i), line < 10 && h.lines[line] ? h.lines[line] : "", kWhite, kBody, 21, 3);
  }
  put(t, "MORE (%d/%d)", pages_.info + 1, pages);
  w_.button(cell(kDialogRow, 0, 2), t, pages > 1);
  w_.button(cell(kDialogRow, 1, 2), "CLOSE", true);
}

void SurfaceCompact::match_page() {
  const freq_match::Report* r = state_.match_report;
  if (r && pages_.match_notes) {
    for (int i = 0; i < 2; ++i) w_.wrapped(match_note(i), i < r->adjacent_count ? r->adjacent[i] : "", kMuted, kBody, 22, 4);
    w_.wrapped(match_note(2), r->searched, kCyan, kBody, 22, 4);
  } else if (r) {
    const bool good = r->confidence == freq_match::Confidence::confirmed || r->confidence == freq_match::Confidence::likely;
    w_.wrapped(kMatchTitle, r->title, good ? kGreen : kAmber, kBody, 20, 2);
    w_.wrapped(kMatchSummary, r->summary, kMuted, kSmall, 14, 2);
    for (int i = 0; i < r->row_count && i < static_cast<int>(freq_match::kRows); ++i) {
      const cui::Rect a = match_row(i);
      w_.field({a.x, a.y, a.w, 18}, r->rows[i].name, kWhite, kSmall, middle_center);
      w_.wrapped({a.x, a.y + 18, a.w, 28}, r->rows[i].detail, kMuted, kSmall, 14, 2);
      w_.button(match_use(i), state_.match_used == i + 1 ? "USED" : "USE", true, state_.match_used == i + 1);
    }
  } else {
    w_.wrapped(kMatchTitle, "Not enough memory to search.", kAmber, kBody, 20, 2);
  }
  w_.button(cell(kDialogRow, 0, 2), pages_.match_notes ? "RESULTS" : "SEARCHED", r != nullptr);
  w_.button(cell(kDialogRow, 1, 2), "CLOSE", true);
}

// ---- Lifecycle ----
void SurfaceCompact::enter() {
  leave();
  state_ = {};
  pages_ = {};
}

void SurfaceCompact::leave() {
  if (active_) M5.Display.clearScrollRect();
  active_ = keypad_drawn_ = false;
  graphs_.release();
}

SurfaceCompact::ScanBody SurfaceCompact::scan_body(const Snapshot& s) const {
  if (plan_picker_shown(s, state_)) return ScanBody::picker;
  return pages_.scan_detail ? ScanBody::detail : pages_.scan_signals ? ScanBody::signals : ScanBody::status;
}

// Everything that changes which widgets a page has. Another key means one full repaint of the content area.
uint32_t SurfaceCompact::page_key(const Snapshot& s) const {
  ui::Signature k;
  k.add(static_cast<uint8_t>(state_.view)).add(static_cast<uint8_t>(state_.density)).add(state_.info_open).add(state_.match_open);
  if (state_.info_open) return k.add(pages_.info).value();
  if (state_.match_open)
    return k.add(reinterpret_cast<uintptr_t>(state_.match_report)).add(state_.match_report ? state_.match_report->title : "")
        .add(state_.match_report ? state_.match_report->row_count : 0).add(pages_.match_notes).value();
  switch (view()) {
    case View::explore: k.add(static_cast<uint8_t>(scan_body(s))); break;
    case View::live: k.add(state_.popup).add(pages_.live_numbers); break;
    case View::discover: k.add(pages_.bands).add(state_.discover_pick_mode && !s.discover_running); break;
    case View::last_heard: k.add(pages_.heard_detail); break;
    case View::systems: k.add(pages_.system_detail); break;
    case View::signal: k.add(pages_.signal_numbers); break;
    default: k.add(pages_.setup); break;
  }
  return k.value();
}

void SurfaceCompact::draw_page(const Snapshot& s) {
  w_.begin_pass();
  w_.background(kBg);
  if (state_.info_open) return info_page();
  if (state_.match_open) return match_page();
  strip(s);
  switch (view()) {
    case View::explore: scan_page(s); break;
    case View::live: live_monitor_shown() ? live_page(s) : analysis_page(s); break;
    case View::discover: discover_page(s); break;
    case View::last_heard: pages_.heard_detail ? heard_detail(s) : heard_page(s); break;
    case View::systems: pages_.system_detail ? system_detail(s) : systems_page(s); break;
    case View::signal: signal_page(s); break;
    default: setup_page(s); break;
  }
}

void SurfaceCompact::show_page(const Snapshot& s) {
  M5.Display.clearScrollRect();
  cui::clear({0, cui::kHeaderH, 480, 480 - cui::kHeaderH});
  int selected = 0;
  while (selected < kTabCount - 1 && kTabView[selected] != view()) ++selected;
  cui::tabs(kTabs, kTabCount, selected);
  w_.begin_page();
  draw_page(s);
}

void SurfaceCompact::draw_keypad(const char* title) {
  if (keypad_ && keypad_->draw) keypad_->draw(title, "24 - 1766", "MHz", state_.keypad_entry);
  keypad_drawn_ = true;
}

bool SurfaceCompact::draw(lgfx::LovyanGFX& display, const Snapshot& s, bool overlay_open, HeaderHook shared_header) {
  if (!screens::owns(kOwner) || overlay_open) return false;
  if (!active_ && shared_header) shared_header();
  return update(display, s, overlay_open);
}

bool SurfaceCompact::update(lgfx::LovyanGFX&, const Snapshot& s, bool overlay_open) {
  if (!screens::owns(kOwner) || overlay_open || state_.view >= View::count) return false;
  if (state_.keypad_open) {                      // the shared number pad covers everything below the header and edits itself
    if (!keypad_drawn_) draw_keypad("ENTER FREQUENCY");
    active_ = true;
    return true;
  }
  const uint32_t key = page_key(s), now = millis();
  const bool entry = !active_ || keypad_drawn_ || key != key_;
  const bool plots = !state_.info_open && !state_.match_open && (live_monitor_shown() || view() == View::signal);
  if (!plots && (view() != View::live && view() != View::signal)) graphs_.reset();
  if (entry) {
    show_page(s);
    active_ = true;
    keypad_drawn_ = false;
    key_ = key;
  } else {
    // A tap is drawn at once. Values that move faster than anyone reads wait for the next slot, and an idle page draws nothing.
    const bool fast = plots || view() == View::explore;
    const bool news = plots || revision_ != s.revision || audio_revision_ != s.audio_revision;
    if (stale_ || (news && now - painted_ms_ >= (fast ? 120u : 250u))) draw_page(s);
    else {
      draw_graphs(s, false);
      return true;
    }
  }
  stale_ = false;
  revision_ = s.revision;
  audio_revision_ = s.audio_revision;
  painted_ms_ = now;
  draw_graphs(s, entry);
  return true;
}

// ---- Touch ----
Action SurfaceCompact::touch(int32_t x, int32_t y, const Snapshot& s, bool overlay_open) {
  if (!screens::owns(kOwner) || overlay_open || !active_) return {};
  if (state_.keypad_open) {
    const int result = keypad_ && keypad_->touch ? keypad_->touch(x, y, state_.keypad_entry, sizeof(state_.keypad_entry)) : 2;
    if (result == 2) state_.keypad_open = false;
    if (result != 3) return {};
    char* end = nullptr;
    const double hz = std::strtod(state_.keypad_entry, &end) * 1e6;
    if (end == state_.keypad_entry || !(hz >= kMinHz && hz <= kMaxHz)) {   // stay open, field cleared, and say why
      state_.keypad_entry[0] = '\0';
      draw_keypad("NOT A TUNABLE FREQUENCY");
      return {};
    }
    const Action tune{ActionKind::tune_frequency, 0, static_cast<uint32_t>(hz + 0.5)};
    (void)apply_ui_action(state_, tune, s);
    return tune;
  }
  if (y < cui::kHeaderH) return {};              // the shared header is the application's
  stale_ = true;
  const View before = state_.view;
  const Action action = touch_page(x, y, s);
  if (action.kind == ActionKind::none) return {};      // a blank spot, or a sub-page switch made above
  const bool local = apply_ui_action(state_, action, s);
  if (state_.view != before || action.kind == ActionKind::switch_view) {   // a tab opens on its list, not on an old detail
    pages_.scan_signals = pages_.scan_detail = pages_.heard_detail = pages_.system_detail = pages_.bands = false;
  }
  return local ? Action{} : action;              // receiver and storage actions: the application validates and acts
}

Action SurfaceCompact::touch_page(int x, int y, const Snapshot& s) {
  if (const int tab = cui::tab_at(x, y, kTabCount); tab >= 0) return {ActionKind::switch_view, static_cast<uint8_t>(kTabView[tab])};
  if (state_.info_open) {
    const int button = cell_at(kDialogRow, 2, x, y);
    if (button == 0) pages_.info = static_cast<uint8_t>((pages_.info + 1) % help_pages(help_for(view())));
    return button == 1 ? Action{ActionKind::toggle_info} : Action{};
  }
  if (state_.match_open) {
    const freq_match::Report* r = state_.match_report;
    const int button = cell_at(kDialogRow, 2, x, y);
    if (button == 0 && r) pages_.match_notes = !pages_.match_notes;
    if (button == 1) return {ActionKind::toggle_match};
    for (int i = 0; r && !pages_.match_notes && i < r->row_count; ++i)
      if (match_use(i).contains(x, y)) return {ActionKind::use_match, static_cast<uint8_t>(i)};
    return {};
  }
  if (kInfo.contains(x, y)) {
    pages_.info = 0;
    return {ActionKind::toggle_info};
  }
  if (kMatch.contains(x, y)) {
    pages_.match_notes = false;
    return {ActionKind::toggle_match};
  }
  const bool popup = live_monitor_shown() && state_.popup != 0;
  const bool tunable = view() == View::explore || view() == View::signal || (live_monitor_shown() && !popup);
  if (tunable && kStrip.contains(x, y)) return {ActionKind::open_keypad};
  switch (view()) {
    case View::explore: return touch_scan(x, y, s);
    case View::live: return touch_live(x, y, s);
    case View::discover: return touch_discover(x, y, s);
    case View::last_heard: return touch_heard(x, y, s);
    case View::systems: return touch_systems(x, y, s);
    case View::signal:
      if (kSigPane.contains(x, y)) pages_.signal_numbers = !pages_.signal_numbers;
      return {};
    default: return touch_setup(x, y, s);
  }
}

}  // namespace orcsdr::digital_voice_ui
