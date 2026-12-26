#pragma once
// Shared drawing kit for the CoreP4X 480x480 dashboards: the same colours and widgets the 1280x720 screens use,
// sized for this panel. Geometry (compact_ui_layout.hpp) is pure and host-tested.
#include "compact_ui_layout.hpp"
#include "dashboard_audio_control.hpp"
#include "waterfall_style.hpp"

#include <M5Unified.h>

namespace orcsdr::cui {

constexpr uint16_t kBg = TFT_BLACK;
constexpr uint16_t kPanel = 0x0841;
constexpr uint16_t kCyan = 0x2e7f;
constexpr uint16_t kGreen = 0x6fe8;
constexpr uint16_t kYellow = 0xff24;
constexpr uint16_t kMuted = 0x8c71;
constexpr uint16_t kGrid = 0x2945;
constexpr uint16_t kOrange = 0xfd20;

using Font = lgfx::GFXfont;
extern const Font* const kSmall;    // 12 px
extern const Font* const kBody;     // 18 px
extern const Font* const kTitle;    // 24 px
extern const Font* const kLarge;    // 40 px
extern const Font* const kHuge;     // 56 px

void text(const char* value, int x, int y, uint16_t color = TFT_WHITE, const Font* font = kBody,
          textdatum_t datum = middle_center);
// As text(), but cut at `width` (with "..") so a long value never reaches its neighbour.
void text_fit(const char* value, int x, int y, int width, uint16_t color = TFT_WHITE, const Font* font = kBody,
              textdatum_t datum = middle_left);
// Word-wraps into at most max_lines lines centred on cx; the last line ends in ".." when text is left over.
void text_wrapped(const char* value, int cx, int first_y, int width, int line_h, int max_lines, uint16_t color,
                  const Font* font);
void clear(const Rect& r, uint16_t color = kBg);
void card(const Rect& r);
void button(const Rect& r, const char* title, uint16_t color = kCyan, bool selected = false, const Font* font = kBody);
void pill(const Rect& r, const char* title, bool on, uint16_t color);
void meter(const Rect& r, float value, float floor, float top, int segments);
void tabs(const char* const* names, int count, int selected);

// The shared header: badge, title, battery, Home, speaker, Settings. update() repaints only what changed.
void dashboard_header(const char* title, const audio_header::Control& control, uint8_t volume, bool sound_enabled,
                      int32_t battery_percent);
void dashboard_header_update(int32_t old_battery, int32_t battery, bool old_sound, bool sound);

// The gain row every receiver screen has: a SMART/MANUAL button and a slider.
struct GainView {
  bool automatic = true;
  bool selecting = false;
  int tenth_db = 0;
  float clipping_percent = 0.0f;
};
void gain_row(const GainLayout& layout, const GainView& gain, uint16_t background);

// A track with a filled part and a knob; `fraction` is 0..1.
void slider(const Rect& track, float fraction, uint16_t color);
// A dialog box over the content area: border, title and one line of detail. The caller adds the buttons.
void dialog(const Rect& r, const char* title, const char* detail, uint16_t color);

// Live spectrum and waterfall. One set of buffers: only one dashboard shows a scope at a time.
struct ScopeView {
  Rect plot, waterfall;
  waterfall_style::Screen screen = waterfall_style::Screen::fm;
  uint32_t frequency_hz = 0, span_hz = 1;
  int32_t filter_low_hz = 0, filter_high_hz = 0;   // passband edges relative to the tuned frequency
  bool peak_hold = false;
};
void scope_static(const ScopeView& view);          // frames, and the waterfall's scroll area
void scope_frame(const ScopeView& view, const float* levels, size_t first_bin, size_t visible_bins, float floor);
bool scope_chip_tap(const ScopeView& view, int x, int y);
// Frequency under a tap on the plot or waterfall, clamped to the band; 0 when the tap is elsewhere.
uint32_t scope_tap_hz(const ScopeView& view, int x, int y, uint32_t min_hz, uint32_t max_hz);
uint32_t scope_fps();
uint32_t scope_draw_ms();

}  // namespace orcsdr::cui
