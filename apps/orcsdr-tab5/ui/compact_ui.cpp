#include "compact_ui.hpp"

#include "scope_canvas.hpp"
#include "spectrum_resample.hpp"

#include <esp_attr.h>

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
  const bool alert = color == TFT_RED;   // red text on the green fill is unreadable
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, !selected ? kPanel : alert ? 0x6000 : 0x1264);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, color);
  text(title, r.cx(), r.cy(), selected && !alert ? color : TFT_WHITE, font);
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

void dashboard_header(const char* title, const audio_header::Control& control, uint8_t volume, bool sound_enabled,
                      int32_t battery_percent) {
  clear({0, 0, 480, kHeaderH});
  audio_header::draw_brand(title);
  audio_header::draw(control, volume, sound_enabled, battery_percent);
  audio_header::draw_home_button();
  audio_header::draw_mute_button(sound_enabled);
  audio_header::draw_settings_button();
}

void dashboard_header_update(int32_t old_battery, int32_t battery, bool old_sound, bool sound) {
  if (old_battery != battery) audio_header::draw_battery(battery);
  if (old_sound != sound) audio_header::draw_mute_button(sound);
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

void slider(const Rect& t, float fraction, uint16_t color) {
  const int knob = static_cast<int>(std::clamp(fraction, 0.0f, 1.0f) * t.w);
  M5.Display.fillRoundRect(t.x, t.y, t.w, t.h, t.h / 2, kGrid);
  M5.Display.fillRoundRect(t.x, t.y, std::max(t.h, knob), t.h, t.h / 2, color);
  M5.Display.fillCircle(t.x + knob, t.y + t.h / 2, 9, color);
}

void dialog(const Rect& r, const char* title, const char* detail, uint16_t color) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 12, kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 12, color);
  M5.Display.drawRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 11, color);
  text(title, r.cx(), r.y + 30, TFT_WHITE, kTitle);
  text_wrapped(detail, r.cx(), r.y + 66, r.w - 24, 24, 2, kYellow, kBody);
}

namespace {
constexpr int kMaxPlotW = kWidth;
constexpr float kPeakFallDb = 0.25f;        // per 50 ms frame: about 5 dB a second
constexpr float kPeakEmptyDb = -200.0f;
EXT_RAM_BSS_ATTR uint16_t g_row[kMaxPlotW];
EXT_RAM_BSS_ATTR float g_peak_db[kMaxPlotW];
scope::Trace g_trace;
scope::FrameStats g_stats;
uint32_t g_scope_hz = 0, g_scope_span = 0, g_scope_ms = 0;
}  // namespace

void scope_static(const ScopeView& v) {
  M5.Display.drawRect(v.plot.x, v.plot.y, v.plot.w, v.plot.h, kGrid);
  M5.Display.drawRect(v.waterfall.x, v.waterfall.y, v.waterfall.w, v.waterfall.h, kCyan);
  M5.Display.setScrollRect(v.waterfall.x + 1, v.waterfall.y + 1, v.waterfall.w - 2, v.waterfall.h - 2, kBg);
}

