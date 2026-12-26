#pragma once
// A 480x480 software display for tests/settings_compact_ui_tests.cpp: enough of M5GFX to run the compact drawing kit on
// a PC with the device's own fonts (managed_components). It counts clears and can write what it shows to a PPM file.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define PROGMEM
enum textdatum_t { top_left, middle_left, middle_center, middle_right };
constexpr uint16_t
  TFT_BLACK = 0x0000, TFT_WHITE = 0xFFFF, TFT_NAVY = 0x000F, TFT_LIGHTGREY = 0xD69A, TFT_DARKGREY = 0x7BEF,
  TFT_MAROON = 0x7800, TFT_DARKCYAN = 0x03EF, TFT_DARKGREEN = 0x03E0, TFT_ORANGE = 0xFDA0, TFT_YELLOW = 0xFFE0,
  TFT_RED = 0xF800, TFT_GREEN = 0x07E0;
inline size_t strlcpy(char* out, const char* in, size_t capacity) {
  const size_t size = std::strlen(in);
  if (capacity) {
    const size_t copied = std::min(size, capacity - 1);
    std::memcpy(out, in, copied);
    out[copied] = 0;
  }
  return size;
}
inline size_t strlcat(char* out, const char* in, size_t capacity) {
  const size_t used = std::strlen(out);
  return used + strlcpy(out + used, in, capacity - used);
}
inline uint32_t test_millis = 1000;
inline uint32_t millis() { return test_millis; }

namespace lgfx {
struct rgb565_t { uint16_t raw; };
struct GFXglyph { uint32_t bitmapOffset; uint8_t width, height, xAdvance; int8_t xOffset, yOffset; };
struct GFXfont { uint8_t* bitmap; GFXglyph* glyph; uint16_t first, last; uint8_t yAdvance; };
}  // namespace lgfx
namespace fonts {
using lgfx::GFXfont;
using lgfx::GFXglyph;
#include "DejaVu12.h"
#include "DejaVu18.h"
#include "DejaVu24.h"
#include "DejaVu40.h"
#include "DejaVu56.h"
inline const GFXfont& Font2 = DejaVu12;
}  // namespace fonts

struct Display {
  std::vector<uint16_t> pixels = std::vector<uint16_t>(480 * 480);
  int region_clears = 0, page_clears = 0;   // a page clear covers most of the panel
  int outside = 0;                          // pixels drawn off the panel
  std::vector<std::string> strings;         // text drawn since the test last cleared the list
  const lgfx::GFXfont* font = nullptr;
  uint16_t ink = TFT_WHITE;
  textdatum_t datum = top_left;

  void drawPixel(int x, int y, uint16_t c) {
    if (x < 0 || y < 0 || x >= 480 || y >= 480) ++outside;
    else pixels[y * 480 + x] = c;
  }
  void block(int x, int y, int w, int h, uint16_t c) {
    for (int j = 0; j < h; ++j)
      for (int i = 0; i < w; ++i) drawPixel(x + i, y + j, c);
  }
  void fillRect(int x, int y, int w, int h, uint16_t c) {
    ++region_clears;
    if (w * h > 480 * 300) ++page_clears;
    block(x, y, w, h, c);
  }
  void drawFastHLine(int x, int y, int w, uint16_t c) { block(x, y, w, 1, c); }
  void drawFastVLine(int x, int y, int h, uint16_t c) { block(x, y, 1, h, c); }
  void drawRect(int x, int y, int w, int h, uint16_t c) {
    block(x, y, w, 1, c); block(x, y + h - 1, w, 1, c); block(x, y, 1, h, c); block(x + w - 1, y, 1, h, c);
  }
  void drawRoundRect(int x, int y, int w, int h, int, uint16_t c) { drawRect(x, y, w, h, c); }
  void fillRoundRect(int x, int y, int w, int h, int, uint16_t c) { block(x, y, w, h, c); }
  void fillCircle(int x, int y, int r, uint16_t c) { block(x - r, y - r, 2 * r, 2 * r, c); }
  void setFont(const lgfx::GFXfont* f) { font = f; }
  void setTextSize(int) {}
  void setTextDatum(textdatum_t d) { datum = d; }
  void setTextColor(uint16_t c, uint16_t = 0) { ink = c; }
  int textWidth(const char* s) const {
    int w = 0;
    for (; font && *s; ++s) if (const auto* g = glyph(*s)) w += g->xAdvance;
    return w;
  }
  const lgfx::GFXglyph* glyph(char ch) const {
    const uint8_t c = static_cast<uint8_t>(ch);
    return c >= font->first && c <= font->last ? &font->glyph[c - font->first] : nullptr;
  }
  void drawString(const char* s, int x, int y) {
    strings.emplace_back(s);
    if (!font) return;
    const int w = textWidth(s), cap = -font->glyph['H' - font->first].yOffset;
    if (datum == middle_center) x -= w / 2;
    if (datum == middle_right) x -= w;
    const int base = datum == top_left ? y + cap : y + cap / 2;
    for (; *s; ++s) {
      const auto* g = glyph(*s);
      if (!g) continue;
      const uint8_t* bits = font->bitmap + g->bitmapOffset;
      for (int i = 0; i < g->width * g->height; ++i)
        if (bits[i / 8] & (0x80 >> (i % 8))) drawPixel(x + g->xOffset + i % g->width, base + g->yOffset + 1 + i / g->width, ink);
      x += g->xAdvance;
    }
  }
  // Used by the live scope only, which Settings never draws.
  template <class... T> void drawLine(T...) {}
  template <class... T> void setScrollRect(T...) {}
  template <class... T> void clearScrollRect(T...) {}
  template <class... T> void scroll(T...) {}
  template <class... T> void pushImage(T...) {}
  void startWrite() {}
  void endWrite() {}

  void save(const std::string& path) const {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fprintf(f, "P6 480 480 255\n");
    for (uint16_t p : pixels) {
      const uint8_t rgb[] = {static_cast<uint8_t>((p >> 11) << 3), static_cast<uint8_t>(((p >> 5) & 63) << 2), static_cast<uint8_t>((p & 31) << 3)};
      std::fwrite(rgb, 1, 3, f);
    }
    std::fclose(f);
  }
};
struct M5Canvas : Display {
  explicit M5Canvas(Display*) {}
  void setPsram(bool) {}
  void setColorDepth(int) {}
  bool createSprite(int, int) { return false; }
  void fillSprite(uint16_t) {}
  void pushSprite(int, int) {}
};
struct FakeM5 { ::Display Display; };
inline FakeM5 M5;
