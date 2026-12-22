#include "ais_compact.hpp"

#include "compact_dash.hpp"

#include <esp_timer.h>

#include <cstdio>
#include <cstring>

namespace orcsdr::ais_ui_compact {
namespace {

using compact_dash::Row;
using compact_dash::View;

constexpr uint16_t kGreen = 0x7784, kOrange = 0xFD20, kMuted = 0x8D71, kWhite = 0xFFFF, kRed = 0xF800;

const ais_ui::Snapshot* g_snap = nullptr;
bool g_active = false;
bool g_show_targets = true;

uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

const char* receiver_name(ais_ui::ReceiveState s) {
  switch (s) {
    case ais_ui::ReceiveState::disconnected: return "STOPPED";
    case ais_ui::ReceiveState::ready: return "READY";
    case ais_ui::ReceiveState::recording: return "LIVE";
    case ais_ui::ReceiveState::unavailable: return "NO STREAM";
  }
  return "?";
}

void fill(View& v) {
  const ais_ui::Snapshot* sp = g_snap;
  strlcpy(v.action[0], g_show_targets ? "Msgs" : "Ships", sizeof(v.action[0]));
  strlcpy(v.empty_text, g_show_targets ? "No vessels heard yet..." : "No messages yet...", sizeof(v.empty_text));
  if (sp == nullptr) {
    strlcpy(v.chip, "STARTING", sizeof(v.chip));
    return;
  }
  const ais_ui::Snapshot& s = *sp;
  const bool live = s.receiver == ais_ui::ReceiveState::recording;
  strlcpy(v.chip, s.test_replay ? "REPLAY" : receiver_name(s.receiver), sizeof(v.chip));
  v.chip_color = live ? kGreen : kMuted;
  snprintf(v.stat[0], sizeof(v.stat[0]), "%u vessels   %u messages", static_cast<unsigned>(s.target_count),
           static_cast<unsigned>(s.message_count));
  snprintf(v.stat[1], sizeof(v.stat[1]), "161.975 / 162.025 MHz   ch A %lu ok   ch B %lu ok",
           static_cast<unsigned long>(s.crc_ok[0]), static_cast<unsigned long>(s.crc_ok[1]));
  snprintf(v.stat[2], sizeof(v.stat[2]), "%lu frames   %lu CRC bad   %lu IQ drops",
           static_cast<unsigned long>(s.frames[0] + s.frames[1]),
           static_cast<unsigned long>(s.crc_failed[0] + s.crc_failed[1]), static_cast<unsigned long>(s.iq_drops));
  if (g_show_targets) {
    for (uint8_t i = 0; i < s.target_count && v.row_count < compact_dash::kMaxRows; ++i) {
      const auto& t = s.targets[i];
      Row& r = v.rows[v.row_count++];
      const unsigned long id = t.identity_kind == ais_ui::IdentityKind::mmsi ? t.mmsi : t.source_id28;
      if (t.name[0]) strlcpy(r.main, t.name, sizeof(r.main));
      else snprintf(r.main, sizeof(r.main), "%lu", id);
      char detail[56] = "";
      size_t k = 0;
      if (t.has_speed) k += snprintf(detail + k, sizeof(detail) - k, "%.1f kn  ", t.speed_tenths_kn / 10.0);
      if (t.has_course && k < sizeof(detail))
        k += snprintf(detail + k, sizeof(detail) - k, "%.0f deg  ", t.course_tenths_deg / 10.0);
      if (t.destination[0] && k < sizeof(detail)) k += snprintf(detail + k, sizeof(detail) - k, "> %s  ", t.destination);
      if (k < sizeof(detail)) snprintf(detail + k, sizeof(detail) - k, "%lu", id);
      strlcpy(r.sub, detail, sizeof(r.sub));
      r.color = t.has_position && !t.position_stale ? kGreen : kWhite;
    }
  } else {
    for (uint8_t i = 0; i < s.message_count && v.row_count < compact_dash::kMaxRows; ++i) {
      const auto& m = s.messages[i];
      Row& r = v.rows[v.row_count++];
      snprintf(r.main, sizeof(r.main), "Type %u  ch %u  %s", static_cast<unsigned>(m.type),
               static_cast<unsigned>(m.channel), m.crc_ok ? "OK" : "CRC BAD");
      strlcpy(r.sub, m.summary, sizeof(r.sub));
      r.color = m.crc_ok ? kGreen : kRed;
    }
  }
}

void action(int index) {
  if (index == 0) g_show_targets = !g_show_targets;
}

}  // namespace

bool enter(const Snapshot& snapshot) {
  g_snap = &snapshot;
  compact_dash::register_provider({dashboards::Id::ais, fill, action, nullptr});
  if (!compact_dash::open(dashboards::Id::ais)) return false;
  g_active = true;
  compact_dash::draw_full();
  return true;
}

void update(const Snapshot& snapshot) {
  if (!g_active) return;
  g_snap = &snapshot;
  compact_dash::refresh(now_ms());
}

void leave() {
  g_active = false;
  g_snap = nullptr;
  compact_dash::close();
}

bool active() { return g_active; }
bool map_settled() { return true; }
ais_ui::View view() { return g_show_targets ? ais_ui::View::targets : ais_ui::View::messages; }
uint8_t protocol_type() { return 0; }

Action handle_touch(int32_t x, int32_t y) {
  if (!g_active) return {};
  if (compact_dash::touch(x, y, now_ms()) == compact_dash::TouchResult::home) return {ActionKind::close, 0};
  return {};
}

}  // namespace orcsdr::ais_ui_compact
