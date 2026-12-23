#pragma once
// Guarded widgets of the 480x480 Digital Voice dashboard. Every widget owns one rectangle and one RedrawGuard: it is cleared and
// painted again only when what it shows changed. A page draws its widgets in a fixed order each pass; anything that changes that
// order (another tab, sub-page or dialog) starts the page again with fresh guards.
#include "compact_ui.hpp"
#include "digital_voice_dashboard_paint.hpp"
#include "redraw_guard.hpp"

#include <algorithm>

namespace orcsdr::digital_voice_ui::compact {

using cui::kBody;
using cui::kSmall;
using cui::kTitle;
using paint::kAmber;
using paint::kBg;
using paint::kCyan;
using paint::kEdge;
using paint::kGreen;
using paint::kMuted;
using paint::kPanel;
using paint::kRed;
using paint::kSelected;
using paint::kWhite;
using ui::Signature;

class Widgets {
 public:
  void begin_page() {
    for (auto& g : guards_) g.invalidate();
    next_ = 0;
  }
  void begin_pass() { next_ = 0; }
  void background(uint16_t colour) { bg_ = colour; }
  // For widgets that draw themselves: true when `s` differs from the last pass.
  bool changed(const Signature& s) { return guards_[std::min(next_++, kGuards - 1)].changed(s); }

  void field(const cui::Rect& r, const char* value, uint16_t colour = kWhite, const cui::Font* font = kBody,
             textdatum_t datum = middle_left) {
    if (!changed(Signature().add(r.x).add(r.y).add(value).add(colour))) return;
    cui::clear(r, bg_);
    const int x = datum == middle_center ? r.cx() : datum == middle_right ? r.x + r.w : r.x;
    cui::text_fit(value, x, r.cy(), r.w, colour, font, datum);
  }
  // Muted caption on the left and its value from `dx` on.
  void fact(const cui::Rect& r, const char* key, const char* value, uint16_t colour, int dx, const cui::Font* font = kBody) {
    if (!changed(Signature().add(r.x).add(r.y).add(key).add(value).add(colour))) return;
    cui::clear(r, bg_);
    cui::text_fit(key, r.x, r.cy(), dx - 6, kMuted, kSmall);
    cui::text_fit(value, r.x + dx, r.cy(), r.w - dx, colour, font);
  }
  // Caption above its value.
  void stacked(const cui::Rect& r, const char* key, const char* value, uint16_t colour) {
    if (!changed(Signature().add(r.x).add(r.y).add(key).add(value).add(colour))) return;
    cui::clear(r, bg_);
    cui::text_fit(key, r.x, r.y + 7, r.w, kMuted, kSmall);
    cui::text_fit(value, r.x, r.y + 23, r.w, colour, kBody);
  }
  void wrapped(const cui::Rect& r, const char* value, uint16_t colour, const cui::Font* font, int line_h, int lines) {
    if (!changed(Signature().add(r.x).add(r.y).add(value).add(colour))) return;
    cui::clear(r, bg_);
    cui::text_wrapped(value, r.cx(), r.y + line_h / 2, r.w, line_h, lines, colour, font);
  }
  void button(const cui::Rect& r, const char* label, bool enabled, bool selected = false, const cui::Font* font = kBody) {
    if (!changed(Signature().add(r.x).add(r.y).add(label).add(enabled).add(selected))) return;
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 7, selected ? kSelected : kPanel);
    M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 7, !enabled ? kEdge : selected ? kGreen : kCyan);
    cui::text_fit(label, r.cx(), r.cy(), r.w - 6, !enabled ? kMuted : selected ? kGreen : kWhite, font, middle_center);
  }
  // Done part and rest are both painted, so a bar that goes back does not keep its old length.
  void bar(const cui::Rect& r, long done, long total) {
    const int w = done > 0 && total > 0 ? static_cast<int>(std::min<long>(done * (r.w - 2) / total, r.w - 2)) : 0;
    if (!changed(Signature().add(r.y).add(w))) return;
    M5.Display.drawRect(r.x, r.y, r.w, r.h, kEdge);
    M5.Display.fillRect(r.x + 1, r.y + 1, w, r.h - 2, kCyan);
    M5.Display.fillRect(r.x + 1 + w, r.y + 1, r.w - 2 - w, r.h - 2, kBg);
  }

 private:
  static constexpr size_t kGuards = 64;   // the fullest page (SIGNAL, numbers) uses about 30
  ui::RedrawGuard guards_[kGuards];
  size_t next_ = 0;
  uint16_t bg_ = kBg;
};

inline void panel(const cui::Rect& r) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, kEdge);
}

}  // namespace orcsdr::digital_voice_ui::compact
