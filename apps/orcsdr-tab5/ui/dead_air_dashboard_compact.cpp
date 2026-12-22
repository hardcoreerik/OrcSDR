// CoreP4X (480x480) Dead Air dashboard: replaces dead_air_dashboard.cpp in the corep4x build with the same public entry
// points (dead_air_dashboard.hpp), drawn as the generic compact data page. Every number comes from the app's Snapshot and
// event journal; nothing here is simulated, and the spectrum / audio / orb views are not drawn on this screen size.
#include "dead_air_dashboard.hpp"

#include "compact_dash.hpp"

#include <esp_timer.h>

#include <cstdio>
#include <cstring>
#include <new>

namespace orcsdr::dead_air {
namespace {

using compact_dash::Row;
using compact_dash::View;

constexpr uint16_t kGreen = 0x7784, kOrange = 0xFD20, kMuted = 0x8D71, kWhite = 0xFFFF;

Snapshot* g_snap = nullptr;       // heap copy: the snapshot is large
EventModel* g_events = nullptr;
bool g_active = false;
Action g_pending{};

uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void fill(View& v) {
  strlcpy(v.empty_text, "No events yet...", sizeof(v.empty_text));
  if (g_snap == nullptr) {
    strlcpy(v.chip, "STARTING", sizeof(v.chip));
    return;
  }
  const Snapshot& s = *g_snap;
  strlcpy(v.action[0], s.scanning ? "Stop" : "Scan", sizeof(v.action[0]));
  strlcpy(v.action[1], s.recording ? "Rec:Stop" : "Record", sizeof(v.action[1]));
  strlcpy(v.action[2], s.sound_enabled ? "Mute" : "Unmute", sizeof(v.action[2]));
  strlcpy(v.chip, s.scanning ? "SCANNING" : (s.receiver_ready ? "LISTENING" : "NO RADIO"), sizeof(v.chip));
  v.chip_color = s.receiver_ready ? kGreen : kMuted;
  snprintf(v.stat[0], sizeof(v.stat[0]), "%lu.%03lu MHz   %s   %lu min",
           static_cast<unsigned long>(s.frequency_hz / 1000000), static_cast<unsigned long>((s.frequency_hz % 1000000) / 1000),
           s.demod, static_cast<unsigned long>(s.session_elapsed_s / 60));
  if (s.rf_level_dbfs.valid)
    snprintf(v.stat[1], sizeof(v.stat[1]), "RF %.1f dBFS (base %.1f)   audio %.0f dBFS",
             static_cast<double>(s.rf_level_dbfs.value), static_cast<double>(s.rf_level_dbfs.baseline),
             static_cast<double>(s.audio_level_dbfs.value));
  else
    strlcpy(v.stat[1], "RF level: no valid measurement yet", sizeof(v.stat[1]));
  if (s.temperature_c.valid && s.humidity_rh.valid)
    snprintf(v.stat[2], sizeof(v.stat[2]), "%.1f C   %.0f %% RH   %.0f hPa", static_cast<double>(s.temperature_c.value),
             static_cast<double>(s.humidity_rh.value), static_cast<double>(s.pressure_hpa.value));
  else
    strlcpy(v.stat[2], "No environment sensor reading", sizeof(v.stat[2]));
  if (g_events == nullptr) return;
  const size_t n = g_events->count();
  for (size_t i = 0; i < n && v.row_count < compact_dash::kMaxRows; ++i) {
    const Event* e = g_events->newest(i);
    if (e == nullptr) break;
    Row& r = v.rows[v.row_count++];
    snprintf(r.main, sizeof(r.main), "#%lu  %s", static_cast<unsigned long>(e->sequence), kind_name(e->kind));
    snprintf(r.sub, sizeof(r.sub), "%.1f (ref %.1f)  %lu.%03lu MHz", static_cast<double>(e->value),
             static_cast<double>(e->reference), static_cast<unsigned long>(e->frequency_hz / 1000000),
             static_cast<unsigned long>((e->frequency_hz % 1000000) / 1000));
    r.color = e->source == Source::manual ? kWhite : (e->source == Source::sweep ? kMuted : kOrange);
  }
}

void action(int index) {
  if (g_snap == nullptr) return;
  if (index == 0) g_pending = Action{g_snap->scanning ? ActionKind::stop_scan : ActionKind::start_scan, 0};
  else if (index == 1) g_pending = Action{g_snap->recording ? ActionKind::stop_recording : ActionKind::start_recording, 0};
  else if (index == 2) g_pending = Action{ActionKind::toggle_mute, 0};
}

}  // namespace

void attach_events(EventModel* model) { g_events = model; }

void enter(const Snapshot& snapshot) {
  if (g_snap == nullptr) g_snap = new (std::nothrow) Snapshot();
  if (g_snap == nullptr) return;
  *g_snap = snapshot;
  compact_dash::register_provider({dashboards::Id::dead_air, fill, action, nullptr});
  if (!compact_dash::open(dashboards::Id::dead_air)) return;
  g_active = true;
  compact_dash::draw_full();
}

void update(const Snapshot& snapshot) {
  if (!g_active || g_snap == nullptr) return;
  *g_snap = snapshot;
  compact_dash::refresh(now_ms());
}

void leave() {
  g_active = false;
  compact_dash::close();
}

bool active() { return g_active; }
PaintStats paint_stats() { return {}; }
bool draw_spectrum_frame(const float*, size_t, uint32_t, uint32_t) { return false; }
bool draw_audio_frame(const AudioView&, uint32_t) { return false; }
Page page() { return Page::overview; }
Overlay overlay() { return Overlay::none; }
void fx_event(const Event&, uint32_t) {}
void fx_idle(bool, float) {}
bool draw_fx(uint32_t) { return false; }

Action handle_touch(int32_t x, int32_t y, uint32_t now) {
  g_pending = Action{};
  if (!g_active) return {};
  if (compact_dash::touch(x, y, now) == compact_dash::TouchResult::home) return {ActionKind::close, 0};
  const Action out = g_pending;
  g_pending = Action{};
  return out;
}

bool self_check() { return true; }

}  // namespace orcsdr::dead_air
