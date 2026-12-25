#pragma once

#include <cstddef>
#include <cstdint>

// State of charge of one lithium cell from its voltage alone. Portable and host-tested (tests/battery_curve_tests.cpp).
//
// Voltage only gives an estimate: it sags under load and is held up while charging.
namespace orcsdr::battery_curve {

inline constexpr int kMissingMv = 2500;  // below this no usable cell is connected

// 0..100, or -1 with no cell. Straight lines between typical resting voltages of a lithium-polymer cell.
inline int percent(int millivolts) {
  struct Point { int16_t mv; int8_t percent; };
  static constexpr Point kPoints[] = {{3300, 0},  {3500, 5},  {3680, 10}, {3740, 20}, {3770, 30}, {3790, 40},
                                      {3820, 50}, {3870, 60}, {3920, 70}, {3980, 80}, {4060, 90}, {4150, 100}};
  constexpr size_t kCount = sizeof(kPoints) / sizeof(kPoints[0]);
  if (millivolts < kMissingMv) return -1;
  if (millivolts <= kPoints[0].mv) return 0;
  for (size_t i = 1; i < kCount; ++i) {
    const Point& a = kPoints[i - 1];
    const Point& b = kPoints[i];
    if (millivolts <= b.mv) return a.percent + (millivolts - a.mv) * (b.percent - a.percent) / (b.mv - a.mv);
  }
  return 100;
}

// Smooths the reading so load changes (backlight, radio) do not make the percentage jump.
class Filter {
 public:
  int add(int millivolts) {
    const bool jump = filtered_ == 0 || (millivolts < kMissingMv) != (filtered_ / 8 < kMissingMv);
    if (jump) filtered_ = millivolts * 8;  // first reading, or a cell connected or removed: no slow slide
    else filtered_ += millivolts - filtered_ / 8;
    return filtered_ / 8;
  }

 private:
  int filtered_ = 0;  // millivolts x 8
};

}  // namespace orcsdr::battery_curve
