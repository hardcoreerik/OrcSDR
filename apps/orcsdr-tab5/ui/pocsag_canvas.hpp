#pragma once

// Flicker-free repainting for the POCSAG dashboard. Drawing goes through `Ink`: normally straight to the display, and
// inside compose() into an off-screen PSRAM picture of one rectangle, which is then copied over in one go. The screen
// never shows a card that has been blanked and not yet redrawn. Screen coordinates are used in both cases.

#include <M5Unified.h>
#include <esp_heap_caps.h>

#include <cstddef>
#include <cstdint>

namespace orcsdr::pocsag {

struct Ink {
  lgfx::LovyanGFX* sprite = nullptr;   // nullptr: draw on the display
  int ox = 0, oy = 0;

  lgfx::LovyanGFX& g() { return sprite ? *sprite : static_cast<lgfx::LovyanGFX&>(M5.Display); }
  template <class Font> void setFont(Font font) { g().setFont(font); }
  void setTextSize(int size) { g().setTextSize(size); }
  void setTextDatum(textdatum_t datum) { g().setTextDatum(datum); }
  void setTextColor(uint16_t color) { g().setTextColor(color); }
  int textWidth(const char* s) { return g().textWidth(s); }
  void drawString(const char* s, int x, int y) { g().drawString(s, x - ox, y - oy); }
  void fillRect(int x, int y, int w, int h, uint16_t c) { g().fillRect(x - ox, y - oy, w, h, c); }
  void drawRect(int x, int y, int w, int h, uint16_t c) { g().drawRect(x - ox, y - oy, w, h, c); }
  void fillRoundRect(int x, int y, int w, int h, int r, uint16_t c) { g().fillRoundRect(x - ox, y - oy, w, h, r, c); }
  void drawRoundRect(int x, int y, int w, int h, int r, uint16_t c) { g().drawRoundRect(x - ox, y - oy, w, h, r, c); }
  void drawFastHLine(int x, int y, int w, uint16_t c) { g().drawFastHLine(x - ox, y - oy, w, c); }
  void drawFastVLine(int x, int y, int h, uint16_t c) { g().drawFastVLine(x - ox, y - oy, h, c); }
  void drawLine(int x0, int y0, int x1, int y1, uint16_t c) { g().drawLine(x0 - ox, y0 - oy, x1 - ox, y1 - oy, c); }
  void fillCircle(int x, int y, int r, uint16_t c) { g().fillCircle(x - ox, y - oy, r, c); }
  void drawCircle(int x, int y, int r, uint16_t c) { g().drawCircle(x - ox, y - oy, r, c); }
  void startWrite() { g().startWrite(); }
  void endWrite() { g().endWrite(); }
};

// One reusable off-screen buffer, big enough for the largest card. release() gives the PSRAM back when the screen is left.
class OffScreen {
 public:
  // Draws fn() over the rectangle, starting from `background`. Anything fn draws outside the rectangle is cut off.
  // Inside another compose(), fn() simply draws into the outer picture. Without memory it draws on the display over a
  // freshly filled rectangle, so fn() must keep to it.
  template <class Fn>
  void compose(Ink& ink, int x, int y, int w, int h, uint16_t background, Fn&& fn) {
    // fn() appears once and the rest is out of line: this template is instantiated for every card, and flash is short.
    const bool picture = begin(ink, x, y, w, h, background);
    fn();
    if (picture) end(ink, x, y);
  }

  // The largest rectangle compose() will be asked for, in pixels.
  void set_capacity(size_t pixels) { capacity_ = pixels; }

  void release() {
    delete sprite_;
    sprite_ = nullptr;
    if (pixels_) heap_caps_free(pixels_);
    pixels_ = nullptr;
  }

 private:
  __attribute__((noinline)) bool begin(Ink& ink, int x, int y, int w, int h, uint16_t background) {
    if (ink.sprite || w <= 0 || h <= 0) return false;
    const bool ready = ensure(static_cast<size_t>(w) * static_cast<size_t>(h));
    if (ready) {
      sprite_->setBuffer(pixels_, w, h, 16);
      ink.sprite = sprite_;
      ink.ox = x;
      ink.oy = y;
    }
    ink.fillRect(x, y, w, h, background);   // without a picture this repaints the rectangle in place
    return ready;
  }

  __attribute__((noinline)) void end(Ink& ink, int x, int y) {
    ink.sprite = nullptr;
    ink.ox = ink.oy = 0;
    sprite_->pushSprite(&M5.Display, x, y);
  }

  bool ensure(size_t pixels) {
    if (pixels > capacity_) return false;
    if (!pixels_) pixels_ = heap_caps_malloc(capacity_ * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (pixels_ && !sprite_) sprite_ = new M5Canvas();
    return pixels_ && sprite_;
  }

  M5Canvas* sprite_ = nullptr;
  void* pixels_ = nullptr;
  size_t capacity_ = 0;
};

}  // namespace orcsdr::pocsag
