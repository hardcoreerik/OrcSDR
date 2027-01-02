#pragma once
// TEST ONLY: synthetic FLEX frames as 38.4 kS/s discriminator samples (flex_decoder_tests, ermes_decoder_tests).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "flex_decoder_core.hpp"

inline uint32_t with_checksum(uint32_t data_upper_bits) {
  const uint32_t sum = (((data_upper_bits >> 4) & 0xFu) + ((data_upper_bits >> 8) & 0xFu) +
                        ((data_upper_bits >> 12) & 0xFu) + ((data_upper_bits >> 16) & 0xFu) +
                        ((data_upper_bits >> 20) & 0x1u)) &
                       0xFu;
  return (data_upper_bits & ~0xFu) | ((~sum) & 0xFu);
}

inline void push_2fsk_word_bits(std::vector<float>& samples, uint64_t val, int nbits, uint16_t sps,
                         float amp, bool invert) {
  const float sign = invert ? -1.0f : 1.0f;
  for (int i = nbits - 1; i >= 0; --i) {
    const float sym = ((val >> i) & 1ULL) ? amp : -amp;
    for (uint16_t k = 0; k < sps; ++k) samples.push_back(sym * sign);
  }
}

inline void push_2fsk_lsb(std::vector<float>& samples, uint32_t val, int nbits, uint16_t sps,
                   float amp, bool invert) {
  const float sign = invert ? -1.0f : 1.0f;
  for (int i = 0; i < nbits; ++i) {
    const float sym = ((val >> i) & 1u) ? amp : -amp;
    for (uint16_t k = 0; k < sps; ++k) samples.push_back(sym * sign);
  }
}

