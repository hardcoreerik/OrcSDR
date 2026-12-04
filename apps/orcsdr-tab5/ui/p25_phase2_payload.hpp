#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace orcsdr::p25phase2::payload {

// An outbound normalized, ISCH-first receiver window. Its first 20 dibits
// are ISCH; the last 160 carry the body and its DUID (20/57/142/179).
using DibitBurst = std::array<uint8_t, 180>;

struct ScramblerIdentity {
  uint32_t wacn;       // 20 bits
  uint16_t system_id;  // 12 bits
  uint16_t color_code; // 12 bits; Phase I control-channel NAC when applicable
};

// FACCH contains 18 information octets followed by a 12-bit CRC.
using FacchMac = std::array<uint8_t, 18>;
enum class FacchStatus : uint8_t { invalid_input, not_facch, rs_failed, crc_failed, verified };

namespace detail {
constexpr uint64_t kRegisterMask = (uint64_t{1} << 44u) - 1u;

inline bool valid_identity(ScramblerIdentity id) {
  return id.wacn <= 0xfffffu && id.system_id <= 0xfffu && id.color_code <= 0xfffu;
}

inline bool valid_dibits(const DibitBurst& burst) {
  for (const uint8_t dibit : burst) if (dibit > 3) return false;
  return true;
}

// TIA-102.BBAC-1 7.3, Eq. 4/5 and Fig. 7-2: external-feedback register.
inline uint8_t pn_bit(uint64_t& s) {
  const auto out = static_cast<uint8_t>(s >> 43u);
  const uint64_t feedback =
      ((s >> 43u) ^ (s >> 33u) ^ (s >> 19u) ^ (s >> 14u) ^ (s >> 8u) ^ (s >> 3u)) & 1u;
  s = ((s << 1u) & kRegisterMask) | feedback;
  return out;
}

constexpr bool body_info(std::size_t i, bool facch) {
  // BBAC-1 E.6-E.9: leave DUID, ISCH and the FACCH's mid-burst sync intact.
  // Annex E indexes begin at the second half of ISCH, 10 dibits later.
  // The central FACCH synchronization field is 21 dibits (89..109).
  return i > 20 && i < 179 && i != 57 && i != 142 &&
         (!facch || i < 89 || i >= 110);
}

// TIA-102.BBAC-A Annex D, GF(2^6), primitive polynomial x^6 + x + 1.
constexpr uint8_t gf64_mul(uint8_t lhs, uint8_t rhs) {
  unsigned a = lhs;
  unsigned b = rhs;
  unsigned p = 0;
  while (b != 0) {
    if ((b & 1u) != 0) p ^= a;
    b >>= 1u;
    a <<= 1u;
    if ((a & 64u) != 0) a ^= 0x43u;
  }
  return static_cast<uint8_t>(p);
}

constexpr auto rs_generator() {
  // Construct the Annex D Eq. 5 polynomial rather than storing a table.
  std::array<uint8_t, 29> g{};
  g[0] = 1;
  uint8_t alpha = 1;
  for (std::size_t degree = 1; degree < g.size(); ++degree) {
    alpha = gf64_mul(alpha, 2);
    for (std::size_t j = degree; j > 0; --j) g[j] ^= gf64_mul(g[j - 1], alpha);
  }
  return g;
}
constexpr auto kRsGenerator = rs_generator();
static_assert(kRsGenerator[1] == 026 && kRsGenerator[28] == 034,
              "TIA-102.BBAC-A Annex D generator mismatch");

inline bool check_rs(const std::array<uint8_t, 45>& hexbits) {
  // S-OEMI is a (45,26,20) derivative of the (63,35,29) mother code.
  // The nine leading information symbols are shortened (known zero);
  // the nine trailing parity symbols are punctured. Divide the systematic
  // information followed by zeros and compare ONLY transmitted parity.
  std::array<uint8_t, 54> remainder{};
  for (std::size_t i = 0; i < 26; ++i) remainder[i] = hexbits[i];
  for (std::size_t i = 0; i < 26; ++i) {
    const uint8_t coefficient = remainder[i];
    if (coefficient == 0) continue;
    for (std::size_t j = 1; j < kRsGenerator.size(); ++j) {
      remainder[i + j] ^= gf64_mul(coefficient, kRsGenerator[j]);
    }
  }
  for (std::size_t i = 26; i < hexbits.size(); ++i) {
    if (hexbits[i] != remainder[i]) return false;
  }
  return true;
}

// TIA-102.BBAD-A 4.6: 0x897 without its leading term, inverted remainder.
inline uint16_t mac_crc(const FacchMac& mac) {
  uint16_t remainder = 0;
  for (const uint8_t octet : mac) {
    for (int bit = 7; bit >= 0; --bit) {
      const bool feedback = (((remainder >> 11u) ^ (octet >> bit)) & 1u) != 0;
      remainder = static_cast<uint16_t>((remainder << 1u) & 0xfffu);
      if (feedback) remainder ^= 0x897u;
    }
  }
  return remainder ^ 0xfffu;
}
}  // namespace detail

