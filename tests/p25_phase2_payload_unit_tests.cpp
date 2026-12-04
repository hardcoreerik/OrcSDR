#include <array>
#include <cstdio>
#include <cstdlib>

#include "p25_phase2_payload.hpp"

namespace {
using namespace orcsdr::p25phase2::payload;

#define CHECK(expr) do { if (!(expr)) { \
  std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); std::exit(1); \
} } while (false)

// Independent reference: binary sequence expansion from Eq. 4, rather than
// the receiver's packed-register iteration. The first 44 outputs are the
// seed bits, MSB first (TIA-102.BBAC-1 Fig. 7-2).
std::array<uint8_t, 4320> reference_pn(uint64_t seed) {
  if (seed == 0) seed = (uint64_t{1} << 44u) - 1;
  std::array<uint8_t, 4320> bits{};
  for (size_t n = 0; n < 44; ++n) bits[n] = (seed >> (43u - n)) & 1u;
  for (size_t n = 0; n < bits.size() - 44u; ++n) {
    bits[n + 44] = bits[n + 40] ^ bits[n + 35] ^ bits[n + 29] ^
                   bits[n + 24] ^ bits[n + 10] ^ bits[n];
  }
  return bits;
}
uint8_t reference_mask(const std::array<uint8_t, 4320>& bits,
                       size_t burst_position, size_t isch_first_dibit) {
  const size_t n = burst_position * 360u + 2u * (isch_first_dibit - 10u);
  return static_cast<uint8_t>(2u * bits[n] + bits[n + 1u]);
}
bool is_payload(size_t i, bool sync) {
  return i >= 21 && i != 57 && i != 142 && i < 179 &&
         (!sync || i < 89 || i >= 110);
}

void test_mask() {
  // External oracle: OP25 p25p2_lfsr, seed BEE12:345:678.
  // Freeze only independently observed output, not OP25 code/tables.
  constexpr char kOp25[] = "23323201020310111213201221112212";
  const auto op25_reference = reference_pn(0xbee12345678);
  for (size_t i = 0; i < sizeof(kOp25) - 1u; ++i) {
    CHECK(reference_mask(op25_reference, 0, i + 10u) == kOp25[i] - '0');
  }
  for (const auto key : {uint64_t{0}, uint64_t{1}, uint64_t{0xabcde345678},
                         uint64_t{0xfffffffffffull}}) {
    const ScramblerIdentity id{static_cast<uint32_t>(key >> 24),
                               static_cast<uint16_t>((key >> 12) & 4095u),
                               static_cast<uint16_t>(key & 4095u)};
    const auto ref = reference_pn(key);
    for (size_t pos = 0; pos < 12; ++pos) {
      for (const uint8_t duid : {0x00, 0x03, 0x06, 0x09, 0x0c, 0x0f}) {
        DibitBurst burst{};
        burst.fill(2);
        const bool scrambled = duid != 0xc && duid != 0xf;
        CHECK(descramble_outbound(burst, pos, duid, id));
        for (size_t i = 0; i < burst.size(); ++i) {
          const bool masked = scrambled && is_payload(i, duid == 0x09);
          CHECK(burst[i] == (masked ? (2u ^ reference_mask(ref, pos, i)) : 2u));
        }
      }
    }
  }
}

using Symbols = std::array<uint8_t, 45>;
// Synthetic codewords frozen from a separate polynomial-division fixture
// using the published octal generator coefficients and GF exp/log arithmetic.
// The second has fully recomputed RS parity but a deliberately incorrect CRC.
constexpr Symbols kValid{{
  0x08,0x00,0x12,0x11,0x30,0x36,0x3b,0x3f,0x05,0x10,0x00,0x11,0x02,
  0x2e,0x38,0x18,0x08,0x17,0x36,0x30,0x10,0x35,0x04,0x2d,0x14,0x04,
  0x21,0x06,0x00,0x3a,0x05,0x01,0x33,0x0d,0x00,0x34,0x3d,0x02,0x23,
  0x31,0x06,0x0d,0x31,0x10,0x0c
}};
constexpr Symbols kBadCrc{{
  0x08,0x00,0x12,0x11,0x30,0x36,0x3b,0x3f,0x05,0x10,0x00,0x11,0x02,
  0x2e,0x38,0x18,0x08,0x17,0x36,0x30,0x10,0x35,0x04,0x2d,0x14,0x05,
  0x37,0x2b,0x35,0x30,0x2c,0x36,0x10,0x07,0x16,0x29,0x2a,0x0f,0x1e,
  0x1c,0x24,0x3a,0x19,0x35,0x22
}};
constexpr FacchMac kExpected{{
  0x20,0x04,0x91,0xc3,0x6e,0xff,0x15,0x00,0x11,0x0a,0xee,0x18,0x21,
  0x7d,0xb0,0x43,0x51,0x2d
}};

