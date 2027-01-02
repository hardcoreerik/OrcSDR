#pragma once
// TEST ONLY: counts full-screen clears and remembers the text and areas drawn on the display. Not a renderer.
#include <algorithm>
#include <cstdint>
#include <string>
#include <strings.h>
#include <vector>

enum textdatum_t { middle_left, middle_center, middle_right };
namespace lgfx {
struct IFont {};
struct rgb565_t { uint16_t v; };
}
namespace fonts { inline lgfx::IFont DejaVu9, DejaVu12, DejaVu18, DejaVu24, DejaVu40, DejaVu56; }

namespace host {
struct Area { int x, y, w, h; };
inline int full_clears = 0, calls = 0;
inline std::vector<std::string> texts;
inline std::vector<Area> fills;   // rectangles filled on the display (not on off-screen pictures)
inline uint32_t now_ms = 10000;
inline void reset() { full_clears = calls = 0; texts.clear(); fills.clear(); }
inline bool drew(const std::string& needle) {
  return std::any_of(texts.begin(), texts.end(), [&](const std::string& t) { return t.find(needle) != std::string::npos; });
}
}  // namespace host
inline uint32_t millis() { return host::now_ms; }

class M5Display {
 public:
  bool off_screen = false;
  void note() { if (!off_screen) ++host::calls; }
  void fillScreen(uint16_t) { if (!off_screen) { ++host::full_clears; ++host::calls; } }
  void fillRect(int x, int y, int w, int h, uint16_t) { note(); if (!off_screen) host::fills.push_back({x, y, w, h}); }
  void fillRoundRect(int x, int y, int w, int h, int, uint16_t) { fillRect(x, y, w, h, 0); }
  void drawRoundRect(int, int, int, int, int, uint16_t) { note(); }
  void drawLine(int, int, int, int, uint16_t) { note(); }
  void drawCircle(int, int, int, uint16_t) { note(); }
  void drawFastVLine(int, int, int, uint16_t) { note(); }
  void drawFastHLine(int, int, int, uint16_t) { note(); }
  void fillArc(int, int, int, int, int, int, uint16_t) { note(); }
  void setFont(const lgfx::IFont*) {}
  void setTextSize(int) {}
  void setTextDatum(textdatum_t) {}
  void setTextColor(uint16_t) {}
  void drawString(const char* s, int, int) { note(); if (!off_screen) host::texts.push_back(s); }
  bool drawPng(const uint8_t*, size_t, int, int, int, int, int, int, float, float) { note(); return true; }
  void readRect(int, int, int w, int, lgfx::rgb565_t* out) { for (int i = 0; i < w; ++i) out[i].v = 0; }
};
struct M5Stub { M5Display Display; };
inline M5Stub M5;

class M5Canvas : public M5Display {
 public:
  explicit M5Canvas(M5Display*) { off_screen = true; }
  void setPsram(bool) {}
  void setColorDepth(int) {}
  bool createSprite(int, int) { return true; }
  void scroll(int, int) {}
  void pushSprite(M5Display* target, int, int) { target->note(); }
};
