// LIVE page voice-audio panel: every state renders its name, audio-only changes repaint ONE rectangle, idle repaints nothing,
// controls honour availability, protected/unknown voice never shows speech facts. Recording stand-in display (not pixels).
#include "digital_voice_dashboard.hpp"
#include <cstdio>
#include <cstring>
using namespace orcsdr::digital_voice_ui;
using orcsdr::digital_voice_ui::layout::Rect;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)
static bool inside(host_stub::R e, Rect r) { return e.w == 0 || e.h == 0 || (e.x >= r.x && e.y >= r.y && e.x + e.w <= r.x + r.w && e.y + e.h <= r.y + r.h); }
// `extra` is a second place the audio state legitimately shows (the analysis page's VOICE fact); nothing else may be touched.
static bool all_inside(Rect r, Rect extra = {0, 0, 0, 0}) {
  for (const auto& p : host_stub::calls) {
    if (p.kind == host_stub::Prim::line) continue;
    if (!inside(host_stub::eff(p), r) && !(extra.w && inside(host_stub::eff(p), extra))) { const auto e = host_stub::eff(p); std::printf("   outside: kind=%d (%d,%d,%d,%d) '%s'\n", p.kind, e.x, e.y, e.w, e.h, p.str.c_str()); return false; }
  }
  return true;
}
static bool meet(host_stub::R a, host_stub::R b) { return a.w > 0 && a.h > 0 && b.w > 0 && b.h > 0 && a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }
// No two button outlines cover each other (the cards that hold them are far taller than any button).
static bool buttons_apart() {
  for (size_t i = 0; i < host_stub::calls.size(); ++i)
    for (size_t j = i + 1; j < host_stub::calls.size(); ++j) {
      const auto &p = host_stub::calls[i], &q = host_stub::calls[j];
      if (p.kind != host_stub::Prim::round_line || q.kind != host_stub::Prim::round_line || p.h > 60 || q.h > 60) continue;
      if (p.x == q.x && p.y == q.y && p.w == q.w) continue;
      if (meet(host_stub::eff(p), host_stub::eff(q))) { std::printf("   overlap: (%d,%d,%d,%d) (%d,%d,%d,%d)\n", p.x, p.y, p.w, p.h, q.x, q.y, q.w, q.h); return false; }
    }
  return true;
}
// Nothing filled after this line of text covers it.
static bool stays_visible(const char* words) {
  size_t at = host_stub::calls.size();
  for (size_t i = 0; i < host_stub::calls.size(); ++i)
    if (host_stub::calls[i].kind == host_stub::Prim::text && host_stub::calls[i].str == words) at = i;
  if (at == host_stub::calls.size()) return false;
  for (size_t i = at + 1; i < host_stub::calls.size(); ++i) {
    const auto& c = host_stub::calls[i];
    if (c.kind == host_stub::Prim::fill && meet(host_stub::eff(c), host_stub::eff(host_stub::calls[at]))) { std::printf("   '%s' covered by (%d,%d,%d,%d)\n", words, c.x, c.y, c.w, c.h); return false; }
  }
  return true;
}
// The level meter's segments (14x26 fills) never cover a line of text.
static bool meter_apart() {
  int segments = 0;
  for (const auto& m : host_stub::calls) {
    if (m.kind != host_stub::Prim::fill || m.h != 26) continue;
    ++segments;
    for (const auto& t : host_stub::calls)
      if (t.kind == host_stub::Prim::text && meet(host_stub::eff(m), host_stub::eff(t))) { std::printf("   meter over '%s'\n", t.str.c_str()); return false; }
  }
  return segments == 8;
}
int main() {
  static lgfx::LovyanGFX display;
  Dashboard dash;
  UiState ui; ui.view = View::live;
  Snapshot s; s.revision = 1; s.audio_revision = 1;
  s.receiver = Receiver::receiving; s.protocol = Protocol::dmr; s.evidence = Evidence::identity_valid;
  s.has_source = s.has_destination = true; s.source_id = 4106011; s.destination_id = 1000; s.group_call = true;
  s.voice.available = true; s.voice.phase = VoicePhase::listening;
  const struct { Density d; Rect vr; Rect extra; } kinds[] = {{Density::analysis_first, {654, 488, 594, 100}, {38, 442, 570, 16}}};   // the voice panel belongs to the detailed (analysis) LIVE page; the default LIVE page is tested in dashboard_host_contract_tests
  for (const auto& k : kinds) {
    ui.density = k.d;
    s.voice = VoiceAudioView(); s.voice.available = true; s.voice.phase = VoicePhase::listening; ++s.audio_revision; ++s.revision;
    dash = Dashboard();
    host_stub::reset();
    CHECK(dash.present(display, s, ui, true, false));
    CHECK(host_stub::contains("LISTENING") && host_stub::contains("AUTO") && !host_stub::out_of_bounds);
    // idle: nothing drawn
    host_stub::reset();
    CHECK(dash.present(display, s, ui, true, false));
    CHECK(host_stub::calls.empty());
    const VoicePhase phases[] = {VoicePhase::acquiring, VoicePhase::buffering, VoicePhase::decoding, VoicePhase::silence_frame,
                                 VoicePhase::degraded, VoicePhase::call_ended, VoicePhase::protected_voice, VoicePhase::privacy_unknown,
                                 VoicePhase::muted, VoicePhase::unavailable};
    for (VoicePhase ph : phases) {
      s.voice.phase = ph; s.voice.active_slot = (ph == VoicePhase::decoding) ? 2 : 0; s.voice.level = 5; ++s.audio_revision;
      host_stub::reset();
      CHECK(dash.present(display, s, ui, true, false));
      CHECK(host_stub::contains(voice_phase_name(ph)));
      CHECK(all_inside(k.vr, k.extra));                       // ONLY the voice panel was touched
      CHECK(host_stub::full_clear_count == 0 && !host_stub::out_of_bounds);
      CHECK(!host_stub::contains("SOURCE"));        // the rest of the page was not repainted
    }
    s.voice.phase = VoicePhase::decoding; s.voice.active_slot = 2; s.voice.source_id = 4106011; s.voice.destination_id = 1000; s.voice.group_call = true;
    ++s.audio_revision;
    host_stub::reset(); CHECK(dash.present(display, s, ui, true, false));
    CHECK(host_stub::contains("SLOT 2") && host_stub::contains("4106011>1000") && host_stub::contains("GROUP"));
    dash = Dashboard();   // a fresh page draws every segment and line, not only what changed
    host_stub::reset(); CHECK(dash.present(display, s, ui, true, false));
    CHECK(meter_apart());
    s.voice.phase = VoicePhase::protected_voice; s.voice.privacy_ts2 = 2; s.voice.active_slot = 0; ++s.audio_revision;
    host_stub::reset(); CHECK(dash.present(display, s, ui, true, false));
    CHECK(host_stub::contains("PROTECTED VOICE") && host_stub::contains("AUDIO WITHHELD") && !host_stub::contains("4106011"));
    // controls: four listening buttons, only while the audio service is available
    for (int i = 0; i < 4; ++i) {
      const auto a = dash.handle_touch(k.vr.x + k.vr.w - 400 + i * 100 + 48, k.vr.y + 28, s, ui);
      CHECK(a.kind == ActionKind::set_listen && a.value == i);
    }
    s.voice.available = false;
    CHECK(dash.handle_touch(k.vr.x + k.vr.w - 400 + 48, k.vr.y + 28, s, ui).kind == ActionKind::none);
    s.voice.available = true;
    // a full-page revision repaints the panel too, inside the page
    ++s.revision; s.voice.phase = VoicePhase::decoding; ++s.audio_revision;
    host_stub::reset(); CHECK(dash.present(display, s, ui, true, false));
    CHECK(host_stub::contains("DECODING SPEECH") && host_stub::contains("VERIFIED IDENTITY") == false);
    CHECK(host_stub::full_clear_count == 0);
    // LIVE with an unknown time slot must not claim one anywhere on the page
    s.voice.active_slot = 0; s.voice.privacy_ts1 = s.voice.privacy_ts2 = 0; s.timeslot_valid = false;
    ++s.revision; ++s.audio_revision;
    host_stub::reset(); CHECK(dash.present(display, s, ui, true, false));
    CHECK(!host_stub::contains("TS1") && !host_stub::contains("TS2"));
  }
  { // SETUP: SAVE DMR SPEECH toggle (decoded speech only; off by default; N/A without storage)
    ui.view = View::setup; ui.density = Density::discovery_first; dash = Dashboard();
    Snapshot q; q.revision = 1; q.can_save_speech = true;
    host_stub::reset(); CHECK(dash.present(display, q, ui, true, false));
    CHECK(host_stub::contains("SAVE DMR SPEECH: OFF") && host_stub::contains("SAVE DMR IQ (DEV): OFF") && host_stub::contains("Speech: decoded clear calls only"));
    CHECK(dash.handle_touch(32 + 408 - 20 + 100, 158 + 376 + 20, q, ui).kind == ActionKind::toggle_save_iq);
    CHECK(dash.handle_touch(32 + 408 - 20 + 100, 158 + 322 + 20, q, ui).kind == ActionKind::toggle_save_speech);
    q.revision = 2; q.save_speech = true; q.speech_files = 3;
    host_stub::reset(); CHECK(dash.present(display, q, ui, true, false));
    CHECK(host_stub::contains("SAVE DMR SPEECH: ON (3)") && !host_stub::out_of_bounds);
    q.revision = 3; q.can_save_speech = false;
    host_stub::reset(); CHECK(dash.present(display, q, ui, true, false));
    CHECK(host_stub::contains("SAVE DMR SPEECH: N/A"));
    CHECK(dash.handle_touch(32 + 408 - 20 + 100, 158 + 322 + 20, q, ui).kind == ActionKind::none);
  }
  { // SETUP band picker: twelve bands as toggles, selection and cost shown, touch returns the band index
    ui.view = View::setup; ui.density = Density::discovery_first; dash = Dashboard();
    Snapshot q; q.revision = 1; q.band_mask = 0x12; q.band_channels = 2240; q.band_minutes = 49;
    host_stub::reset(); CHECK(dash.present(display, q, ui, true, false));
    CHECK(host_stub::contains("VHF BUS 150-158") && host_stub::contains("900 896-901") && host_stub::contains("2240 CH  ~49 MIN PER PASS"));
    CHECK(!host_stub::out_of_bounds);
    CHECK(host_stub::contains("700 769-775") && host_stub::contains("800 851-869") && host_stub::contains("900 935-940"));
    for (unsigned i = 0; i < 12; ++i) {
      const auto a = dash.handle_touch(834 + 14 + static_cast<int>(i % 2) * 206 + 100, 158 + 56 + static_cast<int>(i / 2) * 46 + 20, q, ui);
      CHECK(a.kind == ActionKind::toggle_band && a.value == i);
    }
    CHECK(buttons_apart());
    ui.density = Density::analysis_first; dash = Dashboard();
    q.revision = 2; host_stub::reset(); CHECK(dash.present(display, q, ui, true, false));
    CHECK(host_stub::contains("SCAN BANDS") && !host_stub::out_of_bounds);
    CHECK(buttons_apart());   // ANALYSIS density uses the same SETUP rectangles: nothing may cover anything
    CHECK(dash.handle_touch(834 + 14 + 100, 158 + 60 + 20, q, ui).kind == ActionKind::toggle_band);
  }
  // SYSTEMS filter/sort and DISCOVER paging/pause: the buttons draw without covering anything and report their actions.
  for (Density d : {Density::discovery_first, Density::analysis_first}) {
    Snapshot q; q.revision = 1; q.systems_available = true; q.db_available = true; q.db_systems = 9; q.observed_system_count = 4;
    UiState u; u.density = d; u.view = View::systems;
    const Rect a = d == Density::discovery_first ? layout::kBasicHero : layout::kAdvancedMain;
    const Rect b = d == Density::discovery_first ? layout::kBasicFacts : layout::kAdvancedFacts;
    dash = Dashboard(); host_stub::reset();
    CHECK(dash.present(display, q, u, true, false));
    CHECK(host_stub::contains("SHOW: ALL") && host_stub::contains("SORT: BEST") && !host_stub::out_of_bounds);
    CHECK(buttons_apart());
    CHECK(dash.handle_touch(a.x + a.w - 300, a.y + 30, q, u).kind == ActionKind::cycle_system_filter);
    CHECK(dash.handle_touch(a.x + a.w - 100, a.y + 30, q, u).kind == ActionKind::cycle_system_sort);
    // A filter that leaves less than a page updates the footer in place; it must not be left showing the old totals.
    q.systems_hidden = 7; q.observed_system_count = 2; ++q.revision;
    host_stub::reset();
    CHECK(dash.present(display, q, u, true, false));
    CHECK(host_stub::contains("1-2 OF 2") && host_stub::full_clear_count == 0);
    CHECK(dash.handle_touch(a.x + 170, a.y + 404, q, u).kind == ActionKind::none);
    q.systems_hidden = 9; q.observed_system_count = 0; ++q.revision;
    host_stub::reset();
    CHECK(dash.present(display, q, u, true, false));
    CHECK(host_stub::contains("0-0 OF 0") && host_stub::contains("NO SYSTEMS MATCH THIS FILTER"));
    CHECK(stays_visible("NO SYSTEMS MATCH THIS FILTER"));
    q.systems_hidden = 0; q.observed_system_count = 4; ++q.revision;
    host_stub::reset();
    CHECK(dash.present(display, q, u, true, false));
    CHECK(host_stub::contains("1-4 OF 9") && !host_stub::contains("OBSERVED SYSTEMS"));   // the card itself was not repainted
    u.system_offset = 4; u.selected_system = 2;
    CHECK(apply_ui_action(u, Action{ActionKind::cycle_system_filter, 0}, q) && u.system_filter == 1 && u.system_offset == 0 && u.selected_system == 0);
    q.systems_hidden = 9; q.observed_system_count = 0; ++q.revision;
    dash = Dashboard(); host_stub::reset();
    CHECK(dash.present(display, q, u, true, false));
    CHECK(host_stub::contains("SHOW: DMR") && host_stub::contains("NO SYSTEMS MATCH THIS FILTER"));

    q.systems_hidden = 0; q.observed_system_count = 4; q.discover_running = true; ++q.revision;
    u = UiState(); u.density = d; u.view = View::discover;
    dash = Dashboard(); host_stub::reset();
    CHECK(dash.present(display, q, u, true, false));
    CHECK(host_stub::contains("PAUSE") && !host_stub::contains("SAVE TO LIST") && !host_stub::out_of_bounds);
    CHECK(buttons_apart());
    CHECK(dash.handle_touch(a.x + 264 + 100, a.y + 414 + 25, q, u).kind == ActionKind::discover_pause);
    CHECK(dash.handle_touch(b.x + b.w - 40, b.y + 28, q, u).kind == ActionKind::page_discover);
    CHECK(dash.handle_touch(b.x + b.w - 112, b.y + 28, q, u).kind == ActionKind::none);   // already at the top
    CHECK(apply_ui_action(u, Action{ActionKind::page_discover, 1}, q) && u.disc_offset == 4);
    CHECK(apply_ui_action(u, Action{ActionKind::page_discover, 1}, q) && u.disc_offset == 8);
    CHECK(!apply_ui_action(u, Action{ActionKind::page_discover, 1}, q));
    // A progress bar that goes back repaints the part it gave up.
    q.scan.planned = 172; q.scan.channel_index = 160; ++q.revision;
    dash = Dashboard();
    CHECK(dash.present(display, q, u, true, false));
    q.scan.channel_index = 8; ++q.revision;
    host_stub::reset();
    CHECK(dash.present(display, q, u, true, false));
    {
      const int bx = a.x + 20, bw = a.w - 40, done = 8 * (bw - 2) / 172;
      bool rest = false;
      for (const auto& c : host_stub::calls)
        if (c.kind == host_stub::Prim::fill && c.x == bx + 1 + done && c.y == a.y + 289 && c.w == bw - 2 - done) rest = true;
      CHECK(rest);
    }
    q.discover_paused = true; ++q.revision;
    host_stub::reset();
    CHECK(dash.present(display, q, u, true, false));
    CHECK(host_stub::contains("RESUME") && host_stub::full_clear_count == 0);
  }
  std::printf("dashboard_voice_tests: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