DibitBurst facch(const Symbols& symbols, uint8_t duid, size_t pos) {
  const auto ref = reference_pn(0xabcde345678);
  DibitBurst burst{};
  // Payload starts after full ISCH and the FACCH's first DUID dibit.
  // Map the four S-OEMI ranges explicitly, independent of receiver iteration.
  size_t dibit = 0;
  for (const std::array<size_t, 2> range :
       {std::array<size_t, 2>{21, 57}, {58, 89}, {110, 142}, {143, 179}}) {
    for (size_t i = range[0]; i < range[1]; ++i) {
      const auto shift = 4 - 2 * (dibit % 3);
      burst[i] = static_cast<uint8_t>((symbols[dibit / 3] >> shift) & 3);
      if (duid == 0x09) burst[i] ^= reference_mask(ref, pos, i);
      ++dibit;
    }
  }
  CHECK(dibit == 135);
  const uint8_t codeword = duid == 0x09 ? 0x9a : 0xff;
  burst[20] = codeword >> 6;
  burst[57] = (codeword >> 4) & 3;
  burst[142] = (codeword >> 2) & 3;
  burst[179] = codeword & 3;
  return burst;
}

void test_facch() {
  constexpr ScramblerIdentity id{0xabcde, 0x345, 0x678};
  FacchMac output{};
  for (const uint8_t duid : {0x09, 0x0f}) {
    for (size_t pos = 0; pos < 12; ++pos) {
      const auto clean = facch(kValid, duid, pos);
      CHECK(check_outbound_facch(clean, pos, duid, id, output) == FacchStatus::verified);
      CHECK(output == kExpected);
      CHECK(check_outbound_facch(facch(kBadCrc, duid, pos), pos, duid, id, output) ==
            FacchStatus::crc_failed);
      CHECK(output == FacchMac{});
      for (size_t i = 0; i < clean.size(); ++i) {
        if (!is_payload(i, true)) continue;
        for (const uint8_t bit : {1, 2}) {
          auto changed = clean;
          changed[i] ^= bit;
          CHECK(check_outbound_facch(changed, pos, duid, id, output) == FacchStatus::rs_failed);
          CHECK(output == FacchMac{});
        }
      }
    }
  }
  const auto scrambled = facch(kValid, 0x09, 4);
  CHECK(check_outbound_facch(scrambled, 3, 0x09, id, output) == FacchStatus::rs_failed);
  CHECK(check_outbound_facch(scrambled, 4, 0x09, {0xabcde, 0x345, 0x679}, output) ==
        FacchStatus::rs_failed);
  CHECK(check_outbound_facch(scrambled, 4, 0x03, id, output) == FacchStatus::not_facch);
  CHECK(check_outbound_facch(scrambled, 12, 0x09, id, output) == FacchStatus::invalid_input);
  CHECK(output == FacchMac{});
}

void test_invalid() {
  constexpr ScramblerIdentity id{0xabcde, 0x345, 0x678};
  DibitBurst burst{};
  burst.fill(1);
  const auto valid = burst;
  CHECK(!descramble_outbound(burst, 12, 0, id));
  CHECK(!descramble_outbound(burst, 0, 1, id));
  CHECK(!descramble_outbound(burst, 0, 0, {0x100000, 0, 0}));
  CHECK(!descramble_outbound(burst, 0, 0, {0, 0x1000, 0}));
  CHECK(!descramble_outbound(burst, 0, 0, {0, 0, 0x1000}));
  CHECK(burst == valid);
  burst.back() = 4;
  const auto malformed = burst;
  CHECK(!descramble_outbound(burst, 0, 15, id));
  CHECK(burst == malformed);
}
}  // namespace

int main() {
  test_mask();
  test_facch();
  test_invalid();
  std::puts("P25 Phase II payload: all checks passed");
}
