// CoreP4X (480x480) Visualizer: replaces rf_visualizer.cpp in the corep4x build with the same public entry points
// (rf_visualizer.hpp), the same twelve views, controls, presets, gestures, saved settings and serial commands.
//   rf_visualizer_compact_layout.hpp   geometry and pixel arithmetic (host-tested)
//   rf_visualizer_model_compact.inc    settings, presets, histories, analysis observer
//   rf_visualizer_plots_compact.inc    the views, composed in an off-screen canvas
//   rf_visualizer_panels_compact.inc   title, control bar, chooser, control drawer, messages
// Touch and serial commands only change state; service_ui() (the UI task) owns every pixel.
#include "rf_visualizer.hpp"

#include "compact_ui.hpp"
#include "nvs_store.hpp"
#include "redraw_guard.hpp"
#include "rf_analysis.hpp"
#include "rf_visualizer_compact_layout.hpp"
#include "text_editor.hpp"

#include <M5Unified.h>
#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <strings.h>
#include <utility>

namespace orcsdr::visualizer {
namespace {

using Frame = rf_analysis::Snapshot;

constexpr const char* kPersistKey = "rf_vis";
constexpr uint32_t kPersistMagic = 0x52565631;
constexpr uint16_t kPersistVersion = 1;
constexpr size_t kMaxControls = 192;
constexpr size_t kMaxShown = 48;
constexpr size_t kPresetValues = 32;
constexpr size_t kCustomPresets = 4;
constexpr size_t kBins = 1024;
constexpr size_t kDensityRows = layout::kPlotH / 2;
constexpr size_t kDopplerColumns = layout::kPlotW / 2;
constexpr size_t kOccupancyRows = 24;
constexpr size_t kMaxBands = 32;
constexpr uint32_t kHudTimeoutMs = 3000;
constexpr uint32_t kLongPressMs = 650;
constexpr uint32_t kDoubleTapMs = 350;
constexpr uint32_t kMinSpanHz = 150000;
constexpr float kPi = 3.14159265358979323846f;
constexpr uint16_t kBg = TFT_BLACK, kPanel = 0x0841, kGrid = 0x2945, kCyan = 0x05ff, kGreen = 0x6fe0, kMuted = 0x7bef,
                   kYellow = 0xff80, kMagenta = 0xf81f;

struct Preset {
  char name[21];
  float values[kPresetValues];
  uint8_t value_count;
  bool used;
};

struct Persisted {   // the same record as the 1280x720 build
  uint32_t magic;
  uint16_t version;
  uint16_t bytes;
  uint8_t last_view;
  uint8_t reserved[3];
  float values[kMaxControls];
  Preset presets[static_cast<size_t>(View::count)][kCustomPresets];
};

struct Gesture {
  bool down = false;
  bool long_fired = false;
  int32_t x = 0, y = 0;             // where it began
  int32_t last_x = 0, last_y = 0;
  uint32_t started_ms = 0;
};

struct ChannelState {   // zero-initialized: it lives in PSRAM; reset_channels() sets the starting values
  float nco_i, nco_q, lpf_i, lpf_q, previous_i, previous_q, dc, level, squelch, offset_hz;
  uint8_t phase, demod;
  bool have_previous, muted;
};

struct Levels {
  float floor, ceiling;
  bool valid;
};

struct Occupancy {
  uint32_t frames[kMaxBands], busy[kMaxBands], dwell_ms[kMaxBands], bin_busy[kMaxBands];
  uint8_t heatmap[kOccupancyRows][kMaxBands];
  uint32_t bin_frames, bin_started_ms;
  size_t head, count;
};

struct Work {   // drawing scratch, in PSRAM while the page is open
  uint16_t pixels[layout::kPlotW * 2];
  uint16_t colors[256];
  uint8_t row[kBins];
  int16_t track[kDopplerColumns];
};

NvsStore* g_store = nullptr;
AudioSink g_audio_sink = nullptr;
Persisted* g_persist = nullptr;
bool g_initialized = false;
Runtime g_runtime{};
portMUX_TYPE g_runtime_mux = portMUX_INITIALIZER_UNLOCKED;
std::atomic<bool> g_active{false};
std::atomic<uint8_t> g_view{0};
SemaphoreHandle_t g_frame_mutex = nullptr, g_history_mutex = nullptr;
Frame *g_frame = nullptr, *g_ui_frame = nullptr, *g_observer_frame = nullptr;
Work* g_work = nullptr;
M5Canvas* g_canvas = nullptr;

uint8_t *g_history = nullptr, *g_density = nullptr, *g_density_snapshot = nullptr, *g_doppler_snapshot = nullptr;
size_t g_history_rows = 0, g_history_head = 0, g_history_count = 0;
uint32_t g_last_density_decay_ms = 0;
uint8_t g_density_decay_phase = 0;
EXT_RAM_BSS_ATTR Occupancy g_occupancy;
EXT_RAM_BSS_ATTR ChannelState g_channels[16];   // one for every tile
uint8_t g_selected_channel = 0;
bool g_channel_solo = false;

Levels g_spectrum_levels{-110, -20, false}, g_phosphor_levels{-110, -20, false}, g_waterfall_levels{-80, -30, false},
    g_audio_levels{-100, -20, false};
bool g_picture_started = false;   // a scrolling view has its first row or column
bool g_note_shown = false;
uint32_t g_last_row_ms = 0, g_last_draw_ms = 0, g_last_status_ms = 0, g_drawn_revision = 0;

std::atomic<uint32_t> g_analysis_frames{0};
uint32_t g_presentation_frames = 0, g_last_report_ms = 0;
float g_analysis_fps = 0, g_presentation_fps = 0;
uint32_t g_last_health_ms = 0, g_stable_since_ms = 0;
uint32_t g_last_usb_overruns = 0, g_last_consumer_drops = 0, g_last_audio_drops = 0;
std::atomic<uint8_t> g_effective_quality{1};

bool g_inspect = false;           // the control bar is showing
bool g_hud_locked = false, g_drawer = false, g_chooser = false;
bool g_had_source = false;
bool g_repaint_all = false, g_repaint_plot = false;
uint8_t g_drawer_page = 0;
int g_control_scroll = 0;
uint32_t g_hud_hide_ms = 0, g_message_until_ms = 0;
char g_message[64]{};
Gesture g_gesture{};
bool g_wait_release = false;      // the finger that opened this page, or closed the editor, must lift first
uint32_t g_last_tap_ms = 0;
int32_t g_last_tap_x = 0, g_last_tap_y = 0;
bool g_preset_naming = false, g_editor_pressed = false, g_editor_draw = false;
size_t g_selected_preset = 0;
uint32_t g_persist_due_ms = 0;

uint8_t g_origin_screen = 0, g_origin_tab = 0;
Action g_action{};
portMUX_TYPE g_action_mux = portMUX_INITIALIZER_UNLOCKED;

#include "rf_visualizer_model_compact.inc"

bool source_available() { return runtime_copy().source_available; }

#include "rf_visualizer_plots_compact.inc"
#include "rf_visualizer_panels_compact.inc"

void show_bar() {
  g_inspect = true;
  g_hud_hide_ms = millis() + kHudTimeoutMs;
}

void restart_picture() {   // the next frame starts a scrolling view afresh
  g_picture_started = g_note_shown = false;
  g_drawn_revision = 0;
  g_last_draw_ms = 0;
  if (g_canvas) plot_note(source_available() ? "WAITING FOR SAMPLES" : "");
}

void go_to_view(View next) {
  g_view.store(static_cast<uint8_t>(next), std::memory_order_release);
  g_persist->last_view = static_cast<uint8_t>(next);
  g_persist_due_ms = std::max<uint32_t>(1, millis() + 2000);
  if (!active()) return;
  set_by_id("visual.freeze", 0, false);   // a frozen new view would stay empty
  g_control_scroll = 0;
  allocate_view_buffers(next);
  configure_analysis();
  restart_picture();
  g_repaint_plot = true;
}

void switch_view(int delta) {
  constexpr int count = static_cast<int>(View::count);
  go_to_view(static_cast<View>(((static_cast<int>(view()) + delta) % count + count) % count));
}

void clear_frame_levels(float (Frame::*levels)[rf_analysis::kMaxBins]) {
  if (xSemaphoreTake(g_frame_mutex, pdMS_TO_TICKS(10)) != pdTRUE) return;
  std::fill(std::begin(g_frame->*levels), std::end(g_frame->*levels), -160.0f);
  xSemaphoreGive(g_frame_mutex);
}

void run_action(const ControlDescriptor& c) {
  const auto is = [&](const char* id) { return strcmp(c.id, id) == 0; };
  if (is("visual.reset")) {
    reset_view_defaults();
    message("VIEW RESET");
  } else if (is("fft.clear_peak") || is("peakavg.clear_hold")) {
    rf_analysis::clear_peak();
    clear_frame_levels(&Frame::peak);
    message("PEAK HOLD CLEARED");
  } else if (is("peakavg.clear_average")) {
    rf_analysis::clear_average();
    clear_frame_levels(&Frame::average);
    message("AVERAGE RESTARTED");
  } else if (strstr(c.id, "clear") || strstr(c.id, "reset_session")) {
    clear_histories();
    if (active()) {
      restart_picture();
      g_repaint_plot = true;
    }
    message("HISTORY CLEARED");
  } else if (is("iqscope.arm_single")) {
    set_by_id("visual.freeze", 0, false);
    message("SINGLE ARMED");
  } else {   // Save CSV, Lock Track, Edit/Reset Plan, Reset Camera: no code behind them on either board yet
    message("NOT AVAILABLE YET");
  }
}

void adjust_control(const ControlDescriptor& c, int direction) {
  if (!available(c)) {
    message(c.disabled_reason && c.disabled_reason[0] ? c.disabled_reason : "CONTROL UNAVAILABLE");
    return;
  }
  if (c.kind == ControlKind::action) {
    run_action(c);
    return;
  }
  size_t index = 0;
  find_control(c.id, &index);
  const float next = g_persist->values[index] + direction * c.step;
  if (strcmp(c.id, "audiospec.source") == 0 && (next == 1 || next == 2) && !(capabilities() & cap_stereo_audio)) {
    message("STEREO SOURCE UNAVAILABLE");
    return;
  }
  set_value(index, next);
  if (strcmp(c.id, "rf.center_hz") == 0) queue_action(ActionKind::tune_hz, static_cast<uint32_t>(g_persist->values[index]));
  if (strcmp(c.id, "rf.span_hz") == 0) queue_action(ActionKind::span_hz, static_cast<uint32_t>(g_persist->values[index]));
}

void begin_naming(const char* initial) {
  text_editor::begin("PRESET NAME", initial, sizeof(Preset::name) - 1, false, "SAVE");
  g_preset_naming = g_editor_draw = true;
  g_editor_pressed = false;
}

void handle_preset_tap(int x, int y) {
  if (layout::quick_preset(0).contains(x, y)) {
    reset_view_defaults();
    message("DEFAULTS APPLIED");
  } else if (layout::quick_preset(1).contains(x, y)) {
    set_by_id("visual.quality", 0);
    message("MAX DETAIL");
  } else if (layout::quick_preset(2).contains(x, y)) {
    set_by_id("visual.quality", 2);
    message("RADIO PRIORITY");
  } else if (layout::kRename.contains(x, y)) {
    const Preset& preset = preset_at(g_selected_preset);
    begin_naming(preset.used ? preset.name : "Custom");
  }
  for (size_t i = 0; i < kCustomPresets; ++i) {
    if (!layout::preset_slot(static_cast<int>(i)).contains(x, y)) continue;
    g_selected_preset = i;
    const Preset& preset = preset_at(i);
    if (preset.used) {
      apply_view_values(view(), preset);
      message("PRESET APPLIED");
    } else {
      char initial[21];
      snprintf(initial, sizeof(initial), "Custom %u", static_cast<unsigned>(i + 1));
      begin_naming(initial);
    }
  }
}

void close_drawer() {
  g_drawer = false;
  g_hud_hide_ms = millis() + kHudTimeoutMs;
}

void handle_drawer_tap(int x, int y) {
  for (int i = 0; i < 5; ++i) {
    if (!layout::drawer_tab(i).contains(x, y)) continue;
    if (i == 4) {
      close_drawer();
    } else {
      g_drawer_page = static_cast<uint8_t>(i);
      g_control_scroll = 0;
    }
    return;
  }
  if (g_drawer_page == 3) {
    handle_preset_tap(x, y);
    return;
  }
  const ControlDescriptor* shown[kMaxShown]{};
  const int count = static_cast<int>(visible_controls(shown, kMaxShown));
  if (layout::kScrollUp.contains(x, y)) g_control_scroll = layout::scroll_step(g_control_scroll, count, -1);
  else if (layout::kScrollDown.contains(x, y)) g_control_scroll = layout::scroll_step(g_control_scroll, count, 1);
  for (int row = 0; row < layout::kDrawerRows && g_control_scroll + row < count; ++row)
    if (layout::row_action(row).contains(x, y))   // minus, value and plus; the value steps up, as plus does
      adjust_control(*shown[g_control_scroll + row], layout::row_minus(row).contains(x, y) ? -1 : 1);
}

void open_drawer() {
  show_bar();
  g_chooser = false;
  g_drawer = true;
  g_drawer_page = 0;
  g_control_scroll = 0;
}

// Halves the span; past the narrowest, back to the widest the receiver allows.
void step_span() {
  const Runtime runtime = runtime_copy();
  if (!runtime.source_available) {
    message("Start an RF source first");
    return;
  }
  const uint32_t half = runtime.span_hz / 2;
  queue_action(ActionKind::span_hz, half >= kMinSpanHz ? half : UINT32_MAX);
  char text[32];
  if (half >= kMinSpanHz) snprintf(text, sizeof(text), "SPAN %lu kHz", static_cast<unsigned long>(half / 1000));
  else strlcpy(text, "WIDEST SPAN", sizeof(text));
  message(text, 1000);
}

void handle_bar_tap(int x, int y) {
  g_hud_hide_ms = millis() + kHudTimeoutMs;
  if (layout::kBack.contains(x, y)) queue_action(ActionKind::close);
  else if (layout::kPrev.contains(x, y)) switch_view(-1);
  else if (layout::kNext.contains(x, y)) switch_view(1);
  else if (layout::kName.contains(x, y)) g_chooser = true;
  else if (layout::kFreeze.contains(x, y)) set_by_id("visual.freeze", !value("visual.freeze"), false);
  else if (layout::kControls.contains(x, y)) open_drawer();
  else if (layout::kLock.contains(x, y)) g_hud_locked = !g_hud_locked;
  else if (layout::kSpan.contains(x, y)) step_span();
}

void tune_offset(int64_t offset) {
  const Runtime runtime = runtime_copy();
  if (!runtime.source_available) return;
  const uint32_t hz = layout::tuned_hz(runtime.center_hz, offset);
  queue_action(ActionKind::tune_hz, hz);
  char text[32];
  snprintf(text, sizeof(text), "TUNE %.4f MHz", hz / 1e6);
  message(text, 1000);
}

void select_channel(int index) {
  g_selected_channel = static_cast<uint8_t>(index);
  const ChannelState& channel = g_channels[index];
  const auto show = [](const char* id, float v) {
    size_t i = 0;
    if (find_control(id, &i)) g_persist->values[i] = v;
  };
  show("channelizer.demod", channel.demod);
  show("channelizer.squelch_dbfs", channel.squelch);
  show("channelizer.selected_offset_hz", channel.offset_hz);
  show("channelizer.mute", channel.muted ? 1 : 0);
  if (value("channelizer.selected_action") == 2) {
    g_channel_solo = true;
    show("channelizer.solo", 1);
  }
  if (g_canvas && g_ui_frame->bins >= 2) {   // show the new selection at once, frozen or not
    draw_channelizer(*g_ui_frame);
    g_repaint_plot = true;
  }
}

void handle_canvas_tap(int x, int y, bool double_tap) {
  const View current = view();
  const Runtime runtime = runtime_copy();
  const int px = x - layout::kPlot.x, py = y - layout::kPlot.y;
  if (current == View::channelizer) {
    const int count = channel_count(), index = layout::channel_at(px, py, count);
    if (index < 0) return;
    if (double_tap) tune_offset(layout::tile_offset_hz(px, index, count, runtime.span_hz));
    else select_channel(index);
  } else if (double_tap ? current == View::waterfall || current == View::occupancy : current == View::spectrum) {
    tune_offset(layout::offset_hz(px, runtime.span_hz));
  } else if (double_tap && (current == View::spectrum3d || current == View::constellation || current == View::iqscope ||
                            current == View::polar)) {
    reset_view_defaults();
    message("VIEW RESET");
  }
}

void handle_editor_touch(int x, int y, bool pressed) {
  const bool edge = pressed && !g_editor_pressed;
  g_editor_pressed = pressed;
  if (!edge || g_editor_draw) return;
  const auto result = text_editor::handle_touch(x, y);
  if (result != text_editor::Result::accepted && result != text_editor::Result::cancelled) return;
  if (result == text_editor::Result::accepted) {
    Preset& preset = preset_at(g_selected_preset);
    if (preset.used) {
      strlcpy(preset.name, text_editor::value(), sizeof(preset.name));
      g_persist_due_ms = std::max<uint32_t>(1, millis() + 1);
      message("PRESET RENAMED");
    } else {
      save_preset(g_selected_preset, text_editor::value());
      message("PRESET SAVED");
    }
  }
  g_preset_naming = false;
  g_wait_release = g_repaint_all = true;
}

void finish_gesture(uint32_t now) {
  const Gesture g = g_gesture;
  g_gesture.down = false;
  const int x = g.last_x, y = g.last_y, dx = x - g.x, dy = y - g.y;
  const bool tap = std::abs(dx) < layout::kTapSlop && std::abs(dy) < layout::kTapSlop && !g.long_fired;
  const bool double_tap = tap && now - g_last_tap_ms <= kDoubleTapMs &&
                          std::abs(x - g_last_tap_x) < layout::kDoubleTapSlop &&
                          std::abs(y - g_last_tap_y) < layout::kDoubleTapSlop;
  if (tap) {
    g_last_tap_ms = now;
    g_last_tap_x = x;
    g_last_tap_y = y;
  }
  const bool on_top = g.y < layout::kTop.h, on_bottom = g.y >= layout::kBottom.y;
  if (g_drawer) {
    if (dy > layout::kSwipe || (tap && y < layout::kDrawer.y)) close_drawer();
    else if (tap) handle_drawer_tap(x, y);
  } else if (g_chooser) {
    if (!tap) return;
    g_chooser = false;   // a tap beside the list closes it
    g_hud_hide_ms = now + kHudTimeoutMs;
    for (int i = 0; i < layout::kViews; ++i)
      if (layout::chooser_cell(i).contains(x, y)) go_to_view(static_cast<View>(i));
  } else if (on_bottom && dy < -layout::kSwipeUp && std::abs(dy) > std::abs(dx)) {
    open_drawer();
  } else if (g_inspect) {
    if (tap && (on_top || on_bottom)) handle_bar_tap(x, y);
    else if (tap && layout::kPlot.contains(x, y)) {
      handle_canvas_tap(x, y, double_tap);
      g_hud_hide_ms = now + kHudTimeoutMs;
    }
  } else if (tap && on_top) {
    show_bar();
  } else if (tap && on_bottom) {
    open_drawer();
  } else if (dx < -layout::kSwipe) {
    switch_view(1);
  } else if (dx > layout::kSwipe) {
    switch_view(-1);
  } else if (tap) {
    switch_view(1);
  }
}

void free_page() {
  if (g_canvas) {
    g_canvas->deleteSprite();
    delete g_canvas;
    g_canvas = nullptr;
  }
  release(g_work);
}

bool allocate_page() {
  if (g_canvas && g_work) return true;
  free_page();
  g_work = psram<Work>(1);
  g_canvas = new M5Canvas(&M5.Display);
  g_canvas->setPsram(true);
  g_canvas->setColorDepth(16);
  if (g_work && g_canvas->createSprite(layout::kCanvas.w, layout::kCanvas.h)) return true;
  free_page();
  return false;
}

// Copies the newest frame and composes it when one is due. True when the canvas changed.
bool compose(uint32_t now) {
  if (!source_available() || value("visual.freeze") || now - g_last_draw_ms < frame_interval_ms(view())) return false;
  if (xSemaphoreTake(g_frame_mutex, pdMS_TO_TICKS(2)) != pdTRUE) return false;
  const bool fresh = g_frame->revision != g_drawn_revision;
  if (fresh) *g_ui_frame = *g_frame;
  xSemaphoreGive(g_frame_mutex);
  if (!fresh) return false;
  g_drawn_revision = g_ui_frame->revision;
  if (!draw_active_view(*g_ui_frame)) return false;
  g_last_draw_ms = now;
  ++g_presentation_frames;
  return true;
}

}  // namespace

bool initialize(NvsStore* store, AudioSink audio_sink) {
  if (store) g_store = store;
  if (audio_sink) g_audio_sink = audio_sink;
  size_t count = 0;
  controls(&count);
  if (count > kMaxControls || !controls_self_check()) return false;
  if (!g_initialized) {
    if (!g_persist) g_persist = psram<Persisted>(1);
    if (!g_frame) g_frame = psram<Frame>(1);
    if (!g_ui_frame) g_ui_frame = psram<Frame>(1);
    if (!g_observer_frame) g_observer_frame = psram<Frame>(1);
    if (!g_frame_mutex) g_frame_mutex = xSemaphoreCreateMutex();
    if (!g_history_mutex) g_history_mutex = xSemaphoreCreateMutex();
    if (!g_persist || !g_frame || !g_ui_frame || !g_observer_frame || !g_frame_mutex || !g_history_mutex) return false;
    set_persist_defaults();
    reset_channels();
    if (!rf_analysis::initialize() || !rf_analysis::self_check()) return false;
    g_initialized = true;
  }
  load_persisted();
  g_persist->last_view = std::min<uint8_t>(g_persist->last_view, static_cast<uint8_t>(View::count) - 1);
  g_view.store(g_persist->last_view);
  return true;
}

void set_runtime(const Runtime& runtime) {
  portENTER_CRITICAL(&g_runtime_mux);
  const Runtime previous = g_runtime;
  g_runtime = runtime;
  portEXIT_CRITICAL(&g_runtime_mux);
  if (!g_initialized || !active()) return;
  if (previous.center_hz != runtime.center_hz || previous.span_hz != runtime.span_hz ||
      previous.sample_rate_sps != runtime.sample_rate_sps || previous.audio_rate_sps != runtime.audio_rate_sps ||
      previous.filter_bandwidth_hz != runtime.filter_bandwidth_hz || previous.audio_demod != runtime.audio_demod)
    configure_analysis();
  if (previous.span_hz != runtime.span_hz && xSemaphoreTake(g_history_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    g_history_count = 0;   // rows of another width would put every signal in the wrong place
    xSemaphoreGive(g_history_mutex);
  }
  if (!runtime.source_available) return;
  g_had_source = true;
  // The Center and Span controls show, and step from, what the receiver is really doing.
  const auto follow = [](const char* id, uint32_t hz) {
    size_t index = 0;
    if (hz && find_control(id, &index)) g_persist->values[index] = static_cast<float>(hz);
  };
  follow("rf.center_hz", runtime.center_hz);
  follow("rf.span_hz", runtime.span_hz);
}

void offer_iq(const uint8_t* iq, size_t bytes) { rf_analysis::offer_iq(iq, bytes); }
void offer_audio(const int16_t* left, const int16_t* right, size_t frames, uint32_t sample_rate_sps) {
  rf_analysis::offer_audio(left, right, frames, sample_rate_sps);
}

// Opens without a source too, and says so; the 1280x720 version refuses here, but its caller checks first.
bool enter(uint8_t origin, uint8_t tab) {
  if (!g_initialized) return false;
  if (active()) return true;
  if (!allocate_page()) return false;
  g_origin_screen = origin;
  g_origin_tab = tab;
  g_inspect = g_hud_locked = g_drawer = g_chooser = g_preset_naming = g_editor_draw = false;
  g_gesture = {};
  g_wait_release = true;
  g_message_until_ms = 0;
  g_last_tap_ms = 0;
  const Runtime runtime = runtime_copy();
  g_had_source = runtime.source_available;
  g_effective_quality = clamp_quality(value("visual.quality"));
  g_channel_solo = false;
  set_by_id("channelizer.solo", 0, false);
  set_by_id("visual.freeze", 0, false);
  g_last_usb_overruns = runtime.usb_overruns;
  g_last_consumer_drops = runtime.consumer_drops;
  g_last_audio_drops = runtime.audio_drops;
  g_last_health_ms = g_stable_since_ms = g_last_report_ms = millis();
  g_active.store(true, std::memory_order_release);
  allocate_view_buffers(view());
  configure_analysis();
  rf_analysis::set_observer(analysis_observer);   // Digital Voice borrows the analyzer and clears this
  rf_analysis::set_enabled(true);
  restart_picture();
  g_repaint_all = true;
  service_ui(millis());
  return true;
}

void leave() {
  if (!active()) return;
  g_active.store(false, std::memory_order_release);
  rf_analysis::set_enabled(false);
  g_channel_solo = false;
  if (g_preset_naming) text_editor::close();
  g_preset_naming = false;
  if (xSemaphoreTake(g_history_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    free_view_buffers();
    xSemaphoreGive(g_history_mutex);
  }
  free_page();
  M5.Display.clearClipRect();
  M5.Display.clearScrollRect();
  write_persisted();
}

bool active() { return g_active.load(std::memory_order_acquire); }
void repaint() { g_repaint_all = true; }
uint8_t origin_screen() { return g_origin_screen; }
uint8_t origin_tab() { return g_origin_tab; }
View view() { return static_cast<View>(g_view.load(std::memory_order_acquire)); }

void service_ui(uint32_t now) {
  if (!active() || !g_canvas || !g_work) return;
  if (g_preset_naming) {   // the editor owns the screen below the title
    if (g_editor_draw) {
      g_editor_draw = false;
      M5.Display.clearClipRect();
      g_guards.top.invalidate();
      draw_top(false);
      text_editor::draw();
    }
    return;
  }
  service_health(now);
  if (g_persist_due_ms && static_cast<int32_t>(now - g_persist_due_ms) >= 0) write_persisted();
  if (g_inspect && !g_hud_locked && !g_drawer && !g_chooser && static_cast<int32_t>(now - g_hud_hide_ms) >= 0)
    g_inspect = false;
  if (now - g_last_report_ms >= 1000) {
    const float seconds = (now - g_last_report_ms) / 1000.0f;
    g_analysis_fps = g_analysis_frames.exchange(0) / seconds;
    g_presentation_fps = g_presentation_frames / seconds;
    g_presentation_frames = 0;
    g_last_report_ms = now;
  }
  const bool changed = compose(now);
  paint(now, changed || std::exchange(g_repaint_plot, false));
}

void handle_touch(int32_t x, int32_t y, bool pressed, uint8_t, int32_t, int32_t, uint32_t now) {
  if (!active()) return;
  if (g_wait_release) {
    g_wait_release = pressed;
    return;
  }
  if (g_preset_naming) {
    handle_editor_touch(x, y, pressed);
    return;
  }
  if (!pressed) {
    if (g_gesture.down) finish_gesture(now);
    return;
  }
  if (!g_gesture.down) {
    g_gesture = {true, false, x, y, x, y, now};
    return;
  }
  g_gesture.last_x = x;
  g_gesture.last_y = y;
  const bool still = std::abs(x - g_gesture.x) < layout::kTapSlop && std::abs(y - g_gesture.y) < layout::kTapSlop;
  if (g_gesture.long_fired || !still || g_drawer || g_chooser || now - g_gesture.started_ms < kLongPressMs) return;
  g_gesture.long_fired = true;   // hold: show the control bar and lock it, or unlock it
  g_hud_locked = !g_hud_locked;
  show_bar();
}

bool take_action(Action* action) {
  if (!action) return false;
  portENTER_CRITICAL(&g_action_mux);
  *action = g_action;
  g_action = {};
  portEXIT_CRITICAL(&g_action_mux);
  return action->kind != ActionKind::none;
}

bool channel_audio_active() { return active() && view() == View::channelizer && g_channel_solo; }

namespace {

void preset_command(const char* arguments, char* response, size_t size) {
  char verb[8]{}, slot_text[4]{}, name[21]{};
  const int fields = sscanf(arguments, "%7s %3s %20[^\n]", verb, slot_text, name);
  size_t slot = 0;
  if (fields < 2 || !preset_slot(slot_text, &slot)) {
    strlcpy(response, "RTL_VIS_ERROR preset_usage", size);
    return;
  }
  Preset& preset = preset_at(slot);
  if (strcasecmp(verb, "SAVE") == 0) {
    save_preset(slot, fields == 3 ? name : nullptr);
  } else if (strcasecmp(verb, "APPLY") == 0) {
    if (!preset.used) {
      strlcpy(response, "RTL_VIS_ERROR empty_preset", size);
      return;
    }
    apply_view_values(view(), preset);
  } else if (strcasecmp(verb, "RENAME") == 0) {
    if (!preset.used || fields != 3 || !name[0]) {
      strlcpy(response, "RTL_VIS_ERROR preset_name", size);
      return;
    }
    strlcpy(preset.name, name, sizeof(preset.name));
    g_persist_due_ms = std::max<uint32_t>(1, millis() + 1);
  } else if (strcasecmp(verb, "DELETE") == 0) {
    preset = {};
    g_persist_due_ms = std::max<uint32_t>(1, millis() + 1);
  } else {
    strlcpy(response, "RTL_VIS_ERROR preset_verb", size);
    return;
  }
  snprintf(response, size, "RTL_VIS_OK preset=%u", static_cast<unsigned>(slot + 1));
}

void set_command(const char* arguments, char* response, size_t size) {
  char id[48]{}, extra = 0;
  float next = 0;
  if (sscanf(arguments, "%47s %f %c", id, &next, &extra) != 2) {
    strlcpy(response, "RTL_VIS_ERROR usage", size);
    return;
  }
  size_t index = 0;
  const auto* c = find_control(id, &index);
  if (!c || c->kind == ControlKind::action) {
    strlcpy(response, "RTL_VIS_ERROR unknown_control", size);
  } else if (!available(*c)) {
    snprintf(response, size, "RTL_VIS_ERROR disabled reason=\"%s\"", c->disabled_reason);
  } else {
    set_value(index, next);
    snprintf(response, size, "RTL_VIS_OK id=%s value=%.3f", id, static_cast<double>(g_persist->values[index]));
  }
}

}  // namespace

bool process_command(const char* command, char* response, size_t size) {
  if (!command || !response || size == 0 || strncmp(command, "RTL_VIS ", 8) != 0 || !g_persist) return false;
  const char* verb = command + 8;
  const auto is = [&](const char* text) { return strcmp(verb, text) == 0; };
  strlcpy(response, "RTL_VIS_OK", size);
  if (is("STATUS")) {
    snprintf(response, size,
             "RTL_VIS_STATUS active=%d view=%s source=%d frozen=%d hud=%d drawer=%d "
             "presentation_fps=%.1f analysis_fps=%.1f dropped=%lu quality=%u",
             active() ? 1 : 0, view_slug(view()), source_available() ? 1 : 0, value("visual.freeze") ? 1 : 0,
             g_inspect ? 1 : 0, g_drawer ? 1 : 0, static_cast<double>(g_presentation_fps),
             static_cast<double>(g_analysis_fps), static_cast<unsigned long>(g_ui_frame ? g_ui_frame->input_drops : 0),
             static_cast<unsigned>(g_effective_quality.load()));
  } else if (is("NEXT")) {
    switch_view(1);
  } else if (is("PREV")) {
    switch_view(-1);
  } else if (is("CLOSE")) {
    queue_action(ActionKind::close);
  } else if (is("FREEZE ON") || is("FREEZE OFF")) {
    set_by_id("visual.freeze", is("FREEZE ON"), false);
  } else if (is("OPEN") || strncmp(verb, "OPEN ", 5) == 0) {
    View requested{};
    if (verb[4] == ' ') {
      if (!parse_view(verb + 5, &requested)) {
        strlcpy(response, "RTL_VIS_ERROR unknown_view", size);
        return true;
      }
      go_to_view(requested);
    }
    strlcpy(response, "RTL_VIS_OPEN_REQUEST", size);
  } else if (strncmp(verb, "GET ", 4) == 0) {
    size_t index = 0;
    const auto* c = find_control(verb + 4, &index);
    char current[48];
    if (!c) {
      strlcpy(response, "RTL_VIS_ERROR unknown_control", size);
    } else {
      format_value(*c, g_persist->values[index], current, sizeof(current));
      snprintf(response, size, "RTL_VIS_CONTROL id=%s value=%s enabled=%d", c->id, current, available(*c) ? 1 : 0);
    }
  } else if (strncmp(verb, "SET ", 4) == 0) {
    set_command(verb + 4, response, size);
  } else if (strncmp(verb, "ACTION ", 7) == 0) {
    const auto* c = find_control(verb + 7);
    if (!c || c->kind != ControlKind::action) strlcpy(response, "RTL_VIS_ERROR unknown_action", size);
    else run_action(*c);
  } else if (is("PRESET LIST")) {
    const auto name = [](size_t i) { return preset_at(i).used ? preset_at(i).name : ""; };
    snprintf(response, size, "RTL_VIS_PRESETS view=%s 1=\"%s\" 2=\"%s\" 3=\"%s\" 4=\"%s\"", view_slug(view()), name(0),
             name(1), name(2), name(3));
  } else if (strncmp(verb, "PRESET ", 7) == 0) {
    preset_command(verb + 7, response, size);
  } else if (is("SELF_CHECK")) {
    snprintf(response, size, "RTL_VIS_SELF_CHECK pass=%d", self_check() ? 1 : 0);
  } else {
    return false;
  }
  return true;
}

bool self_check() {   // runs at boot: it must not draw. The geometry is checked by the host test
  if (!controls_self_check() || !rf_analysis::self_check() || sizeof(Persisted) > 12 * 1024) return false;
  if (!g_preset_naming && !text_editor::active() && !text_editor::self_check()) return false;
  size_t slot = 99;
  if (!preset_slot("1", &slot) || slot != 0 || preset_slot("5", &slot) || choice_count("A|B|C") != 3) return false;
  if (density_decay_scale(3000, 3.0f) != 128 || density_linear_decay(3000, 3.0f) != 128 ||
      density_accumulate(20, 80, 0) != 80 || density_accumulate(20, 80, 1) != 30 || density_accumulate(20, 80, 2) != 32 ||
      density_accumulate(250, 80, 2) != 255 || density_display_intensity(24, 1.0f) != 240 ||
      density_display_intensity(24, 0.25f) != 60)
    return false;
  const int middle = waterfall_intensity(-60, -100, -20, 1);
  if (waterfall_rate(0) != 30 || waterfall_rate(1) != 5 || waterfall_rate(7) != 60 ||
      waterfall_intensity(-100, -100, -20, 1) != 0 || waterfall_intensity(-20, -100, -20, 1) != 255 || middle < 126 ||
      middle > 128)
    return false;
  const ControlDescriptor* shown[kMaxShown]{};
  const auto shows = [&](View v, ControlGroup group, bool custom, const char* id) {
    const size_t count = visible_controls_for(v, group, custom, shown, kMaxShown);
    return std::any_of(shown, shown + count, [&](const ControlDescriptor* c) { return strcmp(c->id, id) == 0; });
  };
  for (size_t i = 0; i < static_cast<size_t>(View::count); ++i)
    if (visible_controls_for(static_cast<View>(i), ControlGroup::quick, false, shown, kMaxShown) != 5) return false;
  return shows(View::waterfall, ControlGroup::quick, false, "display.floor_dbfs") &&
         !shows(View::waterfall, ControlGroup::quick, false, "waterfall.floor_dbfs") &&
         !shows(View::waterfall, ControlGroup::quick, false, "fft.size") &&
         shows(View::waterfall, ControlGroup::quick, true, "waterfall.floor_dbfs") &&
         !shows(View::waterfall, ControlGroup::quick, true, "display.floor_dbfs") &&
         shows(View::spectrum, ControlGroup::advanced, false, "fft.clear_peak") &&
         shows(View::spectrum, ControlGroup::advanced, false, "visual.reset") &&
         strcmp(view_name(View::spectrum3d), "3D SPECTRUM HISTORY") == 0;
}

}  // namespace orcsdr::visualizer
