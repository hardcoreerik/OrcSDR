#include "compact_ui.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace orcsdr::cui {

const Font* const kSmall = &fonts::DejaVu12;
const Font* const kBody = &fonts::DejaVu18;
const Font* const kTitle = &fonts::DejaVu24;
const Font* const kLarge = &fonts::DejaVu40;
const Font* const kHuge = &fonts::DejaVu56;

namespace {
void style(uint16_t color, const Font* font, textdatum_t datum) {
  M5.Display.setFont(font);
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(datum);
  M5.Display.setTextColor(color);
}
// Shortens `line` in place until it and ".." fit in `width` with the current font.
void ellipsize(char* line, size_t size, int width) {
  while (line[0] && M5.Display.textWidth(line) + M5.Display.textWidth("..") > width) {
    size_t n = strlen(line);
    do line[--n] = '\0'; while (n && (static_cast<uint8_t>(line[n - 1]) & 0xC0) == 0x80);   // whole UTF-8 characters
  }
  strlcat(line, "..", size);
}
}  // namespace

void text(const char* value, int x, int y, uint16_t color, const Font* font, textdatum_t datum) {
  style(color, font, datum);
  M5.Display.drawString(value ? value : "", x, y);
  M5.Display.setFont(nullptr);
}

void text_fit(const char* value, int x, int y, int width, uint16_t color, const Font* font, textdatum_t datum) {
  style(color, font, datum);
  char line[128];
  strlcpy(line, value ? value : "", sizeof(line));
  if (M5.Display.textWidth(line) > width) ellipsize(line, sizeof(line), width);
  M5.Display.drawString(line, x, y);
  M5.Display.setFont(nullptr);
}

void text_wrapped(const char* value, int cx, int first_y, int width, int line_h, int max_lines, uint16_t color,
                  const Font* font) {
  char buf[160];
  strlcpy(buf, value ? value : "", sizeof(buf));
  size_t len = strlen(buf);
  while (len && buf[len - 1] == ' ') buf[--len] = '\0';   // RDS pads with spaces
  style(color, font, middle_center);
  const char* p = buf;
  for (int n = 0; *p && n < max_lines; ++n) {
    while (*p == ' ') ++p;
    char line[164];
    size_t fit = 0, last_space = 0;
    while (p[fit]) {
      memcpy(line, p, fit + 1);
      line[fit + 1] = '\0';
      if (M5.Display.textWidth(line) > width) break;
      if (p[fit] == ' ') last_space = fit;
      ++fit;
    }
    size_t take = p[fit] && last_space ? last_space : std::max<size_t>(fit, 1);
    memcpy(line, p, take);
    line[take] = '\0';
    if (n + 1 == max_lines && p[take]) ellipsize(line, sizeof(line), width);
    M5.Display.drawString(line, cx, first_y + n * line_h);
    p += take;
  }
  M5.Display.setFont(nullptr);
}

void clear(const Rect& r, uint16_t color) { M5.Display.fillRect(r.x, r.y, r.w, r.h, color); }

void card(const Rect& r) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 10, kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 10, kCyan);
}

void button(const Rect& r, const char* title, uint16_t color, bool selected, const Font* font) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, selected ? 0x1264 : kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, color);
  text(title, r.cx(), r.cy(), selected ? color : TFT_WHITE, font);
}

void pill(const Rect& r, const char* title, bool on, uint16_t color) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 6, on ? color : kGrid);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 6, on ? color : kMuted);
  text(title, r.cx(), r.cy(), on ? TFT_BLACK : kMuted, kSmall);
}

void meter(const Rect& r, float value, float floor, float top, int segments) {
  constexpr int gap = 2;
  const int lit = static_cast<int>(std::clamp((value - floor) / (top - floor), 0.0f, 1.0f) * segments);
  const int w = (r.w - (segments - 1) * gap) / segments;
  for (int i = 0; i < segments; ++i)
    M5.Display.fillRect(r.x + i * (w + gap), r.y, w, r.h, i >= lit ? kGrid : i >= segments - 4 ? kYellow : kGreen);
}

void tabs(const char* const* names, int count, int selected) {
  for (int i = 0; i < count; ++i) {
    const Rect r = tab(i, count);
    const bool on = i == selected;
    M5.Display.fillRect(r.x, r.y, r.w, r.h, on ? 0x0a43 : kPanel);
    M5.Display.drawRect(r.x, r.y, r.w, r.h, on ? kCyan : kGrid);
    if (on) M5.Display.fillRect(r.x + 1, r.y, r.w - 2, 4, kCyan);
    text(names[i], r.cx(), r.cy(), on ? kCyan : TFT_WHITE, kSmall);
  }
}

void gain_row(const GainLayout& l, const GainView& g, uint16_t background) {
  const bool clipping = g.clipping_percent > 0.1f;
  char value[24];
  if (clipping) snprintf(value, sizeof(value), "CLIP %.2f%%", static_cast<double>(g.clipping_percent));
  else if (g.selecting) strlcpy(value, "SELECTING", sizeof(value));
  else snprintf(value, sizeof(value), "%.1f dB", g.tenth_db / 10.0);
  button(l.mode, g.automatic ? "SMART" : "MANUAL", g.automatic ? kGreen : kOrange, true, kSmall);
  clear({l.slider.x - 10, l.mode.y, l.slider.w + 20, l.mode.h}, background);
  text("GAIN", l.slider.x, l.mode.y + 9, kCyan, kSmall, middle_left);
  text(value, l.slider.x + l.slider.w, l.mode.y + 9, clipping ? TFT_RED : g.automatic ? kGreen : TFT_WHITE, kSmall,
       middle_right);
  M5.Display.fillRoundRect(l.slider.x, l.slider.y, l.slider.w, l.slider.h, l.slider.h / 2, kGrid);
  const int knob = l.slider.x + std::clamp(g.tenth_db, 0, 496) * l.slider.w / 496;
  if (!g.automatic)
    M5.Display.fillRoundRect(l.slider.x, l.slider.y, std::max(l.slider.h, knob - l.slider.x), l.slider.h,
                             l.slider.h / 2, kGreen);
  M5.Display.fillCircle(knob, l.slider.y + l.slider.h / 2, 9, g.automatic ? kMuted : kGreen);
}

}  // namespace orcsdr::cui
