#include "digital_voice_compact.hpp"

#include <esp_timer.h>

#include <cstdio>
#include <cstring>

namespace orcsdr::digital_voice_ui {
namespace {

using compact_dash::Row;
using compact_dash::View;

constexpr uint16_t kGreen = 0x7784, kOrange = 0xFD20, kMuted = 0x8D71, kWhite = 0xFFFF;

const Snapshot* g_snap = nullptr;
bool g_show_systems = false;
Action g_pending{};          // set by a footer action, returned by the next touch()

uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void mhz(char* out, size_t size, uint32_t hz) {
  snprintf(out, size, "%lu.%04lu MHz", static_cast<unsigned long>(hz / 1000000),
           static_cast<unsigned long>((hz % 1000000) / 100));
}

void fill(View& v) {
  strlcpy(v.empty_text, g_show_systems ? "No systems found yet..." : "Nothing heard yet...", sizeof(v.empty_text));
  strlcpy(v.action[2], g_show_systems ? "Heard" : "Systems", sizeof(v.action[2]));
  if (g_snap == nullptr) {
    strlcpy(v.chip, "STARTING", sizeof(v.chip));
    return;
  }
  const Snapshot& s = *g_snap;
  const bool scanning = s.scan.phase == ScanPhase::scanning || s.scan.phase == ScanPhase::settling ||
                        s.scan.phase == ScanPhase::holding;
  strlcpy(v.chip, receiver_name(s.receiver), sizeof(v.chip));
  v.chip_color = s.receiver == Receiver::receiving ? kGreen : kMuted;
  strlcpy(v.action[0], scanning || s.discover_running ? "Stop" : "Scan", sizeof(v.action[0]));
  if (s.can_hold) strlcpy(v.action[1], s.scan_on_hold ? "Resume" : "Hold", sizeof(v.action[1]));

  char f[20] = "-";
  if (s.has_frequency) mhz(f, sizeof(f), s.frequency_hz);
  snprintf(v.stat[0], sizeof(v.stat[0]), "%s   %s", protocol_name(s.protocol), f);
  if (s.has_destination || s.has_source) {
    snprintf(v.stat[1], sizeof(v.stat[1]), "%s %lu  <  %lu   %s%s", s.group_call ? "TG" : "ID",
             static_cast<unsigned long>(s.destination_id), static_cast<unsigned long>(s.source_id),
             s.encryption_known && s.is_encrypted ? "ENCRYPTED" : "", s.destination_label);
  } else {
    strlcpy(v.stat[1], "No call in progress", sizeof(v.stat[1]));
  }
  if (s.discover_running)
    snprintf(v.stat[2], sizeof(v.stat[2]), "Discovering: %u found, %u candidates",
             static_cast<unsigned>(s.discover_found), static_cast<unsigned>(s.discover_candidates));
  else if (scanning)
    snprintf(v.stat[2], sizeof(v.stat[2]), "Scanning %u/%u   %lu validated", static_cast<unsigned>(s.scan.channel_index),
             static_cast<unsigned>(s.scan.planned), static_cast<unsigned long>(s.scan.validated_hits));
  else
    snprintf(v.stat[2], sizeof(v.stat[2]), "Idle   %u systems known", static_cast<unsigned>(s.db_systems));

  if (g_show_systems) {
    for (uint8_t i = 0; i < s.observed_system_count && v.row_count < compact_dash::kMaxRows; ++i) {
      const auto& o = s.observed_systems[i];
      Row& r = v.rows[v.row_count++];
      char of[20] = "-";
      if (o.has_frequency) mhz(of, sizeof(of), o.frequency_hz);
      snprintf(r.main, sizeof(r.main), "%s  %s", protocol_name(o.protocol), o.picked[0] ? o.picked : of);
      snprintf(r.sub, sizeof(r.sub), "%s   heard %lu   %u TG   %u users", of, static_cast<unsigned long>(o.heard_count),
               static_cast<unsigned>(o.talkgroup_count), static_cast<unsigned>(o.subscriber_count));
      r.color = kGreen;
    }
  } else {
    for (uint8_t i = 0; i < s.history_count && v.row_count < compact_dash::kMaxRows; ++i) {
      const auto& h = s.history[i];
      Row& r = v.rows[v.row_count++];
      char hf[20] = "-";
      if (h.frequency_hz) mhz(hf, sizeof(hf), h.frequency_hz);
      snprintf(r.main, sizeof(r.main), "%s  %s %lu", protocol_name(h.protocol), h.group_call ? "TG" : "ID",
               static_cast<unsigned long>(h.has_destination ? h.destination_id : 0));
      snprintf(r.sub, sizeof(r.sub), "%s  src %lu  %s %s", hf, static_cast<unsigned long>(h.has_source ? h.source_id : 0),
               h.time_utc, h.label);
      r.color = h.origin == Origin::live ? kGreen : kOrange;
    }
  }
}

void action(int index) {
  if (index == 0) g_pending = Action{ActionKind::scan, 0, 0};
  else if (index == 1) g_pending = Action{ActionKind::toggle_hold, 0, 0};
  else if (index == 2) g_show_systems = !g_show_systems;
}

}  // namespace

bool SurfaceCompact::draw(lgfx::LovyanGFX&, const Snapshot& snapshot, bool, HeaderHook) {
  g_snap = &snapshot;
  compact_dash::register_provider({dashboards::Id::digital_voice, fill, action, nullptr});
  if (!compact_dash::open(dashboards::Id::digital_voice)) return false;
  active_ = true;
  compact_dash::draw_full();
  return true;
}

bool SurfaceCompact::update(lgfx::LovyanGFX&, const Snapshot& snapshot, bool overlay_open) {
  g_snap = &snapshot;
  if (!active_ || overlay_open) return true;
  compact_dash::refresh(now_ms());
  return true;
}

Action SurfaceCompact::touch(int32_t x, int32_t y, const Snapshot& snapshot, bool) {
  g_snap = &snapshot;
  g_pending = Action{};
  if (!active_) return {};
  if (compact_dash::touch(x, y, now_ms()) == compact_dash::TouchResult::home) home_requested_ = true;
  const Action out = g_pending;
  g_pending = Action{};
  return out;
}

void SurfaceCompact::leave() {
  active_ = false;
  g_snap = nullptr;
  compact_dash::close();
}

bool SurfaceCompact::take_home_request() {
  const bool requested = home_requested_;
  home_requested_ = false;
  return requested;
}

}  // namespace orcsdr::digital_voice_ui
