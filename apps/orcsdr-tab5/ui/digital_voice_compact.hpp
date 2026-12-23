#pragma once
// CoreP4X (480x480) counterpart of digital_voice_ui::Surface: the same calls, state (UiState), actions and snapshots, drawn as a
// 480x480 dashboard with the same seven tabs. The shared header is drawn by the application and its taps never arrive here.
#include "digital_voice_compact_graphs.hpp"
#include "digital_voice_compact_layout.hpp"
#include "digital_voice_compact_paint.hpp"
#include "digital_voice_dashboard.hpp"

namespace orcsdr::digital_voice_ui {

class SurfaceCompact final {
 public:
  using HeaderHook = void (*)();
  void enter();
  void leave();
  bool draw(lgfx::LovyanGFX& display, const Snapshot& snapshot, bool overlay_open, HeaderHook shared_header);
  bool update(lgfx::LovyanGFX& display, const Snapshot& snapshot, bool overlay_open);
  Action touch(int32_t x, int32_t y, const Snapshot& snapshot, bool overlay_open);
  const UiState& state() const { return state_; }
  void set_match(const freq_match::Report* report) { state_.match_report = report; }
  void set_match_used(uint8_t row_plus_one) { state_.match_used = row_plus_one; }
  void set_plot(const live_monitor::PlotData* plot) { plot_ = plot; }
  void set_keypad(const KeypadOps* ops) { keypad_ = ops; }
  bool active() const { return active_; }

 private:
  // What the wide screen shows side by side and this one shows in turn. Presentation only; UiState holds everything shared.
  enum class ScanBody : uint8_t { status, picker, signals, detail };
  struct Pages {
    bool scan_signals = false, scan_detail = false;
    bool heard_detail = false, system_detail = false, bands = false;
    bool live_numbers = false, signal_numbers = false;
    uint8_t setup = 0;                 // GENERAL, P25, BANDS
    uint8_t info = 0;
    bool match_notes = false;
  };

  View view() const { return state_.view == View::follow ? View::live : state_.view; }   // FOLLOW is shown on LIVE
  bool live_monitor_shown() const { return view() == View::live && state_.density == Density::discovery_first; }
  ScanBody scan_body(const Snapshot& s) const;
  uint32_t page_key(const Snapshot& s) const;
  void show_page(const Snapshot& s);
  void draw_page(const Snapshot& s);
  void draw_graphs(const Snapshot& s, bool force);
  void draw_keypad(const char* title);

  void strip(const Snapshot& s);
  void info_page();
  void match_page();
  void scan_page(const Snapshot& s);
  void picker(const Snapshot& s);
  void signals(const Snapshot& s);
  void signal_detail(const Snapshot& s);
  void live_page(const Snapshot& s);
  void live_numbers(const Snapshot& s);
  void live_popup(const Snapshot& s);
  void analysis_page(const Snapshot& s);
  void discover_page(const Snapshot& s);
  void discover_progress(const Snapshot& s);
  void band_buttons(const Snapshot& s, bool enabled);
  void heard_page(const Snapshot& s);
  void heard_detail(const Snapshot& s);
  void systems_page(const Snapshot& s);
  void system_row(const Snapshot& s, unsigned index, const cui::Rect& r, bool selected);
  void system_detail(const Snapshot& s);
  void signal_page(const Snapshot& s);
  void signal_numbers(const Snapshot& s);
  void setup_page(const Snapshot& s);

  Action touch_page(int x, int y, const Snapshot& s);
  Action touch_scan(int x, int y, const Snapshot& s);
  Action touch_live(int x, int y, const Snapshot& s);
  Action touch_discover(int x, int y, const Snapshot& s);
  Action touch_heard(int x, int y, const Snapshot& s);
  Action touch_systems(int x, int y, const Snapshot& s);
  Action touch_setup(int x, int y, const Snapshot& s);

  UiState state_{};
  Pages pages_{};
  compact::Widgets w_;
  compact::Graphs graphs_;
  const live_monitor::PlotData* plot_ = nullptr;
  const KeypadOps* keypad_ = nullptr;
  uint32_t key_ = 0, revision_ = 0, audio_revision_ = 0, painted_ms_ = 0, strip_ms_ = 0;
  bool active_ = false, stale_ = false, keypad_drawn_ = false;
};

}  // namespace orcsdr::digital_voice_ui
