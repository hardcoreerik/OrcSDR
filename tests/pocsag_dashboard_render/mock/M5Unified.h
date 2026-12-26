#pragma once
// TEST ONLY: records whether each drawing call went to the display or to an off-screen picture. Not a renderer.
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

constexpr uint16_t TFT_BLACK = 0x0000, TFT_WHITE = 0xffff, TFT_DARKGREY = 0x7bef, TFT_LIGHTGREY = 0xd69a,
                   TFT_NAVY = 0x000f, TFT_RED = 0xf800, TFT_DARKGREEN = 0x03e0, TFT_DARKCYAN = 0x03ef;
enum textdatum_t { middle_left, middle_center, middle_right };
namespace fonts { struct Font {}; inline Font DejaVu18, DejaVu24, DejaVu40; }

namespace host {
struct Call { int x, y, w, h; bool text; std::string str; };
inline std::vector<Call> direct;        // primitives drawn straight on the display
inline std::vector<std::string> texts;  // every string drawn anywhere
inline std::string shapes;             // every line and circle drawn (icons are shapes, not text), as one signature
inline int pushes = 0, full_clears = 0;
struct Push { int x, y; std::vector<std::string> texts; };
inline std::vector<Push> pictures;      // every off-screen picture copied to the display, with the text drawn in it
inline uint32_t now_ms = 10000;
inline void reset() { direct.clear(); texts.clear(); shapes.clear(); pictures.clear(); pushes = full_clears = 0; }
inline void note_shape(char kind, int a, int b, int c, int d, uint16_t colour) {
  shapes += kind; shapes += std::to_string(a) + ',' + std::to_string(b) + ',' + std::to_string(c) + ',' + std::to_string(d) + ',' + std::to_string(colour) + ';';
}
inline bool drew(const std::string& needle) {
  for (const auto& t : texts) if (t.find(needle) != std::string::npos) return true;
  return false;
}
}
inline uint32_t millis() { return host::now_ms; }
template <class T, class L, class H> T constrain(T v, L lo, H hi) { return v < static_cast<T>(lo) ? static_cast<T>(lo) : v > static_cast<T>(hi) ? static_cast<T>(hi) : v; }

namespace lgfx {
class LovyanGFX {
 public:
  virtual ~LovyanGFX() = default;
  bool on_display = false;
  void mark(int x, int y, int w, int h) { if (on_display) host::direct.push_back({x, y, w, h, false, ""}); }
  void fillScreen(uint16_t) { ++host::full_clears; }
  void fillRect(int x, int y, int w, int h, uint16_t) { mark(x, y, w, h); }
  void drawRect(int x, int y, int w, int h, uint16_t) { mark(x, y, w, h); }
  void fillRoundRect(int x, int y, int w, int h, int, uint16_t) { mark(x, y, w, h); }
  void drawRoundRect(int x, int y, int w, int h, int, uint16_t) { mark(x, y, w, h); }
  void drawFastHLine(int x, int y, int w, uint16_t) { mark(x, y, w, 1); }
  void drawFastVLine(int x, int y, int h, uint16_t) { mark(x, y, 1, h); }
  void drawLine(int x0, int y0, int x1, int y1, uint16_t c) { host::note_shape('L', x0, y0, x1, y1, c); mark(x0, y0, x1 - x0, y1 - y0); }
  void fillCircle(int x, int y, int r, uint16_t c) { host::note_shape('F', x, y, r, 0, c); mark(x - r, y - r, 2 * r, 2 * r); }
  void drawCircle(int x, int y, int r, uint16_t c) { host::note_shape('C', x, y, r, 0, c); mark(x - r, y - r, 2 * r, 2 * r); }
  void pushImage(int x, int y, int w, int h, const uint16_t*) { mark(x, y, w, h); }
  void setFont(const void*) {}
  void setTextSize(int) {}
  void setTextDatum(textdatum_t) {}
  void setTextColor(uint16_t) {}
  void setTextColor(uint16_t, uint16_t) {}
  void clearScrollRect() {}
  int textWidth(const char* s) { return static_cast<int>(std::strlen(s)) * 10; }
  void drawString(const char* s, int x, int y) {
    host::texts.push_back(s);
    if (on_display) host::direct.push_back({x, y, 0, 0, true, s});
  }
  void startWrite() {}
  void endWrite() {}
};
}

class M5Canvas : public lgfx::LovyanGFX {
 public:
  void setBuffer(void*, int, int, int) { first_text_ = host::texts.size(); }
  void pushSprite(lgfx::LovyanGFX*, int x, int y) {
    ++host::pushes;
    const size_t first = first_text_ < host::texts.size() ? first_text_ : host::texts.size();
    host::pictures.push_back({x, y, {host::texts.begin() + static_cast<std::ptrdiff_t>(first), host::texts.end()}});
  }

 private:
  size_t first_text_ = 0;
};

struct M5Stub {
  struct Display : lgfx::LovyanGFX { Display() { on_display = true; } } Display;
  struct { int getBatteryLevel() { return 90; } int getBatteryVoltage() { return 0; } } Power;
};
inline M5Stub M5;
