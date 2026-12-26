// Host test: g++ -std=c++17 -I ../ui ws4b_scale_1x5_tests.cpp
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "scale_1x5.hpp"

using orcsdr::scale_1x5::average;
using orcsdr::scale_1x5::upscale;

#define CHECK(x) \
  do { \
    if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } \
  } while (0)

int main() {
  static_assert(average(0xFFFF, 0xFFFF) == 0xFFFF);
  static_assert(average(0x0000, 0x0000) == 0x0000);
  static_assert(average(0xF800, 0xF800) == 0xF800);
  static_assert(average(0xFFFF, 0x0000) == 0x7BEF);

  // A flat picture stays flat and fills the whole 720x720 destination.
  std::vector<uint16_t> src(480 * 480, 0x1234), dst(720 * 720, 0xDEAD);
  CHECK(upscale(src.data(), 480, 480, dst.data(), 720, 0, 0, 479, 479) == 720);
  for (uint16_t p : dst) CHECK(p == 0x1234);

  // A one-pixel change redraws only its 3x3 block, aligned to the 2x2 source grid.
  dst.assign(dst.size(), 0xDEAD);
  CHECK(upscale(src.data(), 480, 480, dst.data(), 720, 101, 201, 101, 201) == 3);
  for (int y = 0; y < 720; ++y)
    for (int x = 0; x < 720; ++x) {
      const bool inside = x >= 150 && x < 153 && y >= 300 && y < 303;
      CHECK(dst[y * 720 + x] == (inside ? 0x1234 : 0xDEAD));
    }

  // Corners of a block are copied exactly; the middle is their mix.
  uint16_t block[4] = {0xF800, 0x07E0, 0x001F, 0xFFFF};
  uint16_t out[9] = {};
  CHECK(upscale(block, 2, 2, out, 3, 0, 0, 1, 1) == 3);
  CHECK(out[0] == block[0] && out[2] == block[1] && out[6] == block[2] && out[8] == block[3]);
  CHECK(out[1] == average(block[0], block[1]));
  CHECK(out[4] == average(average(block[0], block[1]), average(block[2], block[3])));

  // Out-of-range and empty requests are clamped or ignored.
  CHECK(upscale(src.data(), 480, 480, dst.data(), 720, 480, 0, 500, 10) == 0);
  CHECK(upscale(src.data(), 480, 480, dst.data(), 720, -5, 478, 900, 900) == 3);

  std::printf("ws4b_scale_1x5_tests: PASS\n");
  return 0;
}
