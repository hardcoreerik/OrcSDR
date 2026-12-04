#include "p25_phase2_vch.hpp"

#include <cstddef>

namespace orcsdr::p25phase2::vch {
namespace {

// TIA-102.BABA-1 §5.2: the final systematic G23 row is the
// degree-11 generator g(x). C0 is this same cyclic code with even
// parity appended in the least-significant position.
constexpr uint32_t kGolay = 0xc75u;
constexpr unsigned kParityBits = 11;

constexpr unsigned syndrome(uint32_t word) noexcept {
  for (int bit = 22; bit >= 11; --bit) {
    if (word & (1u << bit)) word ^= kGolay << (bit - 11);
  }
  return word;
}

constexpr auto make_repairs() noexcept {
  // Golay(23,12,7) is perfect: exactly one error mask of weight 0..3
  // for each syndrome. Generated once at compile time; about 8 KiB in flash.
  std::array<uint32_t, 1u << kParityBits> repairs{};
  for (unsigned a = 0; a < 23; ++a) {
    const auto x = 1u << a;
    repairs[syndrome(x)] = x;
    for (unsigned b = a + 1; b < 23; ++b) {
      const auto y = x | (1u << b);
      repairs[syndrome(y)] = y;
      for (unsigned c = b + 1; c < 23; ++c) {
        const auto z = y | (1u << c);
        repairs[syndrome(z)] = z;
      }
    }
  }
  return repairs;
}
constexpr auto kRepairs = make_repairs();
constexpr bool unambiguous() noexcept {
  for (unsigned i = 1; i < kRepairs.size(); ++i) {
    if (kRepairs[i] == 0 || syndrome(kRepairs[i]) != i) return false;
  }
  return kRepairs[0] == 0;
}
static_assert(unambiguous(), "Every Golay syndrome must have one weight <= 3 mask");

constexpr uint8_t weight(uint32_t word) noexcept {
  uint8_t n = 0;
  for (; word; word &= word - 1u) ++n;
  return n;
}

uint32_t c1_modulation(uint32_t u0) noexcept {
  // TIA-102.BABA-1 §5.3, Eq. (52)-(54); pr(1) supplies the MSB.
  uint32_t pr = u0 << 4u;
  uint32_t mask = 0;
  for (unsigned i = 0; i < 23; ++i) {
    pr = (173u * pr + 13849u) & 0xffffu;
    mask = (mask << 1u) | (pr >> 15u);
  }
  return mask;
}

}  // namespace

Status decode(const Dibits& dibits, Frame& frame) noexcept {
  frame = {};
  std::array<uint32_t, 4> c{};
  // TIA-102.BABA-1 §5.4 / Annex H. The even and odd dibits form
  // two descending streams per dibit bit, switching vectors at boundaries.
  for (unsigned i = 0; i < dibits.size(); ++i) {
    const unsigned symbol = dibits[i];
    if (symbol > 3u) return Status::invalid_input;
    const unsigned j = i / 2u;
    const unsigned hi = symbol >> 1u;
    const unsigned lo = symbol & 1u;
    if (i % 2u == 0u) {
      c[0] |= hi << (23u - j);
      if (j < 6u) c[0] |= lo << (5u - j);
      else c[1] |= lo << (28u - j);
    } else {
      if (j < 11u) c[1] |= hi << (10u - j);
      else c[2] |= hi << (21u - j);
      if (j < 4u) c[2] |= lo << (3u - j);
      else c[3] |= lo << (17u - j);
    }
  }

  const auto c0_received = c[0] >> 1u;
  const auto c0_repair = kRepairs[syndrome(c0_received)];
  const auto c0 = c0_received ^ c0_repair;
  const auto parity_error = (weight(c0) ^ c[0]) & 1u;
  const auto errors0 = static_cast<uint8_t>(weight(c0_repair) + parity_error);
  if (errors0 > 3u) return Status::uncorrectable_c0;

  const auto u0 = c0 >> kParityBits;
  const auto c1_received = c[1] ^ c1_modulation(u0);
  const auto c1_repair = kRepairs[syndrome(c1_received)];
  const auto u1 = (c1_received ^ c1_repair) >> kParityBits;

  // Concatenate u0[12], u1[12], u2[11], u3[14]; left-align in seven bytes.
  const std::array<uint32_t, 4> u{u0, u1, c[2], c[3]};
  constexpr std::array<unsigned, 4> widths{12, 12, 11, 14};
  unsigned k = 0;
  for (unsigned group = 0; group < u.size(); ++group) {
    for (unsigned n = widths[group]; n > 0; --n, ++k) {
      frame.ambe[k / 8u] |= ((u[group] >> (n - 1u)) & 1u) << (7u - k % 8u);
    }
  }
  frame.corrected_c0 = errors0;
  frame.corrected_c1 = weight(c1_repair);
  return Status::ok;
}

Status decode(const Bits& bits, Frame& frame) noexcept {
  Dibits dibits{};
  for (std::size_t i = 0; i < dibits.size(); ++i) {
    if (bits[2 * i] > 1u || bits[2 * i + 1] > 1u) {
      frame = {};
      return Status::invalid_input;
    }
    dibits[i] = static_cast<uint8_t>((bits[2 * i] << 1u) | bits[2 * i + 1]);
  }
  return decode(dibits, frame);
}

}  // namespace orcsdr::p25phase2::vch
