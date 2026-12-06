#include "flex_decoder_core.hpp"
#include "pocsag_decoder_core.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

int g_failures = 0;
#define CHECK(cond)                                                              \
  do {                                                                           \
    if (!(cond)) {                                                               \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
      ++g_failures;                                                              \
    }                                                                            \
  } while (0)

uint32_t with_checksum(uint32_t data_upper_bits) {
  const uint32_t sum = ((data_upper_bits >> 4) + (data_upper_bits >> 8) +
                        (data_upper_bits >> 12) + (data_upper_bits >> 16)) &
                       0xFu;
  return (data_upper_bits & ~0xFu) | ((~sum) & 0xFu);
}

struct Capture {
  std::vector<orcsdr::pocsag::Message> msgs;
};

void on_msg(const orcsdr::pocsag::Message& m, void* ctx) {
  static_cast<Capture*>(ctx)->msgs.push_back(m);
}

void push_2fsk_word_bits(std::vector<float>& samples, uint64_t val, int nbits, uint16_t sps,
                         float amp, bool invert) {
  const float sign = invert ? -1.0f : 1.0f;
  for (int i = nbits - 1; i >= 0; --i) {
    const float sym = ((val >> i) & 1ULL) ? amp : -amp;
    for (uint16_t k = 0; k < sps; ++k) samples.push_back(sym * sign);
  }
}

void push_2fsk_lsb(std::vector<float>& samples, uint32_t val, int nbits, uint16_t sps,
                   float amp, bool invert) {
  const float sign = invert ? -1.0f : 1.0f;
  for (int i = 0; i < nbits; ++i) {
    const float sym = ((val >> i) & 1u) ? amp : -amp;
    for (uint16_t k = 0; k < sps; ++k) samples.push_back(sym * sign);
  }
}

void build_flex_frame(std::vector<float>& out, uint16_t sync_code, uint8_t levels, uint8_t phases,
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

void run_flex_mode_test(uint16_t sync_code, uint16_t expected_baud, uint8_t levels, uint8_t phases,
                        uint16_t sps, bool invert, const char* text, int pre_offset_samples = 0) {
  std::vector<float> samples;
  build_flex_frame(samples, sync_code, levels, phases, sps, 123456u, text, invert, pre_offset_samples);
  for (int i = 0; i < 400; ++i) samples.push_back(0.0f);

  orcsdr::pocsag::Decoder dec;
  Capture cap;
  for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);

  CHECK(cap.msgs.size() == 1);
  if (!cap.msgs.empty()) {
    CHECK(cap.msgs[0].is_flex);
    CHECK(cap.msgs[0].baud == expected_baud);
    CHECK(cap.msgs[0].capcode == 123456u);
    CHECK(cap.msgs[0].type == orcsdr::pocsag::MessageType::alpha);
    CHECK(!cap.msgs[0].incomplete);
    CHECK(cap.msgs[0].uncorrectable_words == 0);
    CHECK(std::strcmp(cap.msgs[0].text, text) == 0);
  }
  CHECK(dec.stats().is_flex);
  CHECK(dec.stats().batches_synced == 1);
  CHECK(dec.stats().codewords_uncorrectable == 0);
}

}  // namespace

