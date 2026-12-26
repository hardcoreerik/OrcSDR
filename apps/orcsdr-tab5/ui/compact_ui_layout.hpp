#pragma once
// Pure 480x480 geometry shared by the converted CoreP4X dashboards. No M5GFX or ESP-IDF headers (host-tested).
#include "compact_home_layout.hpp"

#include <cstddef>
#include <cstdint>

namespace orcsdr::cui {

using compact_layout::Rect;

constexpr int kHeaderH = 48;
constexpr int kContentY = 52;
constexpr int kContentBottom = 414;
constexpr int kLeft = 12;
constexpr int kWidth = 456;
constexpr int kTabsY = 420;
constexpr int kTabsH = 60;
constexpr int kMinTarget = 44;

constexpr Rect tab(int index, int count) {
  const int w = 480 / count;
  return {index * w, kTabsY, index == count - 1 ? 480 - index * w : w, kTabsH};
}
constexpr int tab_at(int x, int y, int count) {
  for (int i = 0; i < count; ++i)
    if (tab(i, count).contains(x, y)) return i;
  return -1;
}
// One of `count` equal cells across `row`, `gap` apart.
constexpr Rect cell(const Rect& row, int index, int count, int gap = 6) {
  const int w = (row.w - (count - 1) * gap) / count;
  return {row.x + index * (w + gap), row.y, w, row.h};
}

struct GainLayout {
  Rect mode;      // SMART / MANUAL
  Rect slider;    // the track; the touch area is taller
  constexpr Rect touch() const { return {slider.x - 6, slider.y - 20, slider.w + 12, slider.h + 32}; }
  constexpr int step_at(int x, int steps) const {
    if (steps <= 0) return -1;
    const int raw = (x - slider.x) * steps / slider.w;
    return raw < 0 ? 0 : raw >= steps ? steps - 1 : raw;
  }
};

}  // namespace orcsdr::cui
