#pragma once
// Drawing helpers of the 480x480 MAPS screen, shared by its own view and the wizard pages setup_ui draws inside it.
// Colours match the Tab5 screen. `target` is the display, or the off-screen map.
#include "compact_ui.hpp"
#include "map_screen_compact_layout.hpp"

#include <cstring>

namespace orcsdr::map_screen::paint {

using cui::Rect;
constexpr uint16_t kBg = 0x0841, kPanel = 0x1082, kInk = 0xc618, kAccent = 0x04ff, kGreen = 0x6fe8;
constexpr uint16_t kPressed = 0x1264;
constexpr int kSmallLine = 15;

// Raised whenever MAPS clears the whole panel, so setup_ui knows that its widgets are gone too.
inline uint32_t g_panel_epoch = 0;

inline void style(lgfx::LovyanGFX& target, uint16_t color, const cui::Font* font, textdatum_t datum) {
  target.setFont(font);
  target.setTextSize(1);
  target.setTextDatum(datum);
  target.setTextColor(color);
}

// Word-wraps `value` left-aligned inside `r`; text that does not fit ends in "..". Returns the y below the last line.
// With draw=false it only measures.
inline int flow(lgfx::LovyanGFX& target, const char* value, const Rect& r, uint16_t color,
                const cui::Font* font = cui::kSmall, int line_h = kSmallLine, bool draw = true) {
  style(target, color, font, top_left);
  const char* p = value ? value : "";
  int y = r.y;
  while (*p == ' ') ++p;
  while (*p && y + line_h <= r.y + r.h) {
    char line[100];
    size_t fit = 0, last_space = 0;
    while (p[fit] && fit < sizeof(line) - 3) {
      line[fit] = p[fit];
      line[fit + 1] = '\0';
      if (target.textWidth(line) > r.w) break;
      if (p[fit] == ' ') last_space = fit;
      ++fit;
    }
    size_t take = p[fit] && last_space ? last_space : fit;
    while (take > 1 && (static_cast<uint8_t>(p[take]) & 0xC0) == 0x80) --take;   // whole UTF-8 characters
    if (take == 0) take = 1;
    const char* next = p + take;
    while (*next == ' ') ++next;
    memcpy(line, p, take);
    line[take] = '\0';
    if (*next && y + 2 * line_h > r.y + r.h) {
      while (take && target.textWidth(line) + target.textWidth("..") > r.w) line[--take] = '\0';
      strlcat(line, "..", sizeof(line));
    }
    if (draw) target.drawString(line, r.x, y);
    p = next;
    y += line_h;
  }
  target.setFont(nullptr);
  return y;
}

// A label of one or two lines ('\n'), centred, with an optional small wrapped note under it.
inline void button(lgfx::LovyanGFX& target, const Rect& r, const char* label, uint16_t color = kAccent,
                   bool pressed = false, const cui::Font* font = cui::kSmall) {
  const uint16_t fill = pressed ? kPressed : kPanel;
  target.fillRoundRect(r.x, r.y, r.w, r.h, 6, fill);
  target.drawRoundRect(r.x, r.y, r.w, r.h, 6, color);
  style(target, color, font, middle_center);
  char line[64];
  strlcpy(line, label, sizeof(line));
  char* second = strchr(line, '\n');
  if (second) *second++ = '\0';
  const int half = font == cui::kSmall ? 8 : 11;
  for (char* part : {line, second}) {
    if (!part) continue;
    if (target.textWidth(part) > r.w - 6) {   // a long name: smaller first, then cut
      target.setFont(cui::kSmall);
      if (target.textWidth(part) > r.w - 6) {
        size_t n = strlen(part);
        n = n > 2 ? n - 2 : 0;   // room for the dots
        while (n && target.textWidth(part) + target.textWidth("..") > r.w - 6) {
          do part[--n] = '\0'; while (n && (static_cast<uint8_t>(part[n - 1]) & 0xC0) == 0x80);
        }
        strlcat(part, "..", sizeof(line) - static_cast<size_t>(part - line));
      }
    }
    target.drawString(part, r.cx(), second ? r.cy() + (part == line ? -half : half) : r.cy());
    target.setFont(font);
  }
  target.setFont(nullptr);
}

}  // namespace orcsdr::map_screen::paint