int main() {
  // 1. BCH(31,21) + even parity tests
  {
    const uint32_t d = 0x15A3Cu;
    const uint32_t cw = orcsdr::flex::FlexDecoder::encode_codeword(d);
    uint32_t out = 0;
    CHECK(orcsdr::flex::FlexDecoder::correct_codeword(cw, &out) == 0 && out == d);
    CHECK(orcsdr::flex::FlexDecoder::correct_codeword(cw ^ (1u << 5), &out) == 1 && out == d);
    CHECK(orcsdr::flex::FlexDecoder::correct_codeword(cw ^ (1u << 3) ^ (1u << 27), &out) == 2 &&
          out == d);
    CHECK(orcsdr::flex::FlexDecoder::correct_codeword(cw ^ (1u << 1) ^ (1u << 9) ^ (1u << 22),
                                                      &out) < 0);
  }

  // 2. All 4 FLEX modes, normal & inverted polarity, plus half-symbol timing offset
  run_flex_mode_test(0x870Cu, 1600, 2, 1, 24, false, "FLEX1600");
  run_flex_mode_test(0x870Cu, 1600, 2, 1, 24, true, "INV1600");
  run_flex_mode_test(0xB068u, 3200, 4, 2, 24, false, "FLEX32_4");
  run_flex_mode_test(0xB068u, 3200, 4, 2, 24, false, "OFF32_4", 12);
  run_flex_mode_test(0x7B18u, 3200, 2, 2, 12, false, "FLEX32_2");
  run_flex_mode_test(0xDEA0u, 6400, 4, 4, 12, false, "FLEX6400");
  run_flex_mode_test(0xDEA0u, 6400, 4, 4, 12, true, "INV6400");

  // 3. Continuation fragment (frag == 0) keeps all 3 chars of Word 1, and numeric (vtype=3)
  // uses 3-bit length even when upper vector bits (17..20) are non-zero.
  {
    std::vector<float> samples;
    const float amp = 0.6f;
    push_2fsk_word_bits(samples, 0xAAAAAAAAULL, 32, 24, amp, false);
    const uint64_t sync64 = (static_cast<uint64_t>(0x870Cu ^ 0xFFFFu) << 48) |
                            (0x59395555ULL << 16) | 0x870Cu;
    push_2fsk_word_bits(samples, sync64, 64, 24, amp, false);
    push_2fsk_word_bits(samples, 0xA6C6ULL, 16, 24, amp, false);
    push_2fsk_lsb(samples, orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((1u << 4) | (5u << 8))), 32, 24, amp, false);
    for (uint16_t i = 0; i < 40; ++i) {
      const float sym = (i & 1u) ? amp : -amp;
      for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
    }
    uint32_t w[88]{};
    // 2 messages: addr 1,2 -> vec 3,4
    w[0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (3u << 10)));
    w[1] = orcsdr::flex::FlexDecoder::encode_codeword(111111u + 0x8000u);
    w[2] = orcsdr::flex::FlexDecoder::encode_codeword(222222u + 0x8000u);
    // Alpha continuation (frag=0 in bits 11..12, cont=0 in bit 10): start=5, len=3
    w[3] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((5u << 4) | (5u << 7) | (3u << 14)));
    const uint32_t b1 = static_cast<uint32_t>('A') | (static_cast<uint32_t>('B') << 7) |
                        (static_cast<uint32_t>('C') << 14);
    const uint32_t b2 = 0x03u;
    {
      const uint32_t ks = (b1 & 0xFFu) + ((b1 >> 8) & 0xFFu) + ((b1 >> 16) & 0x1Fu) +
                          (b2 & 0xFFu) + ((b2 >> 8) & 0xFFu) + ((b2 >> 16) & 0x1Fu);
      w[5] = orcsdr::flex::FlexDecoder::encode_codeword((~ks) & 0x3FFu);  // frag == 0, cont == 0
    }
    w[6] = orcsdr::flex::FlexDecoder::encode_codeword(b1);
    w[7] = orcsdr::flex::FlexDecoder::encode_codeword(b2);
    // Numeric (vtype=3): start=8, 3-bit len=1 (-> 2 words: w[8], w[9]), 2 header bits K5K4 + 9 digits "123456789" + space (0xC)
    // Pack 21-bit stream: bits 0..1 = K5K4, nibbles 1,2,3,4 in bits 2..17, low 3 bits of '5' in bits 18..20;
    // w[9]: bit 0 = MSB of '5', nibbles 6,7,8,9 in bits 1..16, nibble 0xC (space) in bits 17..20.
    const uint32_t n0_payload = (1u << 2) | (2u << 6) | (3u << 10) | (4u << 14) | ((5u & 0x7u) << 18);
    const uint32_t n1 = ((5u >> 3) & 0x1u) | (6u << 1) | (7u << 5) | (8u << 9) | (9u << 13) | (0xCu << 17);
    const uint32_t nks = ((n0_payload & 0xFFu) + ((n0_payload >> 8) & 0xFFu) + ((n0_payload >> 16) & 0x1Fu) +
                          (n1 & 0xFFu) + ((n1 >> 8) & 0xFFu) + ((n1 >> 16) & 0x1Fu)) & 0xFFu;
    const uint32_t nk6 = (~((nks & 0x3Fu) + (nks >> 6))) & 0x3Fu;
    w[4] = orcsdr::flex::FlexDecoder::encode_codeword(
        with_checksum((3u << 4) | (8u << 7) | (1u << 14) | ((nk6 & 0xFu) << 17)));
    w[8] = orcsdr::flex::FlexDecoder::encode_codeword(n0_payload | ((nk6 >> 4) & 0x3u));
    w[9] = orcsdr::flex::FlexDecoder::encode_codeword(n1);
    for (int i = 10; i < 88; ++i) w[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
    for (int blk = 0; blk < 11; ++blk) {
      for (int bit_k = 0; bit_k < 256; ++bit_k) {
        const float sym = ((w[blk * 8 + (bit_k & 7)] >> (bit_k >> 3)) & 1u) ? amp : -amp;
        for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
      }
    }
    for (int i = 0; i < 400; ++i) samples.push_back(0.0f);
    orcsdr::pocsag::Decoder dec;
    Capture cap;
    for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
    CHECK(cap.msgs.size() == 2);
    if (cap.msgs.size() == 2) {
      CHECK(cap.msgs[0].type == orcsdr::pocsag::MessageType::alpha);
      CHECK(cap.msgs[0].incomplete);
      CHECK(cap.msgs[0].uncorrectable_words == 0);
      CHECK(std::strcmp(cap.msgs[0].text, "ABC") == 0);
      CHECK(cap.msgs[1].type == orcsdr::pocsag::MessageType::numeric);
      CHECK(cap.msgs[1].uncorrectable_words == 0);
      CHECK(std::strcmp(cap.msgs[1].text, "123456789") == 0);
    }
  }

  // 3b. Long address (Set 1-2, header in Vy) + temp group short address (0x1F7800) + K/S failure checks
  {
    std::vector<float> samples;
    const float amp = 0.6f;
    push_2fsk_word_bits(samples, 0xAAAAAAAAULL, 32, 24, amp, false);
    const uint64_t sync64 = (static_cast<uint64_t>(0x870Cu ^ 0xFFFFu) << 48) |
                            (0x59395555ULL << 16) | 0x870Cu;
    push_2fsk_word_bits(samples, sync64, 64, 24, amp, false);
    push_2fsk_word_bits(samples, 0xA6C6ULL, 16, 24, amp, false);
    push_2fsk_lsb(samples, orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((2u << 4) | (6u << 8))), 32, 24, amp, false);
    for (uint16_t i = 0; i < 40; ++i) {
      const float sym = (i & 1u) ? amp : -amp;
      for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
    }
    uint32_t w[88]{};
    // addr_start=1, vec_start=4 -> addr words at 1..2 (long), 3 (temp group); vec at 4..6 (Vy at 5!)
    w[0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (4u << 10)));
    const uint32_t la1 = 100u;         // LA1: 1..32768
    const uint32_t la2 = 2097150u;     // LA2: 2064383..2097150 (2097151-la2 = 1)
    const uint64_t expected_long_cc = 100ULL + 1ULL * 32768ULL + 2068480ULL;
    w[1] = orcsdr::flex::FlexDecoder::encode_codeword(la1);
    w[2] = orcsdr::flex::FlexDecoder::encode_codeword(la2);
    w[3] = orcsdr::flex::FlexDecoder::encode_codeword(0x1F7800u);  // Temp group 0 (capcode 2029568)
    // Vector for long addr at vec_idx=4, Vy header at vec_idx+1=5: body at 7..8 (2 words), total len=3 (hdr+2)
    w[4] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((5u << 4) | (7u << 7) | (3u << 14)));
    {
      const uint32_t c0 = 'H', c1 = 'I';
      const uint32_t b1 = static_cast<uint32_t>('!') | (0x03u << 7);
      const uint32_t sig = (~(c0 + c1 + '!')) & 0x7Fu;
      const uint32_t b0 = sig | (c0 << 7) | (c1 << 14);
      const uint32_t hdr_u = (3u << 11) | (1u << 10);  // frag=3, cont=1 (incomplete initial fragment)
      const uint32_t ks = (hdr_u & 0xFFu) + ((hdr_u >> 8) & 0xFFu) + ((hdr_u >> 16) & 0x1Fu) +
                          (b0 & 0xFFu) + ((b0 >> 8) & 0xFFu) + ((b0 >> 16) & 0x1Fu) +
                          (b1 & 0xFFu) + ((b1 >> 8) & 0xFFu) + ((b1 >> 16) & 0x1Fu);
      w[5] = orcsdr::flex::FlexDecoder::encode_codeword(hdr_u | ((~ks) & 0x3FFu));
      w[7] = orcsdr::flex::FlexDecoder::encode_codeword(b0);
      w[8] = orcsdr::flex::FlexDecoder::encode_codeword(b1);
    }
    // Vector for temp group at vec_idx = 4 + (3 - 1) = 6: short addr alpha at 9..11, intentionally bad S signature
    w[6] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((5u << 4) | (9u << 7) | (3u << 14)));
    {
      const uint32_t hdr_u = (3u << 11);  // frag=3, cont=0
      const uint32_t b0 = 0x00u | (static_cast<uint32_t>('O') << 7) | (static_cast<uint32_t>('K') << 14);
      const uint32_t b1 = 0x03u;
      const uint32_t ks = (hdr_u & 0xFFu) + ((hdr_u >> 8) & 0xFFu) + ((hdr_u >> 16) & 0x1Fu) +
                          (b0 & 0xFFu) + ((b0 >> 8) & 0xFFu) + ((b0 >> 16) & 0x1Fu) +
                          (b1 & 0xFFu) + ((b1 >> 8) & 0xFFu) + ((b1 >> 16) & 0x1Fu);
      w[9] = orcsdr::flex::FlexDecoder::encode_codeword(hdr_u | ((~ks) & 0x3FFu));
      w[10] = orcsdr::flex::FlexDecoder::encode_codeword(b0);
      w[11] = orcsdr::flex::FlexDecoder::encode_codeword(b1);
    }
    for (int i = 12; i < 88; ++i) w[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
    for (int blk = 0; blk < 11; ++blk) {
      for (int bit_k = 0; bit_k < 256; ++bit_k) {
        const float sym = ((w[blk * 8 + (bit_k & 7)] >> (bit_k >> 3)) & 1u) ? amp : -amp;
        for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
      }
    }
    for (int i = 0; i < 400; ++i) samples.push_back(0.0f);
    orcsdr::pocsag::Decoder dec;
    Capture cap;
    for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
    CHECK(cap.msgs.size() == 2);
    if (cap.msgs.size() == 2) {
      CHECK(cap.msgs[0].capcode == static_cast<uint32_t>(expected_long_cc));
      CHECK(cap.msgs[0].incomplete);
      CHECK(cap.msgs[0].uncorrectable_words == 0);
      CHECK(std::strcmp(cap.msgs[0].text, "HI!") == 0);
      CHECK(cap.msgs[1].capcode == (0x1F7800u - 0x8000u));
      CHECK(cap.msgs[1].uncorrectable_words > 0);  // bad S signature caught
      CHECK(std::strcmp(cap.msgs[1].text, "OK") == 0);
    }
  }

  // 4. Noise-only produces 0 FLEX locks and 0 messages
  {
    orcsdr::pocsag::Decoder dec;
    Capture cap;
    uint32_t rng = 0x12345678u;
    for (int i = 0; i < 38400 * 2; ++i) {
      rng = rng * 1664525u + 1013904223u;
      const float s = (static_cast<int32_t>(rng >> 16) - 32768) / 32768.0f * 0.25f;
      dec.process_discriminator_sample(s, on_msg, &cap);
    }
    CHECK(cap.msgs.empty());
    CHECK(dec.stats().batches_synced == 0);
  }

  if (g_failures != 0) {
    std::fprintf(stderr, "FLEX_DECODER_TESTS FAILED (%d failures)\n", g_failures);
    return 1;
  }
  std::printf("FLEX_DECODER_TESTS PASS\n");
  return 0;
}