inline void build_flex_frame(std::vector<float>& out, uint16_t sync_code, uint8_t levels, uint8_t phases,
                      uint16_t sps, uint32_t capcode_short, const char* alpha_text, bool invert,
                      int pre_offset_samples = 0) {
  const float amp = 0.6f;
  for (int i = 0; i < pre_offset_samples; ++i) out.push_back(invert ? amp : -amp);
  // Preamble: 32 alternating bits at 1600 bps (24 sps)
  push_2fsk_word_bits(out, 0xAAAAAAAAULL, 32, 24, amp, invert);
  // Sync1 core (64b: ~A1 | 0x5939 | 0x5555 | A1) + A2 (0xA6C6) at 1600 bps (24 sps)
  const uint64_t sync64 = (static_cast<uint64_t>(sync_code ^ 0xFFFFu) << 48) |
                          (0x59395555ULL << 16) |
                          static_cast<uint64_t>(sync_code);
  push_2fsk_word_bits(out, sync64, 64, 24, amp, invert);
  push_2fsk_word_bits(out, 0xA6C6ULL, 16, 24, amp, invert);
  // FIW: cycle 3, frame 42
  const uint32_t fiw_data = with_checksum((3u << 4) | (42u << 8));
  push_2fsk_lsb(out, orcsdr::flex::FlexDecoder::encode_codeword(fiw_data), 32, 24, amp, invert);
  // Sync2: 40 symbols @ 24 sps or 80 symbols @ 12 sps
  const uint16_t sync2_syms = (sps == 24) ? 40u : 80u;
  for (uint16_t i = 0; i < sync2_syms; ++i) {
    const float sym = (i & 1u) ? amp : -amp;
    for (uint16_t k = 0; k < sps; ++k) out.push_back(sym * (invert ? -1.0f : 1.0f));
  }

  // Prepare Phase 0..phases-1 words (88 words/phase)
  uint32_t words[4][88]{};
  // BIW: addr_start=1 ((0)+1), vec_start=2 (field=2)
  words[0][0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (2u << 10)));
  // Short address
  words[0][1] = orcsdr::flex::FlexDecoder::encode_codeword(capcode_short + 0x8000u);
  // Alpha vector: type=5, start=3, len=5
  const uint32_t mw_start = 3, mw_len = 5;
  words[0][2] = orcsdr::flex::FlexDecoder::encode_codeword(
      with_checksum((5u << 4) | (mw_start << 7) | (mw_len << 14)));
  // Alpha header word 0: initial fragment (frag == 3 in bits 11..12, cont == 0 in bit 10)
  uint32_t hdr_upper = (3u << 11);
  // Word 1 (words[0][4]): bits 0..6 = 7-bit signature S, bits 7..20 = first 2 chars.
  // Words 2..4 (words[0][5..7]): remaining chars packed 3 per word.
  char padded[12]{};
  std::snprintf(padded, sizeof(padded), "%s", alpha_text);
  const size_t slen = std::strlen(padded);
  padded[slen] = 0x03;  // ETX
  uint32_t body_raw[4]{};
  {
    const uint32_t c0 = static_cast<uint8_t>(padded[0]);
    const uint32_t c1 = (1u <= slen) ? static_cast<uint8_t>(padded[1]) : 0u;
    uint32_t sig_sum = (c0 & 0x7Fu) + ((1u <= slen) ? (c1 & 0x7Fu) : 0u);
    for (uint8_t wi = 0; wi < 3; ++wi) {
      uint32_t d = 0;
      for (int c = 0; c < 3; ++c) {
        const size_t idx = 2u + wi * 3u + static_cast<size_t>(c);
        const uint8_t ch = (idx <= slen) ? static_cast<uint8_t>(padded[idx]) : 0x00u;
        if (ch != 0x03u) sig_sum += (ch & 0x7Fu);
        d |= (static_cast<uint32_t>(ch & 0x7Fu) << (c * 7));
      }
      body_raw[1 + wi] = d;
    }
    const uint32_t sig = (~sig_sum) & 0x7Fu;
    body_raw[0] = sig | ((c0 & 0x7Fu) << 7) | ((c1 & 0x7Fu) << 14);
  }
  {
    uint32_t k_sum = (hdr_upper & 0xFFu) + ((hdr_upper >> 8) & 0xFFu) + ((hdr_upper >> 16) & 0x1Fu);
    for (int i = 0; i < 4; ++i) {
      k_sum += (body_raw[i] & 0xFFu) + ((body_raw[i] >> 8) & 0xFFu) + ((body_raw[i] >> 16) & 0x1Fu);
    }
    words[0][3] = orcsdr::flex::FlexDecoder::encode_codeword(hdr_upper | ((~k_sum) & 0x3FFu));
    for (int i = 0; i < 4; ++i) words[0][4 + i] = orcsdr::flex::FlexDecoder::encode_codeword(body_raw[i]);
  }
  for (uint8_t p = 0; p < phases; ++p) {
    for (uint8_t i = (p == 0 ? 8 : 0); i < 88; ++i) {
      words[p][i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
    }
    if (p > 0) {
      // Valid empty BIW on extra phases (addr_start=1, vec_start=1)
      words[p][0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (1u << 10)));
    }
  }

  // Transmit 11 interleaved blocks (8 codewords x 32 bits = 256 bits/block/phase)
  const float sign = invert ? -1.0f : 1.0f;
  auto level4_amp = [&](uint8_t msb, uint8_t lsb) -> float {
    if (msb == 0 && lsb == 0) return -amp;
    if (msb == 0 && lsb == 1) return -amp * 0.3333f;
    if (msb == 1 && lsb == 1) return amp * 0.3333f;
    return amp;
  };
  for (int blk = 0; blk < 11; ++blk) {
    for (int bit_k = 0; bit_k < 256; ++bit_k) {
      const int w = blk * 8 + (bit_k & 7);
      const int b = bit_k >> 3;
      if (levels == 2) {
        if (phases == 1) {
          const float sym = ((words[0][w] >> b) & 1u) ? amp : -amp;
          for (uint16_t k = 0; k < sps; ++k) out.push_back(sym * sign);
        } else {
          for (int p = 0; p < 2; ++p) {
            const float sym = ((words[p][w] >> b) & 1u) ? amp : -amp;
            for (uint16_t k = 0; k < sps; ++k) out.push_back(sym * sign);
          }
        }
      } else {
        if (phases == 2) {
          const uint8_t msb = static_cast<uint8_t>((words[0][w] >> b) & 1u);
          const uint8_t lsb = static_cast<uint8_t>((words[1][w] >> b) & 1u);
          const float sym = level4_amp(msb, lsb);
          for (uint16_t k = 0; k < sps; ++k) out.push_back(sym * sign);
        } else {
          for (int pair = 0; pair < 2; ++pair) {
            const uint8_t msb = static_cast<uint8_t>((words[pair * 2][w] >> b) & 1u);
            const uint8_t lsb = static_cast<uint8_t>((words[pair * 2 + 1][w] >> b) & 1u);
            const float sym = level4_amp(msb, lsb);
            for (uint16_t k = 0; k < sps; ++k) out.push_back(sym * sign);
          }
        }
      }
    }
  }
}
