#include "acars_compact.hpp"

#include "compact_dash.hpp"

#include <cstdio>
#include <cstring>

namespace orcsdr::acars_dashboard_compact {
namespace {

using compact_dash::Row;
using compact_dash::View;

constexpr uint16_t kGreen = 0x7784, kOrange = 0xFD20, kMuted = 0x8D71, kWhite = 0xFFFF;

acars_ui::Model* g_model = nullptr;
bool g_active = false;
bool g_show_aircraft = false;

const char* receiver_name(acars_ui::ReceiverState s) {
  switch (s) {
    case acars_ui::ReceiverState::disconnected: return "NO DONGLE";
    case acars_ui::ReceiverState::unavailable: return "N/A";
    case acars_ui::ReceiverState::paused: return "PAUSED";
    case acars_ui::ReceiverState::running: return "LIVE";
    case acars_ui::ReceiverState::error: return "ERROR";
  }
  return "?";
}

void fill(View& v) {
  strlcpy(v.action[0], g_show_aircraft ? "Msgs" : "Planes", sizeof(v.action[0]));
  strlcpy(v.empty_text, g_show_aircraft ? "No aircraft yet..." : "Listening for ACARS...", sizeof(v.empty_text));
  if (g_model == nullptr) {
    strlcpy(v.chip, "STARTING", sizeof(v.chip));
    return;
  }
  const acars_ui::Snapshot& s = g_model->snapshot();
  const bool live = s.receiver == acars_ui::ReceiverState::running;
  strlcpy(v.chip, s.source == acars_ui::SourceKind::demo ? "DEMO" : receiver_name(s.receiver), sizeof(v.chip));
  v.chip_color = live ? kGreen : kMuted;
  const uint32_t hz = s.tuned_hz ? s.tuned_hz : s.requested_hz;
  snprintf(v.stat[0], sizeof(v.stat[0]), "%lu.%03lu MHz   %s", static_cast<unsigned long>(hz / 1000000),
           static_cast<unsigned long>((hz % 1000000) / 1000), acars_ui::region_name(s.prefs.region));
  snprintf(v.stat[1], sizeof(v.stat[1]), "%lu messages   %lu corrected   %lu aircraft",
           static_cast<unsigned long>(s.messages_total), static_cast<unsigned long>(s.corrected_total),
           static_cast<unsigned long>(s.aircraft_total));
  snprintf(v.stat[2], sizeof(v.stat[2]), "%s", s.archive_available ? "Saving to SD" : "No SD log");
  if (g_show_aircraft) {
    for (size_t i = 0; i < s.aircraft_count && v.row_count < compact_dash::kMaxRows; ++i) {
      const auto& a = s.aircraft[i];
      Row& r = v.rows[v.row_count++];
      snprintf(r.main, sizeof(r.main), "%s   %s", a.tail[0] ? a.tail : "?", a.flight);
      snprintf(r.sub, sizeof(r.sub), "%lu messages   last label %s", static_cast<unsigned long>(a.message_count),
               a.last_label[0] ? a.last_label : "-");
      r.color = kGreen;
    }
  } else {
    for (size_t i = 0; i < s.message_count && v.row_count < compact_dash::kMaxRows; ++i) {
      const auto& m = s.messages[i];
      Row& r = v.rows[v.row_count++];
      snprintf(r.main, sizeof(r.main), "%s  %s  %s", m.tail[0] ? m.tail : "?", m.flight[0] ? m.flight : "-",
               m.label[0] ? m.label : "--");
      strlcpy(r.sub, m.has_interpretation ? m.interpretation : m.preview, sizeof(r.sub));
      r.color = m.integrity == acars_ui::Integrity::crc_corrected ? kOrange : kGreen;
    }
  }
}

void action(int index) {
  if (index == 0) g_show_aircraft = !g_show_aircraft;
}

}  // namespace

void install(acars_ui::Model* model, acars_ui::Controller*, HeaderHook) { g_model = model; }
void set_overlay_probe(bool (*)()) {}

void enter() {
  compact_dash::register_provider({dashboards::Id::acars, fill, action, nullptr});
  if (!compact_dash::open(dashboards::Id::acars)) return;
  g_active = true;
  compact_dash::draw_full();
}

void leave() {
  g_active = false;
  compact_dash::close();
}

void draw() {
  if (g_active) compact_dash::draw_full();
}

void update(uint32_t now_ms) {
  if (g_active) compact_dash::refresh(now_ms);
}

bool active() { return g_active; }
PaintStats paint_stats() { return {}; }

bool touch(int32_t x, int32_t y, uint32_t now_ms) {
  return g_active && compact_dash::touch(x, y, now_ms) == compact_dash::TouchResult::home;
}

}  // namespace orcsdr::acars_dashboard_compact