void scope_frame(const ScopeView& v, const float* levels, size_t first_bin, size_t visible_bins, float floor) {
  if (levels == nullptr || visible_bins < 2 || v.plot.w > kMaxPlotW) return;
  const uint32_t started_ms = millis();
  const int pw = v.plot.w, w = pw - 2, h = v.plot.h - 2;
  M5Canvas* canvas = g_trace.begin(w, h, kBg);
  if (canvas == nullptr) return;   // no memory: leave the frame rather than scroll under a stale trace
  for (int i = 1; i < 4; ++i) {
    canvas->drawFastVLine(i * pw / 4 - 1, 0, h, kGrid);
    canvas->drawFastHLine(0, i * v.plot.h / 4 - 1, w, kGrid);
  }
  // Held peaks only fall while a scope draws, and a new frequency or span moves every bin: start over then.
  const uint32_t since = started_ms - g_scope_ms;
  if (g_scope_ms == 0 || since > 1000u || g_scope_hz != v.frequency_hz || g_scope_span != v.span_hz)
    std::fill(std::begin(g_peak_db), std::end(g_peak_db), kPeakEmptyDb);
  const float fall = kPeakFallDb * std::min<uint32_t>(since, 200) / 50.0f;
  g_scope_hz = v.frequency_hz;
  g_scope_span = v.span_hz;
  g_scope_ms = started_ms;
  int px = 0, py = h - 1;
  float sum = 0.0f;
  for (int i = 0; i < pw; ++i) sum += spectrum::peak_for_pixel(levels, first_bin, visible_bins, i, pw);
  const float wf_floor = waterfall_style::compact_floor(sum / pw, floor);
  for (int i = 0; i < pw; ++i) {
    const float level = spectrum::peak_for_pixel(levels, first_bin, visible_bins, i, pw);
    const float normalized = std::clamp((level - floor) / 48.0f, 0.0f, 1.0f);
    const int x = i - 1, y = h - 1 - static_cast<int>(normalized * (h - 2));
    g_peak_db[i] = std::max(level, g_peak_db[i] - fall);
    if (x >= 0 && x < w) {
      if (v.peak_hold) {
        const float held = std::clamp((g_peak_db[i] - floor) / 48.0f, 0.0f, 1.0f);
        canvas->drawPixel(x, h - 1 - static_cast<int>(held * (h - 2)), kOrange);
      }
      canvas->drawLine(px, py, x, y, kGreen);
    }
    px = x;
    py = y;
    g_row[i] = waterfall_style::color565(
        v.screen, std::clamp((level - wf_floor) / waterfall_style::kCompactRangeDb, 0.0f, 1.0f));
  }
  const int64_t span = v.span_hz ? v.span_hz : 1;
  const auto edge = [&](int32_t hz) {
    int offset = static_cast<int>(static_cast<int64_t>(hz) * pw / span);
    if (hz != 0 && std::abs(offset) < 3) offset = hz > 0 ? 3 : -3;
    return std::clamp(pw / 2 - 1 + offset, 0, w - 1);
  };
  if (v.filter_low_hz != 0) canvas->drawFastVLine(edge(v.filter_low_hz), 0, h, kYellow);
  if (v.filter_high_hz != 0) canvas->drawFastVLine(edge(v.filter_high_hz), 0, h, kYellow);
  canvas->drawFastVLine(edge(0), 0, h, kCyan);
  scope::draw_style_chips(canvas, w, v.screen);
  canvas->pushSprite(v.plot.x + 1, v.plot.y + 1);
  scope::scroll_waterfall(v.waterfall.x + 1, v.waterfall.y + v.waterfall.h - 2, v.waterfall.w - 2, g_row + 1,
                          waterfall_style::rows_due(v.screen, millis()));
  g_stats.frame_done(started_ms);
}

bool scope_chip_tap(const ScopeView& v, int x, int y) {
  return scope::style_chip_tap(x, y, v.plot.x + 1, v.plot.y + 1, v.plot.w - 2, v.screen);
}

uint32_t scope_tap_hz(const ScopeView& v, int x, int y, uint32_t min_hz, uint32_t max_hz) {
  if (!v.plot.contains(x, y) && !v.waterfall.contains(x, y)) return 0;
  const int64_t hz = static_cast<int64_t>(v.frequency_hz) +
                     static_cast<int64_t>(x - v.plot.cx()) * v.span_hz / v.plot.w;
  return static_cast<uint32_t>(std::clamp<int64_t>(hz, min_hz, max_hz));
}

uint32_t scope_fps() { return g_stats.fps(); }
uint32_t scope_draw_ms() { return g_stats.draw_ms(); }

}  // namespace orcsdr::cui
