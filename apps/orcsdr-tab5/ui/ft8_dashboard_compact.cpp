// CoreP4X (480x480) FT8/FT4 dashboard: replaces ft8_dashboard.cpp in the corep4x build with the same public entry
// points (ft8_dashboard.hpp), drawn as the generic compact data page. Decoding, the receiver and every action stay
// in the app; this file only turns the snapshot into rows and returns the actions a tap asks for.
#include "ft8_dashboard.hpp"

#include "compact_dash.hpp"

#include <esp_heap_caps.h>
#include <esp_timer.h>

#include <cstdio>
#include <cstring>
#include <new>

namespace orcsdr::ft8 {
namespace {

using compact_dash::Row;
using compact_dash::View;

constexpr uint16_t kGreen = 0x7784, kOrange = 0xFD20, kMuted = 0x8D71, kWhite = 0xFFFF;

Snapshot* g_snap = nullptr;       // PSRAM copy: the snapshot is too big for the UI task stack
bool g_active = false;
Tab g_tab = Tab::decodes;
Action g_pending{};
HeardLookup g_heard = nullptr;

uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

bool ensure_copy() {
  if (g_snap != nullptr) return true;
  void* memory = heap_caps_malloc(sizeof(Snapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (memory == nullptr) return false;
  g_snap = new (memory) Snapshot();
  return true;
}

const char* decoder_name(DecoderState s) {
  switch (s) {
    case DecoderState::unbound: return "NO DECODER";
    case DecoderState::armed: return "ARMED";
    case DecoderState::listening: return "LISTEN";
    case DecoderState::decoding: return "DECODING";
    case DecoderState::ready: return "READY";
    case DecoderState::error: return "ERROR";
    case DecoderState::no_memory: return "NO MEMORY";
  }
  return "?";
}

void fill(View& v) {
  strlcpy(v.action[0], "Band", sizeof(v.action[0]));
  strlcpy(v.action[1], "Clear", sizeof(v.action[1]));
  strlcpy(v.empty_text, "Waiting for the next slot...", sizeof(v.empty_text));
  if (g_snap == nullptr) {
    strlcpy(v.chip, "STARTING", sizeof(v.chip));
    return;
  }
  const Snapshot& s = *g_snap;
  strlcpy(v.chip, decoder_name(s.decoder_state), sizeof(v.chip));
  v.chip_color = s.decoder_state == DecoderState::listening || s.decoder_state == DecoderState::decoding ? kGreen : kMuted;
  const BandPreset* b = band(s.selected_band);
  const uint32_t dial = s.dial_hz ? s.dial_hz : (b != nullptr ? b->dial_hz : 0);
  snprintf(v.stat[0], sizeof(v.stat[0]), "%s   %s   %lu.%03lu MHz", mode_name(s.mode), b != nullptr ? b->label : "?",
           static_cast<unsigned long>(dial / 1000000), static_cast<unsigned long>((dial % 1000000) / 1000));
  if (s.clock_valid) {
    const SlotClock slot = slot_clock(s.utc_ms, s.mode);
    snprintf(v.stat[1], sizeof(v.stat[1]), "Slot %lu   %lu s left   level %.0f dBFS",
             static_cast<unsigned long>(slot.slot_index), static_cast<unsigned long>(slot.remaining_ms / 1000),
             static_cast<double>(s.iq_dbfs));
  } else {
    strlcpy(v.stat[1], "Clock not set: FT8 needs accurate UTC", sizeof(v.stat[1]));
  }
  snprintf(v.stat[2], sizeof(v.stat[2]), "%u decodes last slot   %u candidates",
           static_cast<unsigned>(s.last_slot_decodes), static_cast<unsigned>(s.candidate_count));
  // Newest first.
  for (size_t i = 0; i < s.decode_count && v.row_count < compact_dash::kMaxRows; ++i) {
    const Decode& d = s.decodes[s.decode_count - 1 - i];
    Row& r = v.rows[v.row_count++];
    snprintf(r.main, sizeof(r.main), "%s  %+d dB", d.callsign[0] ? d.callsign : "?", static_cast<int>(d.snr_db));
    snprintf(r.sub, sizeof(r.sub), "%s", d.message);
    r.color = d.kind == DecodeKind::cq ? kGreen : kWhite;
  }
}

void action(int index) {
  if (g_snap == nullptr) return;
  if (index == 0) {   // next band, wrapping
    const size_t next = (g_snap->selected_band + 1) % band_count();
    const uint32_t dial = mode_dial_hz(next, g_snap->mode);
    g_pending = Action{ActionKind::tune_band, dial};
  } else if (index == 1) {
    g_pending = Action{ActionKind::clear_decodes, 0};
  }
}

}  // namespace

void set_heard_lookup(HeardLookup lookup) { g_heard = lookup; }

void enter(const Snapshot& snapshot) {
  if (!ensure_copy()) return;
  *g_snap = snapshot;
  compact_dash::register_provider({dashboards::Id::ft8, fill, action, nullptr});
  if (!compact_dash::open(dashboards::Id::ft8)) return;
  g_active = true;
  compact_dash::draw_full();
}

void update(const Snapshot& snapshot) {
  if (!g_active || g_snap == nullptr) return;
  *g_snap = snapshot;
  compact_dash::refresh(now_ms());
}

void pump_waterfall(uint32_t) {}

void draw() {
  if (g_active) compact_dash::draw_full();
}

Action handle_touch(int32_t x, int32_t y) {
  g_pending = Action{};
  if (!g_active) return {};
  if (compact_dash::touch(x, y, now_ms()) == compact_dash::TouchResult::home) return {ActionKind::go_home, 0};
  const Action out = g_pending;
  g_pending = Action{};
  return out;
}

void leave() {
  g_active = false;
  compact_dash::close();
}

bool active() { return g_active; }
Tab tab() { return g_tab; }
void set_header_hook(void (*)()) {}
void select_tab(Tab tab) { g_tab = tab; }
bool open_decode_item(size_t) { return false; }

const Snapshot& snapshot() {
  static const Snapshot empty{};
  return g_snap != nullptr ? *g_snap : empty;
}

uint32_t tune_step_hz() { return 1000; }
bool dashboard_self_check() { return true; }

}  // namespace orcsdr::ft8
