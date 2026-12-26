#pragma once

#include <cstdint>

// Exact 1.5x enlargement of an RGB565 (native byte order) picture: every 2x2 source
// block becomes 3x3, the added middle row and column being the average of their
// neighbours. Pure code so it can be tested on a PC.
namespace orcsdr::scale_1x5 {

constexpr uint16_t average(uint16_t a, uint16_t b) {
  return static_cast<uint16_t>(((a & 0xF7DE) >> 1) + ((b & 0xF7DE) >> 1) + (a & b & 0x0821));
}

// Redraws the destination area covering source pixels left..right, top..bottom
// (inclusive). src_w and src_h must be even. Returns the destination rows written;
// they start at (top & ~1) * 3 / 2.
inline int upscale(const uint16_t* src, int src_w, int src_h, uint16_t* dst, int dst_stride,
                   int left, int top, int right, int bottom) {
  if (left < 0) left = 0;
  if (top < 0) top = 0;
  if (right >= src_w) right = src_w - 1;
  if (bottom >= src_h) bottom = src_h - 1;
  if (left > right || top > bottom) return 0;
  left &= ~1;
  top &= ~1;
  right |= 1;
  bottom |= 1;
  for (int y = top; y < bottom; y += 2) {
    const uint16_t* upper = src + y * src_w + left;
    const uint16_t* lower = upper + src_w;
    uint16_t* out = dst + (y / 2 * 3) * dst_stride + left / 2 * 3;
    for (int x = left; x < right; x += 2, upper += 2, lower += 2, out += 3) {
      const uint16_t a = upper[0], b = upper[1], c = lower[0], d = lower[1];
      const uint16_t ab = average(a, b), cd = average(c, d);
      out[0] = a;
      out[1] = ab;
      out[2] = b;
      out[dst_stride] = average(a, c);
      out[dst_stride + 1] = average(ab, cd);
      out[dst_stride + 2] = average(b, d);
      out[2 * dst_stride] = c;
      out[2 * dst_stride + 1] = cd;
      out[2 * dst_stride + 2] = d;
    }
  }
  return (bottom - top + 1) / 2 * 3;
}

}  // namespace orcsdr::scale_1x5
