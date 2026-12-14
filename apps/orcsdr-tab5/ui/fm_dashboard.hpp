#pragma once

#include <cstddef>
#include <cstdint>

namespace orcsdr::fm {

enum class View : uint8_t { listen, spectrum, station_rds, rf_health,
#ifdef ORC_HD_DASH
  hd_radio,
#endif
  settings, count };

struct Snapshot {
  uint32_t frequency_hz = 0;
  uint32_t step_hz = 100000;
  uint32_t filter_bandwidth_hz = 180000;
  uint32_t span_hz = 2000000;
  uint32_t effective_sps = 0;
  uint32_t target_sps = 960000;
  uint32_t usb_overruns = 0;
  uint32_t consumer_drops = 0;
  uint32_t audio_underruns = 0;
  uint32_t dsp_percent = 0;
#ifdef ORC_HD_DASH
  bool hd_active = false;
  uint32_t decode_ms = 0, decode_seq = 0, hd_buffer = 0;
  uint32_t hd_requested = 0, hd_speaker = 0, hd_damaged = 0, hd_rejected = 0;
#endif
  int32_t audio_ring_pressure_percent = -1;
  int32_t battery_percent = -1;
  float relative_dbfs = -90.0f;
  float left_dbfs = -90.0f;
  float right_dbfs = -90.0f;
  bool running = false;
  bool driver_ready = false;
  bool stereo = false;
  bool rds_carrier = false;
  bool rds_locked = false;
  bool wifi_connected = false;
  bool sound_enabled = true;
  bool graphics_enabled = true;
  bool recording = false;
  bool preset_scanning = false;
  bool gain_auto = true;
  bool gain_auto_selecting = false;
  float clipping_percent = 0.0f;
  int gain_tenth_db = 0;
  int gain_steps_tenth_db[32]{};
  uint8_t gain_step_count = 0;
  uint8_t volume = 0;
  uint8_t preset_index = 0;
  uint8_t preset_count = 0;
  char program_service[9]{};
  char radio_text[65]{};
  char pi_code[5]{};
  char program_type[17]{};
  char db_match[48]{};
  char last_error[32]{};
};

enum class ActionKind : uint8_t {
  none,
  tune_hz,
  step_down,
  step_up,
  seek_down,
  seek_up,
  save_preset,
  step_cycle,
  filter_down,
  filter_up,
  span_down,
  span_up,
  sound_toggle,
  volume_down,
  volume_up,
  graphics_toggle,
  recording_toggle,
  gain_auto,
  gain_tenth_db,
  scan_presets,
  open_device_settings,
  exit_to_browse,
  step_cycle_previous,
#ifdef ORC_HD_DASH
  hd_action,
#endif
};

struct Action {
  ActionKind kind = ActionKind::none;
  uint32_t value = 0;
};

#ifdef ORC_HD_DASH
const char* artwork_status(unsigned revision);
#endif
void enter(const Snapshot& snapshot);
void leave();
void draw();
void update(const Snapshot& snapshot);
void draw_spectrum(const float* levels, size_t first_bin, size_t visible_bins, float floor);
Action handle_touch(int32_t x, int32_t y);
Action handle_gain_drag(int32_t x, int32_t y);
bool active();
// Direct frequency entry (the shared numpad): is it showing, and open it.
bool keypad_open();
uint32_t spectrum_fps();       // spectrum frames drawn in the last second
uint32_t spectrum_draw_ms();   // time the last frame took to draw
void begin_frequency_entry();
bool spectrum_active();
View view();
void show_documentation_view(View view, const Snapshot& snapshot,
                             bool show_volume_tray = false,
                             bool show_frequency_keypad = false);
bool self_check();

}  // namespace orcsdr::fm