// Caller supplies a trusted outbound superframe position [0, 11] and a
// validated 4-bit DUID value. No guessing between identities/positions.
// Unknown DUID or invalid input rejects without mutation. Unscrambled bursts
// pass through unchanged; only scrambled types need the identity. PN44 is
// air-interface whitening, not encryption or evidence of clear voice.
inline bool descramble_outbound(DibitBurst& burst, std::size_t burst_position,
                                uint8_t duid, ScramblerIdentity identity) {
  if (burst_position >= 12 || !detail::valid_dibits(burst)) return false;
  if (duid == 0x0c || duid == 0x0d || duid == 0x0f) return true;
  if (duid != 0 && duid != 3 && duid != 6 && duid != 9) return false;
  if (!detail::valid_identity(identity)) return false;

  const auto seed = (uint64_t{identity.wacn} << 24u) |
                    (uint64_t{identity.system_id} << 12u) | identity.color_code;
  uint64_t reg = seed == 0 ? detail::kRegisterMask : seed;

  // TIA-102.BBAC-1 Fig. 7-5: PN bit 0 begins halfway into the leading
  // ISCH. Leave that ISCH untouched; skip from superframe start to the
  // payload window, then advance even through unmasked DUID/sync.
  const std::size_t start = burst_position * 360u + 22u;
  for (std::size_t n = 0; n < start; ++n) (void)detail::pn_bit(reg);
  for (std::size_t i = 21; i < 179; ++i) {
    const auto high = detail::pn_bit(reg);
    const auto low = detail::pn_bit(reg);
    if (detail::body_info(i, duid == 9)) burst[i] ^= (high << 1u) | low;
  }
  return true;
}

// Detection-only strict integrity gate. No error correction, MAC opcode
// interpretation, voice policy, vocoder, encryption processing or audio.
// Pass raw received burst, not one already passed through PN44.
inline FacchStatus check_outbound_facch(const DibitBurst& received,
                                        std::size_t burst_position, uint8_t duid,
                                        ScramblerIdentity identity, FacchMac& mac) {
  mac = {};
  if (duid != 9 && duid != 15) return FacchStatus::not_facch;
  auto burst = received;
  if (!descramble_outbound(burst, burst_position, duid, identity)) {
    return FacchStatus::invalid_input;
  }

  std::array<uint8_t, 45> hexbits{};
  std::size_t n = 0;
  for (std::size_t i = 21; i < 179; ++i) {
    if (!detail::body_info(i, true)) continue;
    hexbits[n / 3] = static_cast<uint8_t>((hexbits[n / 3] << 2u) | burst[i]);
    ++n;
  }
  if (n != 135 || !detail::check_rs(hexbits)) return FacchStatus::rs_failed;

  // Each four consecutive hexbits becomes three octets; 24 of the 26
  // information hexbits are payload, the other two form the CRC field.
  FacchMac candidate{};
  for (std::size_t i = 0; i < 6; ++i) {
    const uint32_t word = (uint32_t{hexbits[4 * i]} << 18u) |
                          (uint32_t{hexbits[4 * i + 1]} << 12u) |
                          (uint32_t{hexbits[4 * i + 2]} << 6u) |
                          hexbits[4 * i + 3];
    candidate[3 * i] = static_cast<uint8_t>(word >> 16u);
    candidate[3 * i + 1] = static_cast<uint8_t>(word >> 8u);
    candidate[3 * i + 2] = static_cast<uint8_t>(word);
  }
  const auto crc = static_cast<uint16_t>((hexbits[24] << 6u) | hexbits[25]);
  if (detail::mac_crc(candidate) != crc) return FacchStatus::crc_failed;
  mac = candidate;
  return FacchStatus::verified;
}
}  // namespace orcsdr::p25phase2::payload
