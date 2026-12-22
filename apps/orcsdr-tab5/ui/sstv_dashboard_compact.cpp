// CoreP4X (480x480) SSTV dashboard: replaces sstv_dashboard.cpp in the corep4x build with the same public entry points
// (sstv_dashboard.hpp), drawn as the generic compact data page. Receiving, decoding and saving stay in sstv_app and the
// receiver; this file shows their status and the gallery, and returns the actions a tap asks for.
#include "sstv_dashboard.hpp"

#include "compact_dash.hpp"
#include "sstv_status.hpp"

#include <esp_timer.h>

#include <cstdio>
#include <cstring>
#include <iterator>

namespace orcsdr::sstv {
namespace {

using compact_dash::Row;
using compact_dash::View;

constexpr uint16_t kGreen = 0x7784, kOrange = 0xFD20, kMuted = 0x8D71, kWhite = 0xFFFF;

UiSnapshot g_ui{};
bool g_active = false;
Page g_page = Page::receive;
uint8_t g_profile = 0;
char g_notice[40]{};
uint32_t g_notice_ms = 0;
Action g_pending{};
UiStats g_stats{};

uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

size_t profile_index_for(uint32_t hz) {
  for (size_t i = 0; i < std::size(kProfiles); ++i)
    if (kProfiles[i].hz == hz) return i;
  return std::size(kProfiles);
}

void fill(View& v) {
  strlcpy(v.action[0], "Profile", sizeof(v.action[0]));
  strlcpy(v.action[1], g_ui.settings.autosave ? "Save:ON" : "Save:OFF", sizeof(v.action[1]));
  strlcpy(v.action[2], "Abort", sizeof(v.action[2]));
  strlcpy(v.empty_text, "No pictures yet...", sizeof(v.empty_text));

  const Metrics m = metrics();
  const size_t pi = profile_index_for(g_ui.frequency_hz);
  snprintf(v.stat[0], sizeof(v.stat[0]), "%s   %lu.%03lu MHz", pi < std::size(kProfiles) ? kProfiles[pi].name : "CUSTOM",
           static_cast<unsigned long>(g_ui.frequency_hz / 1000000),
           static_cast<unsigned long>((g_ui.frequency_hz % 1000000) / 1000));
  strlcpy(v.stat[1], m.status, sizeof(v.stat[1]));
  if (g_notice[0] != '\0' && now_ms() - g_notice_ms < 4000) {
    strlcpy(v.stat[2], g_notice, sizeof(v.stat[2]));
  } else if (m.receiving) {
    const ModeSpec* spec = mode_spec(m.received_mode);
    snprintf(v.stat[2], sizeof(v.stat[2]), "%s   line %u/%u", spec != nullptr ? spec->name : "?",
             static_cast<unsigned>(m.row), static_cast<unsigned>(m.rows));
  } else {
    snprintf(v.stat[2], sizeof(v.stat[2]), "Tone %.0f Hz   RF %.0f dBFS%s", static_cast<double>(m.tone_hz),
             static_cast<double>(g_ui.rf_dbfs), g_ui.sd_ready ? "" : "   no SD");
  }
  strlcpy(v.chip, m.receiving ? "RECEIVING" : (g_ui.streaming ? "LISTENING" : "NO RADIO"), sizeof(v.chip));
  v.chip_color = m.receiving ? kGreen : kMuted;

  const size_t total = archive_count();
  for (size_t i = 0; i < total && v.row_count < compact_dash::kMaxRows; ++i) {
    const Image img = archived_image(i);
    sstv_status::ImageChips chips;
    sstv_status::image_chips(img, &chips);
    const ModeSpec* spec = mode_spec(img.mode);
    Row& r = v.rows[v.row_count++];
    snprintf(r.main, sizeof(r.main), "#%lu  %s  %ux%u", static_cast<unsigned long>(img.serial),
             spec != nullptr ? spec->name : "?", static_cast<unsigned>(img.width), static_cast<unsigned>(img.height));
    strlcpy(r.sub, chips.completeness, sizeof(r.sub));
    strlcat(r.sub, "  ", sizeof(r.sub));
    strlcat(r.sub, chips.identification, sizeof(r.sub));
    r.color = img.partial ? kOrange : kGreen;
  }
}

void action(int index) {
  if (index == 0) {
    const size_t next = (profile_index_for(g_ui.frequency_hz) + 1) % std::size(kProfiles);
    g_profile = static_cast<uint8_t>(next);
    g_pending = Action{ActionKind::tune_profile, static_cast<int32_t>(next)};
  } else if (index == 1) {
    g_pending = Action{ActionKind::toggle_autosave, 0};
  } else if (index == 2) {
    g_pending = Action{ActionKind::abort_rx, 0};
  }
}

void begin() {
  compact_dash::register_provider({dashboards::Id::sstv, fill, action, nullptr});
  if (compact_dash::open(dashboards::Id::sstv)) {
    g_active = true;
    compact_dash::draw_full();
  }
}

}  // namespace

void ui_enter(const UiSnapshot& snapshot) {
  g_ui = snapshot;
  begin();
}

void ui_leave() {
  g_active = false;
  compact_dash::close();
}

void ui_update(const UiSnapshot& snapshot) {
  g_ui = snapshot;
  if (!g_active) return;
  const uint32_t t0 = now_ms();
  compact_dash::refresh(t0);
  g_stats.draw_us_last = (now_ms() - t0) * 1000u;
  if (g_stats.draw_us_last > g_stats.draw_us_max) g_stats.draw_us_max = g_stats.draw_us_last;
  ++g_stats.draws;
}

bool ui_active() { return g_active; }

Action ui_touch(int32_t x, int32_t y) {
  g_pending = Action{};
  if (!g_active) return {};
  if (compact_dash::touch(x, y, now_ms()) == compact_dash::TouchResult::home) return {ActionKind::go_home, 0};
  const Action out = g_pending;
  g_pending = Action{};
  return out;
}

Page ui_page() { return g_page; }
uint8_t ui_profile() { return g_profile; }
void ui_set_profile(uint8_t index) { g_profile = index; }
void ui_set_settings(const sstv_settings::Settings& settings) { g_ui.settings = settings; }
void ui_set_tune(const TuneView& tune) { g_ui.tune = tune; }

void ui_notice(const char* message) {
  strlcpy(g_notice, message != nullptr ? message : "", sizeof(g_notice));
  g_notice_ms = now_ms();
}

bool ui_wants_spectrum() { return false; }
void ui_feed_spectrum(const float*, size_t, uint32_t) {}
void set_header_hook(void (*)()) {}
UiStats ui_stats() { return g_stats; }

}  // namespace orcsdr::sstv
