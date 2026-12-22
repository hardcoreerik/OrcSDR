#pragma once

#include <M5Unified.h>

namespace orcsdr::badge {

constexpr int kWidth = 104;
constexpr int kHeight = 104;

extern const uint8_t raw_start[] asm("_binary_orc_badge_104_rgb565_start");
extern const uint8_t raw_end[] asm("_binary_orc_badge_104_rgb565_end");

constexpr uint16_t display565(uint16_t value) {
  return static_cast<uint16_t>((value << 8) | (value >> 8));
}
static_assert(display565(0x07e0) == 0xe007);

inline bool draw(int x, int y, int size) {
  if (size <= 0 || size > kWidth || raw_end - raw_start != kWidth * kHeight * 2)
    return false;
  const auto* source = reinterpret_cast<const uint16_t*>(raw_start);
  uint16_t row[kWidth];
  for (int dy = 0; dy < size; ++dy) {
    const uint16_t* source_row = source + (dy * kHeight / size) * kWidth;
    for (int dx = 0; dx < size; ++dx)
      row[dx] = display565(source_row[dx * kWidth / size]);
    M5.Display.pushImage(x, y + dy, size, 1, row);
  }
  return true;
}

#if ORCSDR_BOARD_COREP4X
// 384px badge generated from Erik's 1254px icon (main/orc_badge_384.rgb565,
// embedded on CoreP4X only) for the >=75%-of-screen splash badge.
constexpr int kLargeWidth = 384;
constexpr int kLargeHeight = 384;
extern const uint8_t large_raw_start[] asm("_binary_orc_badge_384_rgb565_start");
extern const uint8_t large_raw_end[] asm("_binary_orc_badge_384_rgb565_end");

inline bool draw_large(int x, int y, int size) {
  if (size <= 0 || size > kLargeWidth ||
      large_raw_end - large_raw_start != kLargeWidth * kLargeHeight * 2)
    return false;
  const auto* source = reinterpret_cast<const uint16_t*>(large_raw_start);
  static uint16_t row[kLargeWidth];
  for (int dy = 0; dy < size; ++dy) {
    const uint16_t* source_row = source + (dy * kLargeHeight / size) * kLargeWidth;
    for (int dx = 0; dx < size; ++dx)
      row[dx] = display565(source_row[dx * kLargeWidth / size]);
    M5.Display.pushImage(x, y + dy, size, 1, row);
  }
  return true;
}
#endif

}  // namespace orcsdr::badge
