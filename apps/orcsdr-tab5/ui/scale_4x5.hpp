#pragma once

#include <cstdint>

// 0.8x reduction of an RGB565 (native byte order) picture: every 5x5 source block becomes 4x4. In each direction the
// four destination pixels are 3/4 a + 1/4 b, 1/2 b + 1/2 c, 1/2 c + 1/2 d and 1/4 d + 3/4 e, close to the area under
// each, so one-pixel lines keep their weight. A flat colour stays exact. Two pixels are averaged per 32-bit word: this
// runs on every screen update of the Guition 7". Pure code so it can be tested on a PC (little-endian, as the ESP32).
namespace orcsdr::scale_4x5 {

inline constexpr uint32_t kUpperBits = 0xF7DEF7DEu;  // all but the lowest bit of each colour, twice

// The average of two pairs of pixels; one rounds down and the other up, so together they do not darken the picture.
constexpr uint32_t average_down(uint32_t a, uint32_t b) { return (a & b) + (((a ^ b) & kUpperBits) >> 1); }
constexpr uint32_t average_up(uint32_t a, uint32_t b) { return (a | b) - (((a ^ b) & kUpperBits) >> 1); }

// The pair made of the second pixel of `first` and the first pixel of `second`.
constexpr uint32_t straddle(uint32_t first, uint32_t second) { return (first >> 16) | (second << 16); }
constexpr uint32_t join(uint32_t low_from, uint32_t high_from) {
  return (low_from & 0x0000FFFFu) | (high_from & 0xFFFF0000u);
}

// Five pixels, given as the pairs ab, bc, cd and de, to four.
inline void reduce_row(uint32_t ab, uint32_t bc, uint32_t cd, uint32_t de, uint32_t* out) {
  const uint32_t first = average_down(ab, bc), second = average_down(cd, de);
  out[0] = average_down(join(ab, first), first);
  out[1] = average_down(join(second, de), second);
}

// Redraws the destination area covering source pixels left..right, top..bottom (inclusive), in steps of 10 x 5 source
// pixels. src_w must be a multiple of 10 and src_h of 5; src, dst and both row lengths must be aligned to two pixels.
// Returns the destination rows written; they start at top / 5 * 4.
inline int downscale(const uint16_t* src, int src_w, int src_h, uint16_t* dst, int dst_stride, int left, int top,
                     int right, int bottom) {
  if (left < 0) left = 0;
  if (top < 0) top = 0;
  if (right >= src_w) right = src_w - 1;
  if (bottom >= src_h) bottom = src_h - 1;
  if (left > right || top > bottom) return 0;
  using Pair [[gnu::may_alias]] = uint32_t;
  const int first_col = left / 10, last_col = right / 10, first_row = top / 5, last_row = bottom / 5;
  const int src_step = src_w / 2, dst_step = dst_stride / 2;
  for (int row = first_row; row <= last_row; ++row) {
    const Pair* s = reinterpret_cast<const Pair*>(src + row * 5 * src_w + first_col * 10);
    Pair* d = reinterpret_cast<Pair*>(dst + row * 4 * dst_stride + first_col * 8);
    for (int col = first_col; col <= last_col; ++col, s += 5, d += 4) {
      // Most of a screen is plain: nothing to average there.
      const uint32_t plain = (s[0] & 0xFFFFu) * 0x00010001u;
      uint32_t differs = 0;
      const Pair* line = s;
      for (int y = 0; y < 5 && differs == 0; ++y, line += src_step)
        differs = (line[0] ^ plain) | (line[1] ^ plain) | (line[2] ^ plain) | (line[3] ^ plain) | (line[4] ^ plain);
      if (differs == 0) {
        Pair* o = d;
        for (int y = 0; y < 4; ++y, o += dst_step) o[0] = o[1] = o[2] = o[3] = plain;
        continue;
      }
      uint32_t r[5][4];
      line = s;
      for (int y = 0; y < 5; ++y, line += src_step) {
        const uint32_t p0 = line[0], p1 = line[1], p2 = line[2], p3 = line[3], p4 = line[4];
        reduce_row(p0, straddle(p0, p1), p1, straddle(p1, p2), r[y]);
        reduce_row(straddle(p2, p3), p3, straddle(p3, p4), p4, r[y] + 2);
      }
      for (int x = 0; x < 4; ++x) {
        const uint32_t a = r[0][x], b = r[1][x], c = r[2][x], e = r[3][x], f = r[4][x];
        d[x] = average_up(a, average_up(a, b));
        d[x + dst_step] = average_up(b, c);
        d[x + 2 * dst_step] = average_up(c, e);
        d[x + 3 * dst_step] = average_up(average_up(e, f), f);
      }
    }
  }
  return (last_row - first_row + 1) * 4;
}

}  // namespace orcsdr::scale_4x5
