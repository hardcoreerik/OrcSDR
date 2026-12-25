// Host test: g++ -std=c++17 -I ../ui guition7_scale_4x5_tests.cpp
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "scale_4x5.hpp"

using namespace orcsdr::scale_4x5;

#define CHECK(x) \
  do { \
    if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } \
  } while (0)

int main() {
  // Averages: exact for equal colours, half way for black and white, and no colour leaks into another.
  for (uint32_t c = 0; c < 65536; ++c) {
    const uint32_t pair = c * 0x10001u;
    CHECK(average_down(pair, pair) == pair && average_up(pair, pair) == pair);
  }
  CHECK(average_down(0xFFFF0000u, 0x0000FFFFu) == 0x7BEF7BEFu && average_up(0xFFFF0000u, 0x0000FFFFu) == 0x84108410u);
  CHECK(average_down(0xF800001Fu, 0x001FF800u) == 0x780F780Fu);
  for (uint32_t i = 0; i < 200000; ++i) {
    const uint32_t a = i * 2654435761u, b = i * 40503u ^ 0x5bd1e995u;
    for (const auto& [shift, mask] : {std::pair{0, 31u}, {5, 63u}, {11, 31u}, {16, 31u}, {21, 63u}, {27, 31u}}) {
      const uint32_t x = a >> shift & mask, y = b >> shift & mask;
      CHECK((average_down(a, b) >> shift & mask) == (x + y) / 2);
      CHECK((average_up(a, b) >> shift & mask) == (x + y + 1) / 2);
    }
  }

  std::vector<uint16_t> src(1280 * 720, 0x1234), dst(1024 * 600, 0xDEAD);
  uint16_t* picture = dst.data() + 12 * 1024;
  CHECK(downscale(src.data(), 1280, 720, picture, 1024, 0, 0, 1279, 719) == 576);
  for (int y = 0; y < 600; ++y)
    for (int x = 0; x < 1024; ++x) CHECK(dst[y * 1024 + x] == (y >= 12 && y < 588 ? 0x1234 : 0xDEAD));

  // A one-pixel change redraws only its own 8x4 block.
  dst.assign(dst.size(), 0xDEAD);
  CHECK(downscale(src.data(), 1280, 720, picture, 1024, 1279, 719, 1279, 719) == 4);
  for (int y = 0; y < 600; ++y)
    for (int x = 0; x < 1024; ++x)
      CHECK(dst[y * 1024 + x] == (x >= 1016 && y >= 584 && y < 588 ? 0x1234 : 0xDEAD));

  // A part redrawn on its own matches the same part of a full redraw.
  for (size_t i = 0; i < src.size(); ++i) src[i] = static_cast<uint16_t>(i * 40503u >> 3);
  std::vector<uint16_t> whole(1024 * 576), part(1024 * 576);
  downscale(src.data(), 1280, 720, whole.data(), 1024, 0, 0, 1279, 719);
  CHECK(downscale(src.data(), 1280, 720, part.data(), 1024, 123, 456, 789, 654) == 160);
  for (int y = 364; y < 524; ++y)
    for (int x = 96; x < 632; ++x) CHECK(part[y * 1024 + x] == whole[y * 1024 + x]);

  // One white line in each of the five columns, then rows: total light is the same within rounding, wherever it falls.
  alignas(4) uint16_t block[50], out[32];
  const auto light = [&] {
    int sum = 0;
    for (uint16_t p : out) sum += p >> 5 & 63;
    return sum;
  };
  for (int line = 0; line < 5; ++line) {
    for (int i = 0; i < 50; ++i) block[i] = i % 5 == line ? 0xFFFF : 0;
    CHECK(downscale(block, 10, 5, out, 8, 0, 0, 9, 4) == 4);
    const int columns = light();
    for (int i = 0; i < 50; ++i) block[i] = i / 10 == line ? 0xFFFF : 0;
    CHECK(downscale(block, 10, 5, out, 8, 0, 0, 9, 4) == 4);
    const int rows = light(), expected = 63 * 8 * 3 / 4;
    CHECK(columns >= expected - 16 && columns <= expected * 4 / 3 + 16);
    CHECK(rows >= expected - 16 && rows <= expected * 4 / 3 + 16);
  }
  // Order: the left block's first pixel lands first, the right block's last pixel last.
  for (int i = 0; i < 50; ++i) block[i] = i % 10 == 0 ? 0xF800 : i % 10 == 9 ? 0x001F : 0;
  downscale(block, 10, 5, out, 8, 0, 0, 9, 4);
  CHECK((out[0] >> 11) >= 22 && (out[7] & 31) >= 22 && out[3] == 0 && out[4] == 0);

  // Out-of-range and empty requests are clamped or ignored.
  CHECK(downscale(src.data(), 1280, 720, picture, 1024, 1280, 0, 1400, 10) == 0);
  CHECK(downscale(src.data(), 1280, 720, whole.data(), 1024, -5, 718, 9000, 9000) == 4);

  std::printf("guition7_scale_4x5_tests: PASS\n");
  return 0;
}
