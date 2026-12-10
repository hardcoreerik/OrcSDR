#pragma once
// Synthetic Phase II slots for the host tests: an encoder written apart from the decoder. Include after a CHECK macro.
#include <cstdint>
#include <cstring>

#include "p25p2_mac.hpp"

namespace p25p2_synth {

using namespace orcsdr::p25p2;

constexpr uint32_t kWacn = 0x12345;
constexpr uint16_t kSystem = 0x678, kNac = 0x9AB;
inline uint32_t random_state = 99;
inline uint32_t random_value() { random_state = random_state * 1103515245u + 12345u; return random_state >> 16; }

// ---- an encoder independent of the decoder: polynomial division over GF(64) ----
inline uint8_t gf_mul(uint8_t a, uint8_t b) {
  uint8_t r = 0;
  while (b) {
    if (b & 1u) r ^= a;
    a = static_cast<uint8_t>(a << 1);
    if (a & 0x40u) a ^= 0x43u;
    b >>= 1;
  }
  return r;
}
inline void rs_encode(uint8_t* word) {  // word[0..34] information, word[35..62] receives parity
  uint8_t generator[29] = {1};
  uint8_t root = 1;
  for (int i = 1; i <= 28; ++i) {
    root = gf_mul(root, 2);
    for (int j = i; j > 0; --j) generator[j] ^= gf_mul(generator[j - 1], root);
  }
  uint8_t remainder[28] = {};
  for (int i = 0; i < 35; ++i) {
    const uint8_t factor = word[i] ^ remainder[0];
    std::memmove(remainder, remainder + 1, 27);
    remainder[27] = 0;
    for (int j = 0; j < 28; ++j) remainder[j] ^= gf_mul(factor, generator[j + 1]);
  }
  std::memcpy(word + 35, remainder, 28);
}

inline void put_bit(Slot& s, size_t j, uint8_t v) {
  const unsigned shift = j % 2 == 0 ? 1 : 0;
  uint8_t& d = s.dibits[20 + j / 2];
  d = static_cast<uint8_t>((d & ~(1u << shift)) | (v << shift));
}

inline Slot blank_slot(uint8_t duid, uint32_t index) {
  Slot s{};
  for (size_t i = 0; i < kSlotDibits; ++i) {
    s.dibits[i] = static_cast<uint8_t>(random_value() & 3u);
    s.soft_high[i] = s.soft_low[i] = 200;
  }
  s.duid = duid;
  s.duid_valid = true;
  s.start_symbol = 1000 + index * 180;
  s.generation = 1;
  s.corroborated = true;
  return s;
}

// A FACCH or SACCH slot carrying `mac` (18 or 21 bytes), scrambled for `position` unless position is negative.
inline Slot acch_slot(AcchKind kind, const uint8_t* mac, int position, uint32_t index, const Scrambler& scrambler) {
  const bool facch = kind == AcchKind::facch;
  Slot s = blank_slot(static_cast<uint8_t>(position < 0 ? (facch ? 15 : 12) : (facch ? 9 : 3)), index);
  const size_t data_bits = facch ? 144 : 168;
  uint8_t bits[180] = {};
  for (size_t i = 0; i < data_bits; ++i) bits[i] = static_cast<uint8_t>((mac[i / 8] >> (7 - i % 8)) & 1u);
  const uint16_t crc = mac_crc(bits, data_bits, 12);
  for (size_t i = 0; i < 12; ++i) bits[data_bits + i] = static_cast<uint8_t>((crc >> (11 - i)) & 1u);
  uint8_t word[63] = {};
  const int first = facch ? 9 : 5, received = facch ? 45 : 52;
  for (size_t i = 0; i < data_bits + 12; ++i) word[first + i / 6] = static_cast<uint8_t>((word[first + i / 6] << 1) | bits[i]);
  rs_encode(word);
  static const int kFacch[][2] = {{2, 74}, {76, 138}, {180, 244}, {246, 318}};
  static const int kSacch[][2] = {{2, 74}, {76, 244}, {246, 318}};
  int bit = 0;
  for (int r = 0; r < (facch ? 4 : 3); ++r) {
    const int* range = facch ? kFacch[r] : kSacch[r];
    for (int j = range[0]; j < range[1]; ++j, ++bit) {
      uint8_t v = static_cast<uint8_t>((word[first + bit / 6] >> (5 - bit % 6)) & 1u);
      if (position >= 0) v ^= scrambler.mask(static_cast<size_t>(position), static_cast<size_t>(j));
      put_bit(s, static_cast<size_t>(j), v);
    }
  }
  CHECK(bit == received * 6);
  s.has_sync = position >= 0 && position % 4 >= 2;
  return s;
}

// A 4V or 2V of one voice group; `sync_word` is the group's encoded encryption sync (indexes 19..62).
inline Slot voice_slot(bool four, int part, const uint8_t* sync_word, int position, uint32_t index, const Scrambler& scrambler) {
  Slot s = blank_slot(four ? 0 : 6, index);
  auto put = [&](size_t j, uint8_t v) { put_bit(s, j, static_cast<uint8_t>(v ^ scrambler.mask(static_cast<size_t>(position), j))); };
  if (four) {
    for (size_t i = 0; i < 24; ++i) {
      const size_t at = static_cast<size_t>(part) * 24 + i;
      put(148 + i, static_cast<uint8_t>((sync_word[19 + at / 6] >> (5 - at % 6)) & 1u));
    }
  } else {
    size_t bit = 0;
    for (size_t j = 148; j < 318; ++j) {
      if (j == 244 || j == 245) continue;
      put(j, static_cast<uint8_t>((sync_word[35 + bit / 6] >> (5 - bit % 6)) & 1u));
      ++bit;
    }
  }
  s.has_sync = position % 4 >= 2;
  return s;
}

inline void encode_sync(uint8_t algorithm, uint16_t key, uint8_t* word) {
  uint8_t bytes[12] = {algorithm, static_cast<uint8_t>(key >> 8), static_cast<uint8_t>(key), 1, 2, 3, 4, 5, 6, 7, 8, 9};
  std::memset(word, 0, 63);
  for (size_t i = 0; i < 96; ++i) word[19 + i / 6] = static_cast<uint8_t>((word[19 + i / 6] << 1) | ((bytes[i / 8] >> (7 - i % 8)) & 1u));
  rs_encode(word);
}

inline void ptt(uint8_t* mac, uint8_t algorithm, uint16_t group) {
  std::memset(mac, 0, 23);
  mac[0] = 1u << 5;
  mac[10] = algorithm;
  mac[15] = 7;
  mac[16] = static_cast<uint8_t>(group >> 8);
  mac[17] = static_cast<uint8_t>(group);
}

}  // namespace p25p2_synth
