#include "digital_voice_dashboard_surface.hpp"
#include "screen_controller.hpp"
#include "dashboard_info_button.hpp"
#include <cstdlib>

namespace orcsdr::digital_voice_ui {
namespace {
constexpr screens::Id kOwner = screens::Id::digital_voice;
}
bool Surface::draw(lgfx::LovyanGFX& display, const Snapshot& snapshot,
                   bool overlay_open, HeaderHook shared_header) {
  if (!screens::owns(kOwner) || overlay_open) return false;
  if (!dashboard_.active() && shared_header) shared_header();
  return dashboard_.present(display, snapshot, state_, true, false);
}
bool Surface::update(lgfx::LovyanGFX& display, const Snapshot& snapshot, bool overlay_open) {
  if (!screens::owns(kOwner) || overlay_open) return false;
  return dashboard_.present(display, snapshot, state_, true, false);
}
Action Surface::touch(int32_t x, int32_t y, const Snapshot& snapshot, bool overlay_open) {
  if (!screens::owns(kOwner) || overlay_open) return {};
  if (state_.keypad_open) {                                    // the shared number pad owns every touch while it is open
    const KeypadOps* k = dashboard_.keypad();
    if (!k || !k->touch) { state_.keypad_open = false; return {}; }
    const int r = k->touch(static_cast<int>(x), static_cast<int>(y), state_.keypad_entry, sizeof(state_.keypad_entry));
    if (r == 2) { state_.keypad_open = false; return {}; }
    if (r == 3) {
      char* end = nullptr;
      const double mhz = std::strtod(state_.keypad_entry, &end);
      const double hz = mhz * 1e6;
      if (end == state_.keypad_entry || hz < 24.0e6 || hz > 1766.0e6) { state_.keypad_entry[0] = 0; return {}; }   // not a frequency this receiver can tune: stay open, field cleared
      Action a{ActionKind::tune_frequency, 0, static_cast<uint32_t>(hz + 0.5)};
      apply_ui_action(state_, a, snapshot);
      return a;
    }
    return {};
  }
  if (info_button::hit(x, y)) {                 // the standard (i) in the header: UI only
    apply_ui_action(state_, Action{ActionKind::toggle_info, 0}, snapshot);
    return {};
  }
  if (y < 104) return {};
  const Action action = dashboard_.handle_touch(x, y, snapshot, state_);
  if (apply_ui_action(state_, action, snapshot)) return {}; // UI-only, repaint next tick
  return action; // receiver-owned scan/hold/skip/save; caller validates again
}
} // namespace orcsdr::digital_voice_ui
