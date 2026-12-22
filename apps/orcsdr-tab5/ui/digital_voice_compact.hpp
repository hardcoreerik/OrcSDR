#pragma once
// CoreP4X (480x480) stand-in for digital_voice_ui::Surface: the same calls digital_voice_app makes, drawn as the generic
// compact data page. Receiver, scan and storage actions are returned to the app exactly as the wide Surface does.
#include "compact_dash.hpp"
#include "digital_voice_dashboard_model.hpp"

#include <M5Unified.h>

namespace orcsdr::digital_voice_ui {

class SurfaceCompact final {
 public:
  using HeaderHook = void (*)();
  void enter() { state_ = {}; }
  void leave();
  bool draw(lgfx::LovyanGFX& display, const Snapshot& snapshot, bool overlay_open, HeaderHook shared_header);
  bool update(lgfx::LovyanGFX& display, const Snapshot& snapshot, bool overlay_open);
  Action touch(int32_t x, int32_t y, const Snapshot& snapshot, bool overlay_open);
  const UiState& state() const { return state_; }
  template <class T> void set_match(const T*) {}
  void set_match_used(uint8_t) {}
  template <class T> void set_plot(const T*) {}
  template <class T> void set_keypad(const T*) {}
  bool active() const { return active_; }
  // True once after the page's Home button was tapped; the app then leaves to Home.
  bool take_home_request();

 private:
  UiState state_{};
  bool active_ = false;
  bool home_requested_ = false;
};

}  // namespace orcsdr::digital_voice_ui
