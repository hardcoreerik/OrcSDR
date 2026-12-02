#pragma once
// TEST ONLY: command-recording M5GFX stand-in. It is not a pixel renderer.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

constexpr uint16_t TFT_BLACK = 0x0000;
constexpr uint16_t TFT_WHITE = 0xffff;
constexpr uint16_t TFT_DARKGREY = 0x7bef;
constexpr uint16_t TFT_DARKGREEN = 0x03e0;
constexpr uint16_t TFT_LIGHTGREY = 0xc618;
constexpr uint16_t TFT_DARKCYAN = 0x03ef;

template <typename T>
constexpr T constrain(T value, T low, T high) {
  return value < low ? low : (value > high ? high : value);
}
using textdatum_t = int;
constexpr int middle_left = 0;
constexpr int middle_right = 1;
constexpr int middle_center = 2;

namespace fonts {
struct Font {};
inline Font DejaVu18{};
inline Font DejaVu24{};
inline Font DejaVu40{};
}

namespace lgfx {
using rgb565_t = uint16_t;
}

namespace host_stub {
struct Primitive {
  enum Kind { fill, round_fill, round_outline, line, pixel, circle, text, image } kind;
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;
  uint16_t color = 0;
  std::string value;
};
inline std::vector<Primitive> primitives;
inline int full_screen_clear_count = 0;
inline int pushed_image_count = 0;
inline int line_count = 0;
inline uint32_t now_ms = 1000;

inline void reset() {
  primitives.clear();
  full_screen_clear_count = 0;
  pushed_image_count = 0;
  line_count = 0;
}
inline void record(Primitive::Kind kind, int x, int y, int w, int h,
                   uint16_t color = 0, const char* value = nullptr) {
  primitives.push_back({kind, x, y, w, h, color, value ? value : ""});
  if (kind == Primitive::line || kind == Primitive::pixel) ++line_count;
}
inline bool text_at(int x, int y, const char* value) {
  for (const auto& p : primitives)
    if (p.kind == Primitive::text && p.x == x && p.y == y && p.value == value) return true;
  return false;
}
}

inline uint32_t millis() { return host_stub::now_ms; }

namespace lgfx {
class LovyanGFX {
 public:
  void fillScreen(uint16_t color) {
    ++host_stub::full_screen_clear_count;
    host_stub::record(host_stub::Primitive::fill, 0, 0, 1280, 720, color);
  }
  void fillRect(int x, int y, int w, int h, uint16_t color) {
    if (x == 0 && y == 0 && w == 1280 && h == 720) ++host_stub::full_screen_clear_count;
    host_stub::record(host_stub::Primitive::fill, x, y, w, h, color);
  }
  void fillRoundRect(int x, int y, int w, int h, int, uint16_t color) {
    host_stub::record(host_stub::Primitive::round_fill, x, y, w, h, color);
  }
  void drawRoundRect(int x, int y, int w, int h, int, uint16_t color) {
    host_stub::record(host_stub::Primitive::round_outline, x, y, w, h, color);
  }
  void drawFastHLine(int x, int y, int w, uint16_t color) {
    host_stub::record(host_stub::Primitive::line, x, y, w, 1, color);
  }
  void drawFastVLine(int x, int y, int h, uint16_t color) {
    host_stub::record(host_stub::Primitive::line, x, y, 1, h, color);
  }
  void drawLine(int x0, int y0, int x1, int y1, uint16_t color) {
    const int x = std::min(x0, x1);
    const int y = std::min(y0, y1);
    host_stub::record(host_stub::Primitive::line, x, y,
                      std::abs(x1 - x0) + 1, std::abs(y1 - y0) + 1, color);
  }
  void drawPixel(int x, int y, uint16_t color) {
    host_stub::record(host_stub::Primitive::pixel, x, y, 1, 1, color);
  }
  void fillCircle(int x, int y, int radius, uint16_t color) {
    host_stub::record(host_stub::Primitive::circle, x - radius, y - radius,
                      radius * 2 + 1, radius * 2 + 1, color);
  }
  void drawCircle(int x, int y, int radius, uint16_t color) {
    host_stub::record(host_stub::Primitive::circle, x - radius, y - radius,
                      radius * 2 + 1, radius * 2 + 1, color);
  }
  void drawRect(int x, int y, int w, int h, uint16_t color) {
    host_stub::record(host_stub::Primitive::round_outline, x, y, w, h, color);
  }
  void pushImage(int x, int y, int w, int h, const uint16_t*) {
    ++host_stub::pushed_image_count;
    host_stub::record(host_stub::Primitive::image, x, y, w, h);
  }
  void startWrite() {}
  void endWrite() {}
  void setFont(const fonts::Font*) {}
  void setFont(std::nullptr_t) {}
  void setTextSize(int) {}
  void setTextDatum(textdatum_t) {}
  void setTextColor(uint16_t) {}
  int textWidth(const char* value) const {
    return value ? static_cast<int>(std::strlen(value) * 9) : 0;
  }
  int fontHeight() const { return 18; }
  void drawString(const char* value, int x, int y) {
    host_stub::record(host_stub::Primitive::text, x, y, textWidth(value), 18, 0, value);
  }
};
}

struct HostPower {
  int getBatteryLevel() const { return 87; }
};
struct HostM5 {
  lgfx::LovyanGFX Display;
  HostPower Power;
};
inline HostM5 M5;

class M5Canvas : public lgfx::LovyanGFX {
 public:
  explicit M5Canvas(lgfx::LovyanGFX* parent) : parent_(parent) {}
  void setPsram(bool) {}
  void setColorDepth(int) {}
  bool createSprite(int w, int h) { w_ = w; h_ = h; return true; }
  void pushSprite(int x, int y) { parent_->pushImage(x, y, w_, h_, nullptr); }
 private:
  lgfx::LovyanGFX* parent_;
  int w_{}, h_{};
};
