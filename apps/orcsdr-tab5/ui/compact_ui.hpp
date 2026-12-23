#pragma once
// Shared drawing kit for the CoreP4X 480x480 dashboards: the same colours and widgets the 1280x720 screens use,
// sized for this panel. Geometry (compact_ui_layout.hpp) is pure and host-tested.
#include "compact_ui_layout.hpp"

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

// The gain row every receiver screen has: a SMART/MANUAL button and a slider.
struct GainView {
  bool automatic = true;
  bool selecting = false;
  int tenth_db = 0;
  float clipping_percent = 0.0f;
};
void gain_row(const GainLayout& layout, const GainView& gain, uint16_t background);

}  // namespace orcsdr::cui
