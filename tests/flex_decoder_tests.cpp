#include "flex_decoder_core.hpp"
#include "pocsag_decoder_core.hpp"
#include "pocsag_keys.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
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
  const uint32_t sum = (((data_upper_bits >> 4) & 0xFu) + ((data_upper_bits >> 8) & 0xFu) +
                        ((data_upper_bits >> 12) & 0xFu) + ((data_upper_bits >> 16) & 0xFu) +
                        ((data_upper_bits >> 20) & 0x1u)) &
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

  // 3b. Long address (Set 1-2, header in Vy) 2-frame fragment reassembly + temp group bad-S check
  {
    auto push_raw_1600 = [&](std::vector<float>& out, uint8_t frame_no, const uint32_t w[88]) {
      const float amp = 0.6f;
      push_2fsk_word_bits(out, 0xAAAAAAAAULL, 32, 24, amp, false);
      const uint64_t sync64 = (static_cast<uint64_t>(0x870Cu ^ 0xFFFFu) << 48) |
                              (0x59395555ULL << 16) | 0x870Cu;
      push_2fsk_word_bits(out, sync64, 64, 24, amp, false);
      push_2fsk_word_bits(out, 0xA6C6ULL, 16, 24, amp, false);
      push_2fsk_lsb(out, orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((2u << 4) | (static_cast<uint32_t>(frame_no) << 8))),
                    32, 24, amp, false);
      for (uint16_t i = 0; i < 40; ++i) {
        const float sym = (i & 1u) ? amp : -amp;
        for (uint16_t k = 0; k < 24; ++k) out.push_back(sym);
      }
      for (int blk = 0; blk < 11; ++blk) {
        for (int bit_k = 0; bit_k < 256; ++bit_k) {
          const float sym = ((w[blk * 8 + (bit_k & 7)] >> (bit_k >> 3)) & 1u) ? amp : -amp;
          for (uint16_t k = 0; k < 24; ++k) out.push_back(sym);
        }
      }
      for (int i = 0; i < 400; ++i) out.push_back(0.0f);
    };

    auto pack_alpha_words = [](const char* s, bool with_sig, uint32_t sig_val, uint32_t* out_words) -> uint8_t {
      const size_t slen = std::strlen(s);
      size_t idx = 0;
      uint8_t nwords = 0;
      if (with_sig) {
        const uint8_t c0 = (idx < slen) ? static_cast<uint8_t>(s[idx++]) : 0x03u;
        const uint8_t c1 = (idx < slen) ? static_cast<uint8_t>(s[idx++]) : (idx == slen ? (idx++, 0x03u) : 0x00u);
        out_words[nwords++] = (sig_val & 0x7Fu) | (static_cast<uint32_t>(c0 & 0x7Fu) << 7) |
                              (static_cast<uint32_t>(c1 & 0x7Fu) << 14);
      }
      while (idx <= slen) {
        uint32_t d = 0;
        for (int c = 0; c < 3; ++c) {
          uint8_t ch = 0x00u;
          if (idx < slen) ch = static_cast<uint8_t>(s[idx++]);
          else if (idx == slen) { ch = 0x03u; ++idx; }
          d |= (static_cast<uint32_t>(ch & 0x7Fu) << (c * 7));
        }
        out_words[nwords++] = d;
      }
      return nwords;
    };

    const uint32_t la1 = 100u;
    const uint32_t la2 = 2097150u;
    const uint64_t expected_long_cc = 100ULL + 1ULL * 32768ULL + 2068480ULL;
    const char* part1 = "rapid response room 438, ";
    const char* part2 = "south tower.";
    uint32_t combined_sig_sum = 0;
    for (const char* p = part1; *p; ++p) combined_sig_sum += static_cast<uint8_t>(*p);
    for (const char* p = part2; *p; ++p) combined_sig_sum += static_cast<uint8_t>(*p);
    const uint32_t combined_sig = (~combined_sig_sum) & 0x7Fu;

    std::vector<float> samples;
    // Frame 6: Long addr initial fragment (frag=3, cont=1, msg_n=7) + Temp group bad-S
    {
      uint32_t w[88]{};
      w[0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (4u << 10)));
      w[1] = orcsdr::flex::FlexDecoder::encode_codeword(la1);
      w[2] = orcsdr::flex::FlexDecoder::encode_codeword(la2);
      w[3] = orcsdr::flex::FlexDecoder::encode_codeword(0x1F7800u);  // Temp group 0
      uint32_t body1[16]{};
      const uint8_t bw1 = pack_alpha_words(part1, true, combined_sig, body1);
      w[4] = orcsdr::flex::FlexDecoder::encode_codeword(
          with_checksum((5u << 4) | (7u << 7) | (static_cast<uint32_t>(bw1 + 1u) << 14)));
      const uint32_t hdr_u = (3u << 11) | (1u << 10) | (7u << 13);
      uint32_t ks = (hdr_u & 0xFFu) + ((hdr_u >> 8) & 0xFFu) + ((hdr_u >> 16) & 0x1Fu);
      for (uint8_t k = 0; k < bw1; ++k) {
        ks += (body1[k] & 0xFFu) + ((body1[k] >> 8) & 0xFFu) + ((body1[k] >> 16) & 0x1Fu);
        w[7 + k] = orcsdr::flex::FlexDecoder::encode_codeword(body1[k]);
      }
      w[5] = orcsdr::flex::FlexDecoder::encode_codeword(hdr_u | ((~ks) & 0x3FFu));

      const uint8_t tg_start = static_cast<uint8_t>(7u + bw1);
      w[6] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((5u << 4) | (static_cast<uint32_t>(tg_start) << 7) | (3u << 14)));
      const uint32_t thdr_u = (3u << 11);
      const uint32_t tb0 = 0x00u | (static_cast<uint32_t>('O') << 7) | (static_cast<uint32_t>('K') << 14);
      const uint32_t tb1 = 0x03u;
      const uint32_t tks = (thdr_u & 0xFFu) + ((thdr_u >> 8) & 0xFFu) + ((thdr_u >> 16) & 0x1Fu) +
                           (tb0 & 0xFFu) + ((tb0 >> 8) & 0xFFu) + ((tb0 >> 16) & 0x1Fu) +
                           (tb1 & 0xFFu) + ((tb1 >> 8) & 0xFFu) + ((tb1 >> 16) & 0x1Fu);
      w[tg_start] = orcsdr::flex::FlexDecoder::encode_codeword(thdr_u | ((~tks) & 0x3FFu));
      w[tg_start + 1] = orcsdr::flex::FlexDecoder::encode_codeword(tb0);
      w[tg_start + 2] = orcsdr::flex::FlexDecoder::encode_codeword(tb1);
      for (int i = tg_start + 3; i < 88; ++i) w[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
      push_raw_1600(samples, 6, w);
    }
    // Frame 7: Long addr continuation (frag=0, cont=0, msg_n=7)
    {
      uint32_t w[88]{};
      w[0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (3u << 10)));
      w[1] = orcsdr::flex::FlexDecoder::encode_codeword(la1);
      w[2] = orcsdr::flex::FlexDecoder::encode_codeword(la2);
      uint32_t body2[16]{};
      const uint8_t bw2 = pack_alpha_words(part2, false, 0, body2);
      w[3] = orcsdr::flex::FlexDecoder::encode_codeword(
          with_checksum((5u << 4) | (5u << 7) | (static_cast<uint32_t>(bw2 + 1u) << 14)));
      const uint32_t hdr_u = (0u << 11) | (0u << 10) | (7u << 13);
      uint32_t ks = (hdr_u & 0xFFu) + ((hdr_u >> 8) & 0xFFu) + ((hdr_u >> 16) & 0x1Fu);
      for (uint8_t k = 0; k < bw2; ++k) {
        ks += (body2[k] & 0xFFu) + ((body2[k] >> 8) & 0xFFu) + ((body2[k] >> 16) & 0x1Fu);
        w[5 + k] = orcsdr::flex::FlexDecoder::encode_codeword(body2[k]);
      }
      w[4] = orcsdr::flex::FlexDecoder::encode_codeword(hdr_u | ((~ks) & 0x3FFu));
      for (int i = 5 + bw2; i < 88; ++i) w[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
      push_raw_1600(samples, 7, w);
    }

    orcsdr::pocsag::Decoder dec;
    Capture cap;
    for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
    CHECK(cap.msgs.size() == 2);
    if (cap.msgs.size() == 2) {
      CHECK(cap.msgs[0].capcode == (0x1F7800u - 0x8000u));
      CHECK(cap.msgs[0].uncorrectable_words > 0);
      CHECK(std::strcmp(cap.msgs[0].text, "OK") == 0);
      CHECK(cap.msgs[1].capcode == static_cast<uint32_t>(expected_long_cc));
      CHECK(!cap.msgs[1].incomplete);
      CHECK(!cap.msgs[1].encrypted);
      CHECK(cap.msgs[1].uncorrectable_words == 0);
      CHECK(std::strcmp(cap.msgs[1].text, "rapid response room 438, south tower.") == 0);
    }
  }

  // 3c. Encrypted 6-bit armored payload vs plain text detection
  {
    auto send_single_alpha = [](const char* text, orcsdr::pocsag::Message* out_msg) {
      std::vector<float> samples;
      const float amp = 0.6f;
      push_2fsk_word_bits(samples, 0xAAAAAAAAULL, 32, 24, amp, false);
      const uint64_t sync64 = (static_cast<uint64_t>(0x870Cu ^ 0xFFFFu) << 48) |
                              (0x59395555ULL << 16) | 0x870Cu;
      push_2fsk_word_bits(samples, sync64, 64, 24, amp, false);
      push_2fsk_word_bits(samples, 0xA6C6ULL, 16, 24, amp, false);
      push_2fsk_lsb(samples, orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((4u << 4) | (8u << 8))),
                    32, 24, amp, false);
      for (uint16_t i = 0; i < 40; ++i) {
        const float sym = (i & 1u) ? amp : -amp;
        for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
      }
      const size_t slen = std::strlen(text);
      uint32_t sig_sum = 0;
      for (size_t i = 0; i < slen; ++i) sig_sum += static_cast<uint8_t>(text[i]);
      uint32_t body[16]{};
      size_t idx = 0;
      uint8_t bw = 0;
      const uint8_t c0 = static_cast<uint8_t>(text[idx++]);
      const uint8_t c1 = (idx < slen) ? static_cast<uint8_t>(text[idx++]) : 0x03u;
      body[bw++] = ((~sig_sum) & 0x7Fu) | (static_cast<uint32_t>(c0) << 7) | (static_cast<uint32_t>(c1) << 14);
      while (idx <= slen) {
        uint32_t d = 0;
        for (int c = 0; c < 3; ++c) {
          uint8_t ch = 0x00u;
          if (idx < slen) ch = static_cast<uint8_t>(text[idx++]);
          else if (idx == slen) { ch = 0x03u; ++idx; }
          d |= (static_cast<uint32_t>(ch & 0x7Fu) << (c * 7));
        }
        body[bw++] = d;
      }
      uint32_t w[88]{};
      w[0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (2u << 10)));
      w[1] = orcsdr::flex::FlexDecoder::encode_codeword(123456u + 0x8000u);
      w[2] = orcsdr::flex::FlexDecoder::encode_codeword(
          with_checksum((5u << 4) | (3u << 7) | (static_cast<uint32_t>(bw + 1u) << 14)));
      const uint32_t hdr_u = (3u << 11);
      uint32_t ks = (hdr_u & 0xFFu) + ((hdr_u >> 8) & 0xFFu) + ((hdr_u >> 16) & 0x1Fu);
      for (uint8_t k = 0; k < bw; ++k) {
        ks += (body[k] & 0xFFu) + ((body[k] >> 8) & 0xFFu) + ((body[k] >> 16) & 0x1Fu);
        w[4 + k] = orcsdr::flex::FlexDecoder::encode_codeword(body[k]);
      }
      w[3] = orcsdr::flex::FlexDecoder::encode_codeword(hdr_u | ((~ks) & 0x3FFu));
      for (int i = 4 + bw; i < 88; ++i) w[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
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
      if (cap.msgs.size() == 1) { *out_msg = cap.msgs[0]; return true; }
      return false;
    };

    orcsdr::pocsag::Message enc{}, plain{};
    CHECK(send_single_alpha("1`ZP3Jl;<8:S^NladQ4>61", &enc));
    CHECK(!enc.encrypted);
    CHECK(enc.app.transport == orcsdr::pager_app::TransportEncoding::armor64_0x30_lsb);
    CHECK(enc.app.security == orcsdr::pager_app::SecurityClass::opaque_app_data);
    CHECK(enc.app.decoded_bytes == 16);
    CHECK(enc.app.aligned16);
    CHECK(enc.uncorrectable_words == 0);
    CHECK(send_single_alpha("Sys 38 Non Encrypted #147644", &plain));
    CHECK(!plain.encrypted);
    CHECK(plain.app.security == orcsdr::pager_app::SecurityClass::plain_text);
    CHECK(plain.uncorrectable_words == 0);
  }

  // 3d. Long single-frame (>64 words, bit 20 set in vw) + Chase-2 3-bit soft recovery + DC-offset Sync1
  {
    // Chase-2 3-bit recovery test
    const uint32_t d = 0x12345u;
    const uint32_t cw = orcsdr::flex::FlexDecoder::encode_codeword(d);
    const uint32_t corrupted = cw ^ (1u << 2) ^ (1u << 14) ^ (1u << 27);
    uint32_t out = 0;
    CHECK(orcsdr::flex::FlexDecoder::correct_codeword(corrupted, &out) < 0);
    uint8_t conf[32]{};
    std::memset(conf, 220, sizeof(conf));
    conf[2] = 10;
    conf[14] = 12;
    conf[27] = 8;
    CHECK(orcsdr::flex::FlexDecoder::correct_codeword_soft(corrupted, conf, &out) == 3 && out == d);
  }
  {
    // Long single-frame 210-char message (mw_len=72, bit 20 set in vw) + +0.16f DC offset on 3200/4-FSK
    std::vector<float> samples;
    const float amp = 0.6f;
    push_2fsk_word_bits(samples, 0xAAAAAAAAULL, 32, 24, amp, false);
    const uint64_t sync64 = (static_cast<uint64_t>(0xB068u ^ 0xFFFFu) << 48) |
                            (0x59395555ULL << 16) | 0xB068u;
    push_2fsk_word_bits(samples, sync64, 64, 24, amp, false);
    push_2fsk_word_bits(samples, 0xA6C6ULL, 16, 24, amp, false);
    push_2fsk_lsb(samples, orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((5u << 4) | (9u << 8))),
                  32, 24, amp, false);
    for (uint16_t i = 0; i < 40; ++i) {
      const float sym = (i & 1u) ? amp : -amp;
      for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
    }
    char long_msg[211]{};
    for (int i = 0; i < 210; ++i) long_msg[i] = static_cast<char>('A' + (i % 26));
    uint32_t sig_sum = 0;
    for (int i = 0; i < 210; ++i) sig_sum += static_cast<uint8_t>(long_msg[i]);
    uint32_t words[2][88]{};
    words[0][0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (2u << 10)));
    words[0][1] = orcsdr::flex::FlexDecoder::encode_codeword(444444u + 0x8000u);
    uint32_t body[80]{};
    body[0] = ((~sig_sum) & 0x7Fu) | (static_cast<uint32_t>(long_msg[0]) << 7) |
              (static_cast<uint32_t>(long_msg[1]) << 14);
    size_t idx = 2;
    uint8_t bw = 1;
    while (idx <= 210) {
      uint32_t d = 0;
      for (int c = 0; c < 3; ++c) {
        uint8_t ch = 0x00u;
        if (idx < 210) ch = static_cast<uint8_t>(long_msg[idx++]);
        else if (idx == 210) { ch = 0x03u; ++idx; }
        d |= (static_cast<uint32_t>(ch & 0x7Fu) << (c * 7));
      }
      body[bw++] = d;
    }
    // mw_start = 3, mw_len = bw + 1 (>= 64 so bit 20 of vw is set!)
    words[0][2] = orcsdr::flex::FlexDecoder::encode_codeword(
        with_checksum((5u << 4) | (3u << 7) | (static_cast<uint32_t>(bw + 1u) << 14)));
    const uint32_t hdr_u = (3u << 11);
    uint32_t ks = (hdr_u & 0xFFu) + ((hdr_u >> 8) & 0xFFu) + ((hdr_u >> 16) & 0x1Fu);
    for (uint8_t k = 0; k < bw; ++k) {
      ks += (body[k] & 0xFFu) + ((body[k] >> 8) & 0xFFu) + ((body[k] >> 16) & 0x1Fu);
      words[0][4 + k] = orcsdr::flex::FlexDecoder::encode_codeword(body[k]);
    }
    words[0][3] = orcsdr::flex::FlexDecoder::encode_codeword(hdr_u | ((~ks) & 0x3FFu));
    for (int i = 4 + bw; i < 88; ++i) words[0][i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
    words[1][0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (1u << 10)));
    for (int i = 1; i < 88; ++i) words[1][i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);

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
        const float sym = level4_amp(static_cast<uint8_t>((words[0][w] >> b) & 1u),
                                     static_cast<uint8_t>((words[1][w] >> b) & 1u));
        for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
      }
    }
    for (int i = 0; i < 400; ++i) samples.push_back(0.0f);
    // Shift all samples by +0.16f to simulate carrier offset during Sync1 & payload
    orcsdr::pocsag::Decoder dec;
    Capture cap;
    for (int i = 0; i < 38400 / 2; ++i) dec.process_discriminator_sample(0.16f, on_msg, &cap);
    for (float s : samples) dec.process_discriminator_sample(s + 0.16f, on_msg, &cap);
    CHECK(cap.msgs.size() == 1);
    if (cap.msgs.size() == 1) {
      CHECK(cap.msgs[0].capcode == 444444u);
      CHECK(!cap.msgs[0].truncated);
      CHECK(cap.msgs[0].uncorrectable_words == 0);
      CHECK(std::strcmp(cap.msgs[0].text, long_msg) == 0);
    }
  }

  // 3e. BIW metadata (SSID1, Date, Time), Short Instruction (vtype=1) group enrollment, and HEX/Binary (vtype=6)
  {
    auto push_raw_1600 = [&](std::vector<float>& out, uint8_t frame_no, const uint32_t w[88]) {
      const float amp = 0.6f;
      push_2fsk_word_bits(out, 0xAAAAAAAAULL, 32, 24, amp, false);
      const uint64_t sync64 = (static_cast<uint64_t>(0x870Cu ^ 0xFFFFu) << 48) |
                              (0x59395555ULL << 16) | 0x870Cu;
      push_2fsk_word_bits(out, sync64, 64, 24, amp, false);
      push_2fsk_word_bits(out, 0xA6C6ULL, 16, 24, amp, false);
      push_2fsk_lsb(out, orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((6u << 4) | (static_cast<uint32_t>(frame_no) << 8))),
                    32, 24, amp, false);
      for (uint16_t i = 0; i < 40; ++i) {
        const float sym = (i & 1u) ? amp : -amp;
        for (uint16_t k = 0; k < 24; ++k) out.push_back(sym);
      }
      for (int blk = 0; blk < 11; ++blk) {
        for (int bit_k = 0; bit_k < 256; ++bit_k) {
          const float sym = ((w[blk * 8 + (bit_k & 7)] >> (bit_k >> 3)) & 1u) ? amp : -amp;
          for (uint16_t k = 0; k < 24; ++k) out.push_back(sym);
        }
      }
      for (int i = 0; i < 400; ++i) out.push_back(0.0f);
    };

    std::vector<float> samples;
    // Frame 9: BIW2/3/4 (addr_start=4: SSID1 LID=123 CZ=7, Date 2026-12-06, Time 14:35:15) + 2 Short Instructions enrolling 300001 & 300002 into slot 2 for frame 10
    {
      uint32_t w[88]{};
      w[0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((3u << 8) | (6u << 10)));  // addr_start=4, vec_start=6
      w[1] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 4) | (123u << 7) | (7u << 16)));
      // Date 2026-12-06: year_raw = 2026 - 1994 = 32 -> wraps to 0 in 5 bits (year 0+1994=1994 -> +32 = 2026)
      w[2] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((1u << 4) | (0u << 7) | (6u << 12) | (12u << 17)));
      // Time 14:35:15 -> sec_idx = 2 (2 * 7.5 = 15 s)
      w[3] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((2u << 4) | (14u << 7) | (35u << 12) | (2u << 18)));
      w[4] = orcsdr::flex::FlexDecoder::encode_codeword(300001u + 0x8000u);
      w[5] = orcsdr::flex::FlexDecoder::encode_codeword(300002u + 0x8000u);
      // vtype=1 (Short Instruction), instr_type=0, target_frame=10, group_slot=2
      w[6] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((1u << 4) | (0u << 7) | (10u << 10) | (2u << 17)));
      w[7] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((1u << 4) | (0u << 7) | (10u << 10) | (2u << 17)));
      for (int i = 8; i < 88; ++i) w[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
      push_raw_1600(samples, 9, w);
    }
    // Frame 10: Temp group 2 (0x1F7802) alpha "TEAM" + short addr 555555 HEX "DEADBEEF1234"
    {
      uint32_t w[88]{};
      w[0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (3u << 10)));  // addr_start=1, vec_start=3
      w[1] = orcsdr::flex::FlexDecoder::encode_codeword(0x1F7802u);
      w[2] = orcsdr::flex::FlexDecoder::encode_codeword(555555u + 0x8000u);
      // Vector 0 (slot 3): alpha "TEAM" at 5..7 (hdr + 2 body words = mw_len 3)
      w[3] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((5u << 4) | (5u << 7) | (3u << 14)));
      {
        const uint32_t sig = (~('T' + 'E' + 'A' + 'M')) & 0x7Fu;
        const uint32_t b0 = sig | (static_cast<uint32_t>('T') << 7) | (static_cast<uint32_t>('E') << 14);
        const uint32_t b1 = static_cast<uint32_t>('A') | (static_cast<uint32_t>('M') << 7) | (0x03u << 14);
        const uint32_t hdr_u = (3u << 11);
        const uint32_t ks = (hdr_u & 0xFFu) + ((hdr_u >> 8) & 0xFFu) + ((hdr_u >> 16) & 0x1Fu) +
                            (b0 & 0xFFu) + ((b0 >> 8) & 0xFFu) + ((b0 >> 16) & 0x1Fu) +
                            (b1 & 0xFFu) + ((b1 >> 8) & 0xFFu) + ((b1 >> 16) & 0x1Fu);
        w[5] = orcsdr::flex::FlexDecoder::encode_codeword(hdr_u | ((~ks) & 0x3FFu));
        w[6] = orcsdr::flex::FlexDecoder::encode_codeword(b0);
        w[7] = orcsdr::flex::FlexDecoder::encode_codeword(b1);
      }
      // Vector 1 (slot 4): vtype=6 (HEX/Binary) "DEADBEEF1234" (6 bytes = 48 bits -> 3 data words: 21+21+6 bits + fill)
      const uint8_t hex_bytes[6] = {0xDE, 0xAD, 0xBE, 0xEF, 0x12, 0x34};
      uint32_t hdata[3]{};
      for (int b = 0; b < 48; ++b) {
        const uint8_t bit = (hex_bytes[b / 8] >> (b % 8)) & 1u;
        if (bit) hdata[b / 21] |= (1u << (b % 21));
      }
      // Last data bit (b=47, bit 5 of hdata[2], MSB of 0x34) is 0 -> fill bits 6..20 of hdata[2] with inverse (1)!
      for (int b = 6; b < 21; ++b) hdata[2] |= (1u << b);
      uint32_t hsig_sum = 0;
      for (uint8_t by : hex_bytes) hsig_sum += by;
      const uint32_t hdr2 = (8u << 4) | (((~hsig_sum) & 0xFFu) << 13);  // B=8 (8-bit bytes)
      const uint32_t h_hdr1_u = (3u << 13) | (5u << 15);  // frag=3, cont=0, msg_n=5
      uint32_t hks = (h_hdr1_u & 0xFFu) + ((h_hdr1_u >> 8) & 0xFFu) + ((h_hdr1_u >> 16) & 0x1Fu) +
                     (hdr2 & 0xFFu) + ((hdr2 >> 8) & 0xFFu) + ((hdr2 >> 16) & 0x1Fu);
      for (int i = 0; i < 3; ++i) hks += (hdata[i] & 0xFFu) + ((hdata[i] >> 8) & 0xFFu) + ((hdata[i] >> 16) & 0x1Fu);
      w[4] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((6u << 4) | (8u << 7) | (5u << 14)));
      w[8] = orcsdr::flex::FlexDecoder::encode_codeword(h_hdr1_u | ((~hks) & 0xFFFu));
      w[9] = orcsdr::flex::FlexDecoder::encode_codeword(hdr2);
      for (int i = 0; i < 3; ++i) w[10 + i] = orcsdr::flex::FlexDecoder::encode_codeword(hdata[i]);
      for (int i = 13; i < 88; ++i) w[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
      push_raw_1600(samples, 10, w);
    }

    orcsdr::pocsag::Decoder dec;
    Capture cap;
    for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
    CHECK(dec.stats().flex_has_ssid && dec.stats().flex_lid == 123 && dec.stats().flex_cov == 7);
    CHECK(dec.stats().flex_has_date && dec.stats().flex_year == 2026 && dec.stats().flex_month == 12 &&
          dec.stats().flex_day == 6);
    CHECK(dec.stats().flex_has_time && dec.stats().flex_hour == 14 && dec.stats().flex_min == 35 &&
          dec.stats().flex_sec == 15);
    CHECK(cap.msgs.size() == 3);
    if (cap.msgs.size() == 3) {
      CHECK(cap.msgs[0].capcode == 300001u && std::strcmp(cap.msgs[0].text, "TEAM") == 0 &&
            cap.msgs[0].uncorrectable_words == 0);
      CHECK(cap.msgs[1].capcode == 300002u && std::strcmp(cap.msgs[1].text, "TEAM") == 0 &&
            cap.msgs[1].uncorrectable_words == 0);
      CHECK(cap.msgs[2].capcode == 555555u && cap.msgs[2].type == orcsdr::pocsag::MessageType::raw &&
            cap.msgs[2].uncorrectable_words == 0 && std::strcmp(cap.msgs[2].text, "DEADBEEF1234") == 0 &&
            cap.msgs[2].payload_bit_len == 48u);
      uint8_t rt_bytes[16]{};
      const auto app_rt = orcsdr::pager_app::classify_and_decode(
          cap.msgs[2].vector_type, cap.msgs[2].text, cap.msgs[2].text_length,
          false, false, false, rt_bytes, sizeof(rt_bytes), cap.msgs[2].payload_bit_len);
      const uint8_t exp_deadbeef[6] = {0xDE, 0xAD, 0xBE, 0xEF, 0x12, 0x34};
      CHECK(app_rt.error == orcsdr::pager_app::DecodeError::ok && app_rt.decoded_bytes == 6 &&
            std::memcmp(rt_bytes, exp_deadbeef, 6) == 0);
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

  // 5. User-supplied AES-128/256 key ring & 6-bit armor decryption
  {
    // NIST FIPS-197 Appendix B (AES-128)
    const uint8_t k128[16] = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
                              0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
    const uint8_t pt128[16] = {0x32, 0x43, 0xf6, 0xa8, 0x88, 0x5a, 0x30, 0x8d,
                               0x31, 0x31, 0x98, 0xa2, 0xe0, 0x37, 0x07, 0x34};
    const uint8_t exp128[16] = {0x39, 0x25, 0x84, 0x1d, 0x02, 0xdc, 0x09, 0xfb,
                                0xdc, 0x11, 0x85, 0x97, 0x19, 0x6a, 0x0b, 0x32};
    uint8_t out[16]{}, rt[16]{};
    orcsdr::pocsag_keys::aes_encrypt_block(k128, 16, pt128, out);
    CHECK(std::memcmp(out, exp128, 16) == 0);
    orcsdr::pocsag_keys::aes_decrypt_block(k128, 16, out, rt);
    CHECK(std::memcmp(rt, pt128, 16) == 0);

    // NIST FIPS-197 Appendix C.3 (AES-256)
    uint8_t k256[32]{}, pt256[16]{};
    for (int i = 0; i < 32; ++i) k256[i] = static_cast<uint8_t>(i);
    for (int i = 0; i < 16; ++i) pt256[i] = static_cast<uint8_t>(i * 0x11);
    const uint8_t exp256[16] = {0x8e, 0xa2, 0xb7, 0xca, 0x51, 0x67, 0x45, 0xbf,
                                0xea, 0xfc, 0x49, 0x90, 0x4b, 0x49, 0x60, 0x89};
    orcsdr::pocsag_keys::aes_encrypt_block(k256, 32, pt256, out);
    CHECK(std::memcmp(out, exp256, 16) == 0);
    orcsdr::pocsag_keys::aes_decrypt_block(k256, 32, out, rt);
    CHECK(std::memcmp(rt, pt256, 16) == 0);

    // Parse config + end-to-end AES-256 CBC-prefix -> 6-bit armor -> FLEX frame -> KeyRing
    const char* cfg =
        "# Test user key ring\n"
        "bad_line_ignored\n"
        "123456,aes128,ecb,000102030405060708090a0b0c0d0e0f\n"
        "987654,aes256,cbc_prefix,000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\n";
    orcsdr::pocsag_keys::KeyRing ring;
    CHECK(ring.load_from_text(cfg, std::strlen(cfg)) == 2);

    const char* secret_plain = "UNIT TEST: AES-256 FLEX PAGE OK";
    const size_t plen = std::strlen(secret_plain);
    const uint8_t pad = static_cast<uint8_t>(16u - (plen % 16u));
    uint8_t padded[64]{};
    std::memcpy(padded, secret_plain, plen);
    for (size_t i = 0; i < pad; ++i) padded[plen + i] = pad;
    const size_t ct_blocks = (plen + pad) / 16u;

    uint8_t iv_and_ct[64]{};
    for (int i = 0; i < 16; ++i) iv_and_ct[i] = static_cast<uint8_t>(0xA0 + i);
    uint8_t prev[16]{};
    std::memcpy(prev, iv_and_ct, 16);
    for (size_t b = 0; b < ct_blocks; ++b) {
      uint8_t xored[16]{};
      for (int i = 0; i < 16; ++i) xored[i] = padded[b * 16 + i] ^ prev[i];
      orcsdr::pocsag_keys::aes_encrypt_block(k256, 32, xored, &iv_and_ct[(b + 1) * 16]);
      std::memcpy(prev, &iv_and_ct[(b + 1) * 16], 16);
    }
    const size_t total_ct_bytes = (ct_blocks + 1u) * 16u;

    // 6-bit '0'..'o' armor
    char armored[128]{};
    size_t arm_len = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < total_ct_bytes; ++i) {
      acc = (acc << 8) | iv_and_ct[i];
      bits += 8;
      while (bits >= 6) {
        bits -= 6;
        armored[arm_len++] = static_cast<char>(0x30u + ((acc >> bits) & 0x3Fu));
      }
    }
    if (bits > 0) {
      armored[arm_len++] = static_cast<char>(0x30u + ((acc << (6 - bits)) & 0x3Fu));
    }
    armored[arm_len] = '\0';

    std::vector<float> samples;
    {
      const float amp = 0.6f;
      push_2fsk_word_bits(samples, 0xAAAAAAAAULL, 32, 24, amp, false);
      const uint64_t sync64 = (static_cast<uint64_t>(0x870Cu ^ 0xFFFFu) << 48) |
                              (0x59395555ULL << 16) | 0x870Cu;
      push_2fsk_word_bits(samples, sync64, 64, 24, amp, false);
      push_2fsk_word_bits(samples, 0xA6C6ULL, 16, 24, amp, false);
      push_2fsk_lsb(samples, orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((4u << 4) | (8u << 8))),
                    32, 24, amp, false);
      for (uint16_t i = 0; i < 40; ++i) {
        const float sym = (i & 1u) ? amp : -amp;
        for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
      }
      uint32_t sig_sum = 0;
      for (size_t i = 0; i < arm_len; ++i) sig_sum += static_cast<uint8_t>(armored[i]);
      uint32_t body[32]{};
      size_t idx = 0;
      uint8_t bw = 0;
      const uint8_t c0 = static_cast<uint8_t>(armored[idx++]);
      const uint8_t c1 = (idx < arm_len) ? static_cast<uint8_t>(armored[idx++]) : 0x03u;
      body[bw++] = ((~sig_sum) & 0x7Fu) | (static_cast<uint32_t>(c0) << 7) | (static_cast<uint32_t>(c1) << 14);
      while (idx <= arm_len) {
        uint32_t d = 0;
        for (int c = 0; c < 3; ++c) {
          uint8_t ch = 0x00u;
          if (idx < arm_len) ch = static_cast<uint8_t>(armored[idx++]);
          else if (idx == arm_len) { ch = 0x03u; ++idx; }
          d |= (static_cast<uint32_t>(ch & 0x7Fu) << (c * 7));
        }
        body[bw++] = d;
      }
      uint32_t w[88]{};
      w[0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (2u << 10)));
      w[1] = orcsdr::flex::FlexDecoder::encode_codeword(987654u + 0x8000u);
      w[2] = orcsdr::flex::FlexDecoder::encode_codeword(
          with_checksum((5u << 4) | (3u << 7) | (static_cast<uint32_t>(bw + 1u) << 14)));
      const uint32_t hdr_u = (3u << 11);
      uint32_t ks = (hdr_u & 0xFFu) + ((hdr_u >> 8) & 0xFFu) + ((hdr_u >> 16) & 0x1Fu);
      for (uint8_t k = 0; k < bw; ++k) {
        ks += (body[k] & 0xFFu) + ((body[k] >> 8) & 0xFFu) + ((body[k] >> 16) & 0x1Fu);
        w[4 + k] = orcsdr::flex::FlexDecoder::encode_codeword(body[k]);
      }
      w[3] = orcsdr::flex::FlexDecoder::encode_codeword(hdr_u | ((~ks) & 0x3FFu));
      for (int i = 4 + bw; i < 88; ++i) w[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
      for (int blk = 0; blk < 11; ++blk) {
        for (int bit_k = 0; bit_k < 256; ++bit_k) {
          const int wi = blk * 8 + (bit_k & 7);
          const int bi = bit_k >> 3;
          const float sym = ((w[wi] >> bi) & 1u) ? amp : -amp;
          for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
        }
      }
      for (int i = 0; i < 400; ++i) samples.push_back(0.0f);
    }
    orcsdr::pocsag::Decoder dec;
    Capture cap;
    for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
    CHECK(cap.msgs.size() == 1);
    if (cap.msgs.size() == 1) {
      CHECK(!cap.msgs[0].encrypted);
      char dec_out[orcsdr::pocsag::kMaxMessageChars]{};
      uint16_t dec_len = 0;
      // KeyRing no longer silently falls back to MSB-first packing; explicit MSB unpack works.
      CHECK(!ring.try_decrypt(cap.msgs[0].capcode, cap.msgs[0].text, cap.msgs[0].text_length,
                              dec_out, sizeof(dec_out), &dec_len));
      uint8_t msb_bytes[64]{};
      size_t msb_len = 0;
      uint8_t msb_pad = 0;
      CHECK(orcsdr::pager_app::unpack_armor64_0x30_msb(
                cap.msgs[0].text, cap.msgs[0].text_length, msb_bytes, sizeof(msb_bytes),
                &msb_len, &msb_pad) == orcsdr::pager_app::DecodeError::ok);
      CHECK(msb_len == 48);
    }

    // LSB-first 6-bit '0'..'o' armor (matching real OTA paging): 64 bytes -> 86 chars (4 trailing 0 pad bits)
    {
      const char* lsb_plain = "UNIT TEST: LSB-FIRST 6-BIT ARMOR 64-BYTE AES-256";
      const size_t lplen = std::strlen(lsb_plain);  // 48 bytes -> +16 PKCS#7 pad? Wait: 48-byte? Make it 33..47 bytes so +pad = 48 + 16 IV = 64B
      const uint8_t lpad = static_cast<uint8_t>(16u - (lplen % 16u));
      uint8_t lpadded[64]{};
      std::memcpy(lpadded, lsb_plain, lplen);
      for (size_t i = 0; i < lpad; ++i) lpadded[lplen + i] = lpad;
      const size_t lblocks = (lplen + lpad) / 16u;  // 4 blocks if lplen=48 -> 64+16=80; let's use 47-char string -> 48+16=64B
      uint8_t l_iv_ct[96]{};
      for (int i = 0; i < 16; ++i) l_iv_ct[i] = static_cast<uint8_t>(0xB0 + i);
      uint8_t lprev[16]{};
      std::memcpy(lprev, l_iv_ct, 16);
      for (size_t b = 0; b < lblocks; ++b) {
        uint8_t xored[16]{};
        for (int i = 0; i < 16; ++i) xored[i] = lpadded[b * 16 + i] ^ lprev[i];
        orcsdr::pocsag_keys::aes_encrypt_block(k256, 32, xored, &l_iv_ct[(b + 1) * 16]);
        std::memcpy(lprev, &l_iv_ct[(b + 1) * 16], 16);
      }
      const size_t l_total = (lblocks + 1u) * 16u;
      char larmored[144]{};
      size_t larm_len = 0;
      uint32_t lacc = 0;
      int lbits = 0;
      for (size_t i = 0; i < l_total; ++i) {
        lacc |= static_cast<uint32_t>(l_iv_ct[i]) << lbits;
        lbits += 8;
        while (lbits >= 6) {
          larmored[larm_len++] = static_cast<char>(0x30u + (lacc & 0x3Fu));
          lacc >>= 6;
          lbits -= 6;
        }
      }
      if (lbits > 0) larmored[larm_len++] = static_cast<char>(0x30u + (lacc & 0x3Fu));
      larmored[larm_len] = '\0';

      std::vector<float> lsamples;
      const float amp = 0.6f;
      push_2fsk_word_bits(lsamples, 0xAAAAAAAAULL, 32, 24, amp, false);
      const uint64_t sync64 = (static_cast<uint64_t>(0x870Cu ^ 0xFFFFu) << 48) |
                              (0x59395555ULL << 16) | 0x870Cu;
      push_2fsk_word_bits(lsamples, sync64, 64, 24, amp, false);
      push_2fsk_word_bits(lsamples, 0xA6C6ULL, 16, 24, amp, false);
      push_2fsk_lsb(lsamples, orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((4u << 4) | (8u << 8))),
                    32, 24, amp, false);
      for (uint16_t i = 0; i < 40; ++i) {
        const float sym = (i & 1u) ? amp : -amp;
        for (uint16_t k = 0; k < 24; ++k) lsamples.push_back(sym);
      }
      uint32_t lsig_sum = 0;
      for (size_t i = 0; i < larm_len; ++i) lsig_sum += static_cast<uint8_t>(larmored[i]);
      uint32_t lbody[48]{};
      size_t lidx = 0;
      uint8_t lbw = 0;
      const uint8_t lc0 = static_cast<uint8_t>(larmored[lidx++]);
      const uint8_t lc1 = (lidx < larm_len) ? static_cast<uint8_t>(larmored[lidx++]) : 0x03u;
      lbody[lbw++] = ((~lsig_sum) & 0x7Fu) | (static_cast<uint32_t>(lc0) << 7) | (static_cast<uint32_t>(lc1) << 14);
      while (lidx <= larm_len) {
        uint32_t d = 0;
        for (int c = 0; c < 3; ++c) {
          uint8_t ch = 0x00u;
          if (lidx < larm_len) ch = static_cast<uint8_t>(larmored[lidx++]);
          else if (lidx == larm_len) { ch = 0x03u; ++lidx; }
          d |= (static_cast<uint32_t>(ch & 0x7Fu) << (c * 7));
        }
        lbody[lbw++] = d;
      }
      uint32_t lw[88]{};
      lw[0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (2u << 10)));
      lw[1] = orcsdr::flex::FlexDecoder::encode_codeword(987654u + 0x8000u);
      lw[2] = orcsdr::flex::FlexDecoder::encode_codeword(
          with_checksum((5u << 4) | (3u << 7) | (static_cast<uint32_t>(lbw + 1u) << 14)));
      const uint32_t lhdr_u = (3u << 11);
      uint32_t lks = (lhdr_u & 0xFFu) + ((lhdr_u >> 8) & 0xFFu) + ((lhdr_u >> 16) & 0x1Fu);
      for (uint8_t k = 0; k < lbw; ++k) {
        lks += (lbody[k] & 0xFFu) + ((lbody[k] >> 8) & 0xFFu) + ((lbody[k] >> 16) & 0x1Fu);
        lw[4 + k] = orcsdr::flex::FlexDecoder::encode_codeword(lbody[k]);
      }
      lw[3] = orcsdr::flex::FlexDecoder::encode_codeword(lhdr_u | ((~lks) & 0x3FFu));
      for (int i = 4 + lbw; i < 88; ++i) lw[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
      for (int blk = 0; blk < 11; ++blk) {
        for (int bit_k = 0; bit_k < 256; ++bit_k) {
          const int wi = blk * 8 + (bit_k & 7);
          const int bi = bit_k >> 3;
          const float sym = ((lw[wi] >> bi) & 1u) ? amp : -amp;
          for (uint16_t k = 0; k < 24; ++k) lsamples.push_back(sym);
        }
      }
      for (int i = 0; i < 400; ++i) lsamples.push_back(0.0f);

      orcsdr::pocsag::Decoder ldec;
      Capture lcap;
      for (float s : lsamples) ldec.process_discriminator_sample(s, on_msg, &lcap);
      CHECK(lcap.msgs.size() == 1);
      if (lcap.msgs.size() == 1) {
        CHECK(!lcap.msgs[0].encrypted);
        CHECK(lcap.msgs[0].app.transport == orcsdr::pager_app::TransportEncoding::armor64_0x30_lsb);
        CHECK(lcap.msgs[0].app.security == orcsdr::pager_app::SecurityClass::opaque_app_data);
        CHECK(lcap.msgs[0].app.decoded_bytes == l_total);
        CHECK(lcap.msgs[0].app.aligned16);
        char ldec_out[orcsdr::pocsag::kMaxMessageChars]{};
        uint16_t ldec_len = 0;
        CHECK(ring.try_decrypt_transport(
                  lcap.msgs[0].capcode, lcap.msgs[0].app.transport,
                  lcap.msgs[0].text, lcap.msgs[0].text_length,
                  ldec_out, sizeof(ldec_out), &ldec_len));
        CHECK(std::strcmp(ldec_out, lsb_plain) == 0);
        CHECK(!ring.try_decrypt_transport(
                  123456u, lcap.msgs[0].app.transport,
                  lcap.msgs[0].text, lcap.msgs[0].text_length,
                  ldec_out, sizeof(ldec_out), &ldec_len));
      }
    }
  }

  // 8. FLEX vtype=0 SECURE vector + multi-fragment armor64 + missing/dup/OOO fragments
  {
    auto append_alpha_frame = [&](std::vector<float>& samples, uint8_t vtype, uint32_t capcode,
                                  uint8_t msg_n, uint8_t frag, uint8_t cont,
                                  const char* txt, uint8_t rx_sig_override, bool use_override,
                                  uint8_t fiw_frame = 1u) {
      const float amp = 0.6f;
      push_2fsk_word_bits(samples, 0xAAAAAAAAULL, 32, 24, amp, false);
      const uint64_t sync64 = (static_cast<uint64_t>(0x870Cu ^ 0xFFFFu) << 48) |
                              (0x59395555ULL << 16) | 0x870Cu;
      push_2fsk_word_bits(samples, sync64, 64, 24, amp, false);
      push_2fsk_word_bits(samples, 0xA6C6ULL, 16, 24, amp, false);
      push_2fsk_lsb(samples,
                    orcsdr::flex::FlexDecoder::encode_codeword(
                        with_checksum((4u << 4) | (static_cast<uint32_t>(fiw_frame & 0x7Fu) << 8))),
                    32, 24, amp, false);
      for (uint16_t i = 0; i < 40; ++i) {
        const float sym = (i & 1u) ? amp : -amp;
        for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
      }
      const size_t tlen = std::strlen(txt);
      uint32_t sig_sum = 0;
      for (size_t i = 0; i < tlen; ++i) sig_sum += static_cast<uint8_t>(txt[i]);
      uint32_t body[32]{};
      uint8_t bw = 0;
      size_t idx = 0;
      if (frag == 3u) {
        const uint8_t sig7 = use_override ? rx_sig_override : static_cast<uint8_t>((~sig_sum) & 0x7Fu);
        const uint8_t c0 = (idx < tlen) ? static_cast<uint8_t>(txt[idx++]) : 0x03u;
        const uint8_t c1 = (idx < tlen) ? static_cast<uint8_t>(txt[idx++]) : 0x03u;
        body[bw++] = sig7 | (static_cast<uint32_t>(c0 & 0x7Fu) << 7) | (static_cast<uint32_t>(c1 & 0x7Fu) << 14);
      }
      while (idx < tlen || (idx == tlen && bw == 0)) {
        uint32_t d = 0;
        for (int c = 0; c < 3; ++c) {
          uint8_t ch = 0x03u;
          if (idx < tlen) ch = static_cast<uint8_t>(txt[idx++]);
          else if (idx == tlen) { ch = 0x03u; ++idx; }
          else ch = 0x00u;
          d |= (static_cast<uint32_t>(ch & 0x7Fu) << (c * 7));
        }
        body[bw++] = d;
      }
      if (idx == tlen) {
        body[bw++] = 0x03u;
      }
      uint32_t w[88]{};
      w[0] = orcsdr::flex::FlexDecoder::encode_codeword(with_checksum((0u << 8) | (2u << 10)));
      w[1] = orcsdr::flex::FlexDecoder::encode_codeword(capcode + 0x8000u);
      w[2] = orcsdr::flex::FlexDecoder::encode_codeword(
          with_checksum((static_cast<uint32_t>(vtype) << 4) | (3u << 7) | (static_cast<uint32_t>(bw + 1u) << 14)));
      const uint32_t hdr_u = (static_cast<uint32_t>(cont & 1u) << 10) |
                             (static_cast<uint32_t>(frag & 3u) << 11) |
                             (static_cast<uint32_t>(msg_n & 0x3Fu) << 13);
      uint32_t ks = (hdr_u & 0xFFu) + ((hdr_u >> 8) & 0xFFu) + ((hdr_u >> 16) & 0x1Fu);
      for (uint8_t k = 0; k < bw; ++k) {
        ks += (body[k] & 0xFFu) + ((body[k] >> 8) & 0xFFu) + ((body[k] >> 16) & 0x1Fu);
        w[4 + k] = orcsdr::flex::FlexDecoder::encode_codeword(body[k]);
      }
      w[3] = orcsdr::flex::FlexDecoder::encode_codeword(hdr_u | ((~ks) & 0x3FFu));
      for (int i = 4 + bw; i < 88; ++i) w[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
      for (int blk = 0; blk < 11; ++blk) {
        for (int bit_k = 0; bit_k < 256; ++bit_k) {
          const int wi = blk * 8 + (bit_k & 7);
          const int bi = bit_k >> 3;
          const float sym = ((w[wi] >> bi) & 1u) ? amp : -amp;
          for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
        }
      }
      for (int i = 0; i < 400; ++i) samples.push_back(0.0f);
    };

    // 8a. FLEX vtype=0 SECURE vector
    {
      std::vector<float> samples;
      append_alpha_frame(samples, 0, 555001u, 1, 3, 0, "SECURE VECTOR BODY", 0, false);
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        CHECK(cap.msgs[0].vector_type == orcsdr::pager_app::VectorType::flex_secure);
        CHECK(cap.msgs[0].app.security == orcsdr::pager_app::SecurityClass::secure_vector);
        CHECK(cap.msgs[0].encrypted);
      }
    }

    // Build a 32-byte synthetic payload -> 43-char armor64_0x30_lsb string
    uint8_t raw32[32]{};
    for (size_t i = 0; i < 32; ++i) raw32[i] = static_cast<uint8_t>((i * 37u + 19u) & 0xFFu);
    char arm43[64]{};
    const size_t arm43_len = orcsdr::pager_app::encode_armor64_0x30_lsb(raw32, 32, arm43, sizeof(arm43));
    CHECK(arm43_len == 43);
    char p1[20]{}, p2[20]{}, p3[20]{};
    std::memcpy(p1, arm43, 15);
    std::memcpy(p2, arm43 + 15, 15);
    std::memcpy(p3, arm43 + 30, 13);
    uint32_t full_sig_sum = 0;
    for (size_t i = 0; i < arm43_len; ++i) full_sig_sum += static_cast<uint8_t>(arm43[i]);
    const uint8_t full_sig = static_cast<uint8_t>((~full_sig_sum) & 0x7Fu);

    // 8a2. A complete alpha replacement with a bad S leaves the open assembly alone.
    {
      uint32_t s = 0;
      for (const char c : std::string("HELLO_WORLD")) s += static_cast<uint8_t>(c);
      const uint8_t good = static_cast<uint8_t>((~s) & 0x7Fu);
      std::vector<float> samples;
      append_alpha_frame(samples, 5, 555099u, 9, 3, 1, "HELLO_", good, true);
      append_alpha_frame(samples, 5, 555099u, 9, 3, 0, "OTHER", 0, true);
      append_alpha_frame(samples, 5, 555099u, 9, 0, 0, "WORLD", 0, false);
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float x : samples) dec.process_discriminator_sample(x, on_msg, &cap);
      CHECK(cap.msgs.size() == 2);
      if (cap.msgs.size() == 2) {
        CHECK(cap.msgs[0].uncorrectable_words > 0);
        CHECK(!cap.msgs[1].frag_gap && !cap.msgs[1].incomplete && cap.msgs[1].uncorrectable_words == 0);
        CHECK(std::strcmp(cap.msgs[1].text, "HELLO_WORLD") == 0);
      }
    }

    // 8b. Multi-fragment in-order reassembly of armor64_0x30_lsb
    {
      std::vector<float> samples;
      append_alpha_frame(samples, 5, 555002u, 2, 3, 1, p1, full_sig, true);
      append_alpha_frame(samples, 5, 555002u, 2, 0, 1, p2, 0, false);
      append_alpha_frame(samples, 5, 555002u, 2, 1, 0, p3, 0, false);
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        CHECK(!cap.msgs[0].frag_gap);
        CHECK(!cap.msgs[0].incomplete);
        CHECK(std::strcmp(cap.msgs[0].text, arm43) == 0);
        CHECK(cap.msgs[0].app.transport == orcsdr::pager_app::TransportEncoding::armor64_0x30_lsb);
        CHECK(cap.msgs[0].app.padding_valid);
        CHECK(cap.msgs[0].app.decoded_bytes == 32);
        CHECK(cap.msgs[0].app.aligned16);
      }
    }

    // 8c. Missing fragment (frag 0 & 1 skipped -> 3 -> 2) => immediate frag_gap, NO "...", malformed
    {
      std::vector<float> samples;
      append_alpha_frame(samples, 5, 555003u, 3, 3, 1, p1, full_sig, true);
      append_alpha_frame(samples, 5, 555003u, 3, 2, 0, p3, 0, false);
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        CHECK(cap.msgs[0].frag_gap);
        CHECK(std::strstr(cap.msgs[0].text, "...") == nullptr);
        CHECK(cap.msgs[0].app.format == orcsdr::pager_app::PayloadFormat::malformed);
      }
    }

    // 8d. Duplicate fragment (frag 0 sent twice) => deduplicated, payload intact
    {
      std::vector<float> samples;
      append_alpha_frame(samples, 5, 555004u, 4, 3, 1, p1, full_sig, true);
      append_alpha_frame(samples, 5, 555004u, 4, 0, 1, p2, 0, false);
      append_alpha_frame(samples, 5, 555004u, 4, 0, 1, p2, 0, false);
      append_alpha_frame(samples, 5, 555004u, 4, 1, 0, p3, 0, false);
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        CHECK(cap.msgs[0].duplicate_frags == 1);
        CHECK(!cap.msgs[0].frag_gap);
        CHECK(std::strcmp(cap.msgs[0].text, arm43) == 0);
        CHECK(cap.msgs[0].app.padding_valid);
        CHECK(cap.msgs[0].app.decoded_bytes == 32);
      }
    }

    // 8e. Out-of-order adjacent continuation (3 -> 1 -> 0) => reordered cleanly
    {
      std::vector<float> samples;
      append_alpha_frame(samples, 5, 555005u, 5, 3, 1, p1, full_sig, true);
      append_alpha_frame(samples, 5, 555005u, 5, 1, 0, p3, 0, false);
      append_alpha_frame(samples, 5, 555005u, 5, 0, 1, p2, 0, false);
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        CHECK(!cap.msgs[0].frag_gap);
        CHECK(!cap.msgs[0].incomplete);
        CHECK(std::strcmp(cap.msgs[0].text, arm43) == 0);
        CHECK(cap.msgs[0].app.padding_valid);
        CHECK(cap.msgs[0].app.decoded_bytes == 32);
      }
    }

    // 8f. Legitimately identical fragment contents at DIFFERENT sequence positions (frag=0 and frag=1)
    {
      const char* same15 = "0123456789ABCDE";
      std::vector<float> samples;
      append_alpha_frame(samples, 5, 555006u, 6, 3, 1, "HDR:", 0, false);
      append_alpha_frame(samples, 5, 555006u, 6, 0, 1, same15, 0, false);
      append_alpha_frame(samples, 5, 555006u, 6, 1, 0, same15, 0, false);
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        CHECK(cap.msgs[0].duplicate_frags == 0);
        CHECK(std::strcmp(cap.msgs[0].text, "HDR:0123456789ABCDE0123456789ABCDE") == 0);
      }
    }

    // 8g. Sequence wraparound (3 -> 0 -> 1 -> 2 -> 0) + interleaved messages + reset mid-message
    {
      std::vector<float> samples;
      append_alpha_frame(samples, 5, 555007u, 7, 3, 1, "A0_", 0, false);
      append_alpha_frame(samples, 5, 555008u, 7, 3, 1, "B0_", 0, false);  // interleaved diff capcode
      append_alpha_frame(samples, 5, 555007u, 8, 3, 1, "C0_", 0, false);  // same capcode, diff msg_n
      append_alpha_frame(samples, 5, 555007u, 7, 0, 1, "A1_", 0, false);
      append_alpha_frame(samples, 5, 555008u, 7, 0, 0, "B1", 0, false);
      append_alpha_frame(samples, 5, 555007u, 7, 1, 1, "A2_", 0, false);
      append_alpha_frame(samples, 5, 555007u, 8, 0, 0, "C1", 0, false);
      append_alpha_frame(samples, 5, 555007u, 7, 2, 1, "A3_", 0, false);
      append_alpha_frame(samples, 5, 555007u, 7, 0, 0, "A4", 0, false);  // wrapped 2 -> 0!
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 3);
      if (cap.msgs.size() == 3) {
        CHECK(std::strcmp(cap.msgs[0].text, "B0_B1") == 0);
        CHECK(std::strcmp(cap.msgs[1].text, "C0_C1") == 0);
        CHECK(std::strcmp(cap.msgs[2].text, "A0_A1_A2_A3_A4") == 0);
      }

      // reset() mid-reconstruction discards partial fragments cleanly
      std::vector<float> part1, part2;
      append_alpha_frame(part1, 5, 555009u, 9, 3, 1, "PARTIAL_", 0, false);
      append_alpha_frame(part2, 5, 555009u, 9, 3, 0, "FRESH", 0, false);
      orcsdr::pocsag::Decoder rdec;
      Capture rcap;
      for (float s : part1) rdec.process_discriminator_sample(s, on_msg, &rcap);
      CHECK(rcap.msgs.empty());
      rdec.reset();
      for (float s : part2) rdec.process_discriminator_sample(s, on_msg, &rcap);
      CHECK(rcap.msgs.size() == 1);
      if (rcap.msgs.size() == 1) CHECK(std::strcmp(rcap.msgs[0].text, "FRESH") == 0);
    }

    // 8h. Timeout flush (24 idle frames) + buffer exhaustion (17 open slots -> evict oldest)
    {
      std::vector<float> samples;
      append_alpha_frame(samples, 5, 555010u, 10, 3, 1, p1, full_sig, true);
      for (int f = 0; f < 25; ++f) {
        append_alpha_frame(samples, 5, 555099u, 1, 3, 0, "IDLE", 0, false);
      }
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      bool saw_incomplete = false;
      for (const auto& m : cap.msgs) {
        if (m.capcode == 555010u) {
          CHECK(m.incomplete);
          CHECK(m.frag_gap);
          CHECK(m.app.error == orcsdr::pager_app::DecodeError::incomplete_fragments);
          saw_incomplete = true;
        }
      }
      CHECK(saw_incomplete);

      // Buffer exhaustion: 17 open partial messages -> 1st evicted as incomplete
      std::vector<float> exh;
      for (uint32_t i = 0; i < 17; ++i) {
        append_alpha_frame(exh, 5, 556000u + i, static_cast<uint8_t>(i & 0x3Fu), 3, 1, "OPEN", 0, false);
      }
      orcsdr::pocsag::Decoder edec;
      Capture ecap;
      for (float s : exh) edec.process_discriminator_sample(s, on_msg, &ecap);
      CHECK(ecap.msgs.size() == 1);
      if (ecap.msgs.size() == 1) {
        CHECK(ecap.msgs[0].capcode == 556000u);
        CHECK(ecap.msgs[0].incomplete);
      }

      // 8i. Multi-fragment alphanumeric message across a 40-frame FIW jump (frame 5 -> frame 45)
      // must reassemble cleanly without premature timeout eviction.
      std::vector<float> gap_samples;
      const char* f0 = "PART_ONE_";
      const char* f1 = "PART_TWO";
      uint8_t sig_sum = 0;
      for (const char* p = f0; *p; ++p) sig_sum = static_cast<uint8_t>(sig_sum + static_cast<uint8_t>(*p));
      for (const char* p = f1; *p; ++p) sig_sum = static_cast<uint8_t>(sig_sum + static_cast<uint8_t>(*p));
      sig_sum = static_cast<uint8_t>((~sig_sum) & 0x7Fu);
      append_alpha_frame(gap_samples, 5, 610604u, 11, 3, 1, f0, sig_sum, true, 5u);
      append_alpha_frame(gap_samples, 5, 610604u, 11, 0, 0, f1, 0, false, 45u);
      orcsdr::pocsag::Decoder dec_gap;
      Capture cap_gap;
      for (float s : gap_samples) dec_gap.process_discriminator_sample(s, on_msg, &cap_gap);
      CHECK(cap_gap.msgs.size() == 1);
      if (cap_gap.msgs.size() == 1) {
        CHECK(!cap_gap.msgs[0].incomplete);
        CHECK(!cap_gap.msgs[0].frag_gap);
        CHECK(std::strcmp(cap_gap.msgs[0].text, "PART_ONE_PART_TWO") == 0);
      }
    }
  }

  // 9. FLEX vtype=6 (HEX/Binary) Integrity & ARIB STD-43A Section 3.10.1.2 Compliance
  {
    auto pack_bin_data_words = [](const std::vector<uint8_t>& bits, uint8_t blocking, bool is_last) {
      std::vector<uint32_t> words((bits.size() + 20u) / 21u, 0u);
      for (size_t i = 0; i < bits.size(); ++i) {
        if (bits[i]) words[i / 21u] |= (1u << (i % 21u));
      }
      if (is_last && blocking > 0 && !bits.empty()) {
        const uint32_t inv = bits.back() ? 0u : 1u;
        const size_t rest = bits.size() % 21u;
        if (rest != 0) {
          for (size_t b = rest; b < 21u; ++b) words.back() |= (inv << b);
        } else if (bits.size() >= blocking) {
          bool uniform = true;
          for (size_t i = bits.size() - blocking; i < bits.size(); ++i) {
            if (bits[i] != bits.back()) { uniform = false; break; }
          }
          if (uniform) words.push_back(inv ? 0x1FFFFFu : 0u);
        }
      }
      return words;
    };

    auto bin_sig = [](const std::vector<uint8_t>& bits) {
      uint32_t sum = 0;
      for (size_t i = 0; i < bits.size(); ++i) {
        if (bits[i]) sum += (1u << (i % 8u));
      }
      return static_cast<uint8_t>((~sum) & 0xFFu);
    };

    auto bytes_to_lsb_bits = [](const uint8_t* data, size_t len) {
      std::vector<uint8_t> bits(len * 8u, 0u);
      for (size_t i = 0; i < len * 8u; ++i) {
        bits[i] = (data[i / 8u] >> (i % 8u)) & 1u;
      }
      return bits;
    };

    auto append_bin_frag = [&](std::vector<float>& samples, uint8_t frame_idx, uint32_t capcode,
                               bool long_addr, uint8_t msg_n, uint8_t frag, uint8_t cont,
                               const std::vector<uint8_t>& frag_bits, uint8_t blocking,
                               uint8_t sig_val, bool corrupt_k = false, uint32_t flags = 0) {
      const bool initial = (frag == 3u);
      const std::vector<uint32_t> dwords = pack_bin_data_words(frag_bits, blocking, cont == 0u);
      uint32_t w[88]{};
      const uint8_t addr_start = 1u;
      const uint8_t vec_start = long_addr ? 3u : 2u;
      const uint8_t msg_start = long_addr ? 5u : 3u;
      w[0] = orcsdr::flex::FlexDecoder::encode_codeword(
          with_checksum((0u << 8) | (static_cast<uint32_t>(vec_start) << 10)));
      if (long_addr) {
        const uint32_t lo = (capcode & 0x7FFFu);
        const uint32_t hi = (capcode - 0x1F9000u - lo) >> 15;
        w[1] = orcsdr::flex::FlexDecoder::encode_codeword(lo == 0 ? 0x8000u : lo);
        w[2] = orcsdr::flex::FlexDecoder::encode_codeword(hi ^ 0x1FFFFFu);
      } else {
        w[1] = orcsdr::flex::FlexDecoder::encode_codeword(capcode + 0x8000u);
      }
      const uint8_t hdr_words = initial ? 2u : 1u;
      const uint8_t total_mw = static_cast<uint8_t>(hdr_words + dwords.size());
      CHECK(msg_start + total_mw <= 88u);
      const uint32_t hdr1_u = ((cont & 1u) << 12) | ((frag & 3u) << 13) | ((msg_n & 0x3Fu) << 15);
      const uint32_t hdr2 = ((blocking & 0xFu) << 4) | (static_cast<uint32_t>(sig_val) << 13) | flags;

      uint32_t k_sum = (hdr1_u & 0xFFu) + ((hdr1_u >> 8) & 0xFFu) + ((hdr1_u >> 16) & 0x1Fu);
      if (initial) k_sum += (hdr2 & 0xFFu) + ((hdr2 >> 8) & 0xFFu) + ((hdr2 >> 16) & 0x1Fu);
      for (uint32_t dw : dwords) {
        k_sum += (dw & 0xFFu) + ((dw >> 8) & 0xFFu) + ((dw >> 16) & 0x1Fu);
      }
      uint32_t k12 = (~k_sum) & 0xFFFu;
      if (corrupt_k) k12 ^= 0x1u;
      const uint32_t hdr1 = hdr1_u | k12;

      w[vec_start] = orcsdr::flex::FlexDecoder::encode_codeword(
          with_checksum((6u << 4) | (static_cast<uint32_t>(msg_start) << 7) |
                        (static_cast<uint32_t>(total_mw) << 14)));
      if (long_addr) {
        w[vec_start + 1u] = orcsdr::flex::FlexDecoder::encode_codeword(hdr1);
        uint8_t dst = msg_start;
        if (initial) w[dst++] = orcsdr::flex::FlexDecoder::encode_codeword(hdr2);
        for (uint32_t dw : dwords) w[dst++] = orcsdr::flex::FlexDecoder::encode_codeword(dw);
        for (uint8_t i = dst; i < 88u; ++i) w[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
      } else {
        uint8_t dst = msg_start;
        w[dst++] = orcsdr::flex::FlexDecoder::encode_codeword(hdr1);
        if (initial) w[dst++] = orcsdr::flex::FlexDecoder::encode_codeword(hdr2);
        for (uint32_t dw : dwords) w[dst++] = orcsdr::flex::FlexDecoder::encode_codeword(dw);
        for (uint8_t i = dst; i < 88u; ++i) w[i] = orcsdr::flex::FlexDecoder::encode_codeword(0x1FFFFFu);
      }
      (void)addr_start;
      const float amp = 0.6f;
      push_2fsk_word_bits(samples, 0xAAAAAAAAULL, 32, 24, amp, false);
      const uint64_t sync64 = (static_cast<uint64_t>(0x870Cu ^ 0xFFFFu) << 48) |
                              (0x59395555ULL << 16) | 0x870Cu;
      push_2fsk_word_bits(samples, sync64, 64, 24, amp, false);
      push_2fsk_word_bits(samples, 0xA6C6ULL, 16, 24, amp, false);
      push_2fsk_lsb(samples, orcsdr::flex::FlexDecoder::encode_codeword(
                        with_checksum((4u << 4) | (static_cast<uint32_t>(frame_idx & 0x7Fu) << 8))),
                    32, 24, amp, false);
      for (uint16_t i = 0; i < 40; ++i) {
        const float sym = (i & 1u) ? amp : -amp;
        for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
      }
      for (int blk = 0; blk < 11; ++blk) {
        for (int bit_k = 0; bit_k < 256; ++bit_k) {
          const int wi = blk * 8 + (bit_k & 7);
          const int bi = bit_k >> 3;
          const float sym = ((w[wi] >> bi) & 1u) ? amp : -amp;
          for (uint16_t k = 0; k < 24; ++k) samples.push_back(sym);
        }
      }
      for (int i = 0; i < 400; ++i) samples.push_back(0.0f);
    };

    // Explicit raw header flags, including unknown/spare bits; no payload stripping.
    {
      const uint8_t original[] = {0x00, 0xAB, 0xFF};
      const auto bits = bytes_to_lsb_bits(original, sizeof(original));
      std::vector<float> samples;
      append_bin_frag(samples, 0, 610000, false, 63, 3, 0, bits, 8, bin_sig(bits), false, 0x1B0Fu);
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float sample : samples) dec.process_discriminator_sample(sample, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        const auto& m = cap.msgs[0];
        const auto& h = m.flex_binary_header;
        CHECK(h.has_first() && h.has_second());
        CHECK(h.number() == 63 && h.first_fragment() == 3 && h.last_fragment() == 3);
        CHECK(!h.continued() && h.retrieval() && h.maildrop() && h.right_to_left() && h.header_message());
        CHECK(h.blocking() == 8 && h.status_bit() && h.reserved() == 13);
        CHECK(h.signature() == bin_sig(bits));
        CHECK(h.fragment_checksum == orcsdr::flex::Integrity::passed);
        CHECK(h.message_signature == orcsdr::flex::Integrity::passed);
        CHECK(m.payload_bit_len == 24 && std::strcmp(m.text, "00ABFF") == 0);
      }
    }

    // Independent header/data messages, interleaving, duplicate ambiguity,
    // stale FIW frame gap, mismatched address and number, corrupted partner.
    {
      const uint8_t a[] = {0x41, 0x42};
      const auto bits = bytes_to_lsb_bits(a, sizeof(a));
      const auto sig = bin_sig(bits);
      std::vector<float> samples;
      auto add = [&](uint8_t frame, uint32_t addr, uint8_t num, bool header, bool bad = false) {
        append_bin_frag(samples, frame, addr, false, num, 3, 0, bits,
                        header ? 8u : 1u, sig, bad, header ? 8u : 0u);
      };
      add(0, 610100, 63, true);
      add(1, 610101, 63, true);
      add(2, 610100, 0, false);
      add(3, 610100, 63, false);
      add(4, 610101, 63, false);
      add(5, 610100, 0, true);
      add(6, 610100, 0, true);
      add(7, 610100, 0, false);
      add(8, 610100, 1, true);
      add(9, 610100, 1, false, true);
      add(10, 610100, 1, false);
      add(11, 610100, 2, true);
      add(40, 610100, 2, false);
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float sample : samples) dec.process_discriminator_sample(sample, on_msg, &cap);
      CHECK(cap.msgs.size() == 13);
      if (cap.msgs.size() == 13) {
        auto link = [&](size_t i) { return cap.msgs[i].flex_binary_header.association; };
        CHECK(link(0) != 0 && link(1) != 0 && link(0) != link(1));
        CHECK(link(2) == 0 && link(3) == link(0) && link(4) == link(1));
        CHECK(link(5) != 0 && link(6) == 0 && link(7) == 0);
        CHECK(link(8) != 0 && link(9) == 0 && link(10) == 0);
        CHECK(link(11) != 0 && link(12) == 0);
        for (const auto& m : cap.msgs) CHECK(m.payload_bit_len == 16 && std::strcmp(m.text, "4142") == 0);
      }
    }

    // 9a. All 256 byte values (0x00..0xFF) across two 128-byte vtype=6 B=8 messages
    for (int half = 0; half < 2; ++half) {
      uint8_t orig[128]{};
      for (int i = 0; i < 128; ++i) orig[i] = static_cast<uint8_t>(half * 128 + i);
      const std::vector<uint8_t> bits = bytes_to_lsb_bits(orig, sizeof(orig));
      std::vector<float> samples;
      append_bin_frag(samples, static_cast<uint8_t>(half), 610001u + static_cast<uint32_t>(half),
                      false, 1u, 3u, 0u, bits, 8u, bin_sig(bits));
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        const auto& m = cap.msgs[0];
        CHECK(m.uncorrectable_words == 0);
        CHECK(m.payload_bit_len == 1024u);
        uint8_t dec_bytes[256]{};
        const auto ar = orcsdr::pager_app::classify_and_decode(
            m.vector_type, m.text, m.text_length, m.incomplete, m.frag_gap, m.truncated,
            dec_bytes, sizeof(dec_bytes), m.payload_bit_len);
        CHECK(ar.error == orcsdr::pager_app::DecodeError::ok);
        CHECK(ar.decoded_bytes == 128 && ar.payload_bits == 1024);
        CHECK(std::memcmp(dec_bytes, orig, 128) == 0);
      }
    }

    // 9b. Varying lengths & exact 21-bit word-boundary trailing bytes (21B ending in 0x00, 0xFF, 0x0F, 0xF0, 0x01, 0xFE)
    const size_t test_lens[] = {1, 2, 3, 4, 5, 6, 7, 8, 15, 16, 17, 20, 21, 22, 32};
    for (size_t L : test_lens) {
      std::vector<uint8_t> orig(L);
      for (size_t i = 0; i < L; ++i) orig[i] = static_cast<uint8_t>((i * 37u + L * 13u + 5u) & 0xFFu);
      const std::vector<uint8_t> bits = bytes_to_lsb_bits(orig.data(), L);
      std::vector<float> samples;
      append_bin_frag(samples, 2u, 610100u + static_cast<uint32_t>(L), false, 2u, 3u, 0u, bits, 8u, bin_sig(bits));
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        const auto& m = cap.msgs[0];
        CHECK(m.uncorrectable_words == 0);
        CHECK(m.payload_bit_len == L * 8u);
        uint8_t dec_bytes[64]{};
        const auto ar = orcsdr::pager_app::classify_and_decode(
            m.vector_type, m.text, m.text_length, m.incomplete, m.frag_gap, m.truncated,
            dec_bytes, sizeof(dec_bytes), m.payload_bit_len);
        CHECK(ar.error == orcsdr::pager_app::DecodeError::ok && ar.decoded_bytes == L);
        CHECK(std::memcmp(dec_bytes, orig.data(), L) == 0);
      }
    }

    const uint8_t boundary_tails[] = {0x00u, 0xFFu, 0x0Fu, 0xF0u, 0x01u, 0xFEu};
    for (uint8_t tail : boundary_tails) {
      uint8_t orig[21]{};  // 21 bytes = 168 bits = exact 8 words
      for (int i = 0; i < 20; ++i) orig[i] = static_cast<uint8_t>(0xA0u + i);
      orig[20] = tail;
      const std::vector<uint8_t> bits = bytes_to_lsb_bits(orig, 21);
      std::vector<float> samples;
      append_bin_frag(samples, 3u, 610200u + tail, false, 3u, 3u, 0u, bits, 8u, bin_sig(bits));
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        const auto& m = cap.msgs[0];
        CHECK(m.uncorrectable_words == 0);
        CHECK(m.payload_bit_len == 168u);
        uint8_t dec_bytes[32]{};
        const auto ar = orcsdr::pager_app::classify_and_decode(
            m.vector_type, m.text, m.text_length, m.incomplete, m.frag_gap, m.truncated,
            dec_bytes, sizeof(dec_bytes), m.payload_bit_len);
        CHECK(ar.error == orcsdr::pager_app::DecodeError::ok && ar.decoded_bytes == 21);
        CHECK(std::memcmp(dec_bytes, orig, 21) == 0);
      }
    }

    // 9c. Odd-nibble payloads (B=4: 21 nibbles = 84 bits exact word end with 'F' + Rule 3 word) & B=1 (17 bits) & B=7 (28 bits)
    {
      // B=4, 21 nibbles (84 bits = 4 words), ending in 'F' (all 1s -> Rule 3 extra 0x000000 word)
      const uint8_t b4_nibs[21] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,1,2,3,4,5,15};
      std::vector<uint8_t> bits(84, 0u);
      for (int i = 0; i < 21; ++i) {
        for (int b = 0; b < 4; ++b) bits[static_cast<size_t>(i * 4 + b)] = (b4_nibs[i] >> b) & 1u;
      }
      std::vector<float> samples;
      append_bin_frag(samples, 4u, 610300u, false, 4u, 3u, 0u, bits, 4u, bin_sig(bits));
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        const auto& m = cap.msgs[0];
        CHECK(m.uncorrectable_words == 0);
        CHECK(m.payload_bit_len == 84u);
        CHECK(std::strcmp(m.text, "21436587A9CBED1F3254F") == 0);
        uint8_t dec_bytes[16]{};
        const auto ar = orcsdr::pager_app::classify_and_decode(
            m.vector_type, m.text, m.text_length, m.incomplete, m.frag_gap, m.truncated,
            dec_bytes, sizeof(dec_bytes), m.payload_bit_len);
        CHECK(ar.error == orcsdr::pager_app::DecodeError::ok);
        CHECK(ar.format == orcsdr::pager_app::PayloadFormat::binary_unaligned);
        CHECK(ar.decoded_bytes == 11 && ar.payload_bits == 84);
        CHECK(dec_bytes[0] == 0x21 && dec_bytes[9] == 0x54 && dec_bytes[10] == 0x0F);
      }

      // B=1, 17 bits
      std::vector<uint8_t> b1_bits = {1,0,1,1, 0,1,0,1, 0,0,1,1, 1,1,0,0, 1};
      samples.clear();
      append_bin_frag(samples, 5u, 610301u, false, 5u, 3u, 0u, b1_bits, 1u, bin_sig(b1_bits));
      orcsdr::pocsag::Decoder dec1;
      Capture cap1;
      for (float s : samples) dec1.process_discriminator_sample(s, on_msg, &cap1);
      CHECK(cap1.msgs.size() == 1);
      if (cap1.msgs.size() == 1) {
        CHECK(cap1.msgs[0].uncorrectable_words == 0);
        CHECK(cap1.msgs[0].payload_bit_len == 17u);
      }

      // B=7, 28 bits
      std::vector<uint8_t> b7_bits(28, 0u);
      for (size_t i = 0; i < 28; ++i) b7_bits[i] = static_cast<uint8_t>((i * 3u + 1u) & 1u);
      samples.clear();
      append_bin_frag(samples, 6u, 610302u, false, 6u, 3u, 0u, b7_bits, 7u, bin_sig(b7_bits));
      orcsdr::pocsag::Decoder dec7;
      Capture cap7;
      for (float s : samples) dec7.process_discriminator_sample(s, on_msg, &cap7);
      CHECK(cap7.msgs.size() == 1);
      if (cap7.msgs.size() == 1) {
        CHECK(cap7.msgs[0].uncorrectable_words == 0);
        CHECK(cap7.msgs[0].payload_bit_len == 28u);
      }
    }

    // 9d. Multi-fragment binary across word/nibble/byte boundaries + OOO + dup + corrupted K/S + long addr
    {
      // B=8, 11 bytes = 88 bits: Frag 0 carries 7 bytes (56 bits in 3 words = 63 bits, 7 unused bits stripped),
      // Frag 1 carries 4 bytes (32 bits in 2 words + 10 fill bits). Whole-message S passes!
      const uint8_t orig[11] = {0x10, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF, 0xFE, 0xDC, 0xBA};
      const std::vector<uint8_t> full_bits = bytes_to_lsb_bits(orig, 11);
      const std::vector<uint8_t> f0_bits(full_bits.begin(), full_bits.begin() + 56);
      const std::vector<uint8_t> f1_bits(full_bits.begin() + 56, full_bits.end());
      const uint8_t sig = bin_sig(full_bits);

      std::vector<float> samples;
      append_bin_frag(samples, 7u, 610400u, false, 7u, 3u, 1u, f0_bits, 8u, sig);
      append_bin_frag(samples, 8u, 610400u, false, 7u, 0u, 0u, f1_bits, 8u, 0u);
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        const auto& m = cap.msgs[0];
        CHECK(!m.frag_gap && !m.incomplete && m.uncorrectable_words == 0);
        CHECK(m.payload_bit_len == 88u);
        CHECK(std::strcmp(m.text, "1023456789ABCDEFFEDCBA") == 0);
        CHECK(m.flex_binary_header.number() == 7);
        CHECK(m.flex_binary_header.first_fragment() == 3 && m.flex_binary_header.last_fragment() == 0);
        CHECK(!m.flex_binary_header.continued());
        CHECK(m.flex_binary_header.fragment_checksum == orcsdr::flex::Integrity::passed);
        CHECK(m.flex_binary_header.message_signature == orcsdr::flex::Integrity::passed);
      }

      // B=1, 4 bytes = 32 bits split at 21 + 11 bits (crossing byte boundary!)
      const uint8_t b1_orig[4] = {0x9A, 0xBC, 0xDE, 0xF1};
      const std::vector<uint8_t> b1_full = bytes_to_lsb_bits(b1_orig, 4);
      const std::vector<uint8_t> b1_f0(b1_full.begin(), b1_full.begin() + 21);
      const std::vector<uint8_t> b1_f1(b1_full.begin() + 21, b1_full.end());
      samples.clear();
      append_bin_frag(samples, 9u, 610401u, false, 8u, 3u, 1u, b1_f0, 1u, bin_sig(b1_full));
      append_bin_frag(samples, 10u, 610401u, false, 8u, 0u, 0u, b1_f1, 1u, 0u);
      orcsdr::pocsag::Decoder dec_b1;
      Capture cap_b1;
      for (float s : samples) dec_b1.process_discriminator_sample(s, on_msg, &cap_b1);
      CHECK(cap_b1.msgs.size() == 1);
      if (cap_b1.msgs.size() == 1) {
        CHECK(cap_b1.msgs[0].uncorrectable_words == 0 && cap_b1.msgs[0].payload_bit_len == 32u);
        CHECK(std::strcmp(cap_b1.msgs[0].text, "9ABCDEF1") == 0);
      }

      // OOO (3 -> 1 -> 0) across 3 fragments (non-final frags packed full: 5B=40b in 42b words, <8 unused)
      const uint8_t ooo_orig[12] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC};
      const std::vector<uint8_t> ooo_full = bytes_to_lsb_bits(ooo_orig, 12);
      const std::vector<uint8_t> ooo_f0(ooo_full.begin(), ooo_full.begin() + 40);
      const std::vector<uint8_t> ooo_f1(ooo_full.begin() + 40, ooo_full.begin() + 80);
      const std::vector<uint8_t> ooo_f2(ooo_full.begin() + 80, ooo_full.end());
      samples.clear();
      append_bin_frag(samples, 11u, 610402u, false, 9u, 3u, 1u, ooo_f0, 8u, bin_sig(ooo_full));
      append_bin_frag(samples, 12u, 610402u, false, 9u, 1u, 0u, ooo_f2, 8u, 0u);
      append_bin_frag(samples, 13u, 610402u, false, 9u, 0u, 1u, ooo_f1, 8u, 0u);
      orcsdr::pocsag::Decoder dec_ooo;
      Capture cap_ooo;
      for (float s : samples) dec_ooo.process_discriminator_sample(s, on_msg, &cap_ooo);
      CHECK(cap_ooo.msgs.size() == 1);
      if (cap_ooo.msgs.size() == 1) {
        CHECK(!cap_ooo.msgs[0].frag_gap && cap_ooo.msgs[0].uncorrectable_words == 0);
        CHECK(std::strcmp(cap_ooo.msgs[0].text, "112233445566778899AABBCC") == 0);
      }

      // Corrupted signature S on multi-fragment -> bad_words > 0
      samples.clear();
      append_bin_frag(samples, 14u, 610403u, false, 10u, 3u, 1u, f0_bits, 8u, static_cast<uint8_t>(sig ^ 0xFFu));
      append_bin_frag(samples, 15u, 610403u, false, 10u, 0u, 0u, f1_bits, 8u, 0u);
      orcsdr::pocsag::Decoder dec_badsig;
      Capture cap_badsig;
      for (float s : samples) dec_badsig.process_discriminator_sample(s, on_msg, &cap_badsig);
      CHECK(cap_badsig.msgs.size() == 1);
      if (cap_badsig.msgs.size() == 1) {
        CHECK(cap_badsig.msgs[0].uncorrectable_words > 0);
        CHECK(cap_badsig.msgs[0].flex_binary_header.message_signature == orcsdr::flex::Integrity::failed);
        CHECK(cap_badsig.msgs[0].flex_binary_header.fragment_checksum == orcsdr::flex::Integrity::passed);
      }

      // Corrupted K checksum -> bad_words > 0
      samples.clear();
      append_bin_frag(samples, 16u, 610404u, false, 11u, 3u, 0u, full_bits, 8u, sig, true);
      orcsdr::pocsag::Decoder dec_badk;
      Capture cap_badk;
      for (float s : samples) dec_badk.process_discriminator_sample(s, on_msg, &cap_badk);
      CHECK(cap_badk.msgs.size() == 1);
      if (cap_badk.msgs.size() == 1) {
        CHECK(cap_badk.msgs[0].uncorrectable_words > 0);
        CHECK(cap_badk.msgs[0].flex_binary_header.fragment_checksum == orcsdr::flex::Integrity::failed);
        CHECK(cap_badk.msgs[0].flex_binary_header.message_signature == orcsdr::flex::Integrity::not_checked);
      }
    }

    // 9e. End-to-end FLEX vtype=6 -> KeyRing::decrypt_transport(TransportEncoding::hex)
    {
      const uint8_t key[16] = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
                               0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
      const char* plain = "FLEX BIN HEX E2E";  // 16 bytes + 16 PKCS7 = 32 bytes
      uint8_t padded[32]{};
      std::memcpy(padded, plain, 16);
      std::memset(padded + 16, 16, 16);
      uint8_t ct[32]{};
      orcsdr::pocsag_keys::aes_encrypt_block(key, 16, padded, ct);
      orcsdr::pocsag_keys::aes_encrypt_block(key, 16, padded + 16, ct + 16);

      const std::vector<uint8_t> ct_bits = bytes_to_lsb_bits(ct, 32);
      std::vector<float> samples;
      append_bin_frag(samples, 17u, 610500u, false, 12u, 3u, 0u, ct_bits, 8u, bin_sig(ct_bits));
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        const auto& m = cap.msgs[0];
        CHECK(m.uncorrectable_words == 0 && m.payload_bit_len == 256u);
        CHECK(m.app.transport == orcsdr::pager_app::TransportEncoding::hex);
        orcsdr::pocsag_keys::KeyRing ring;
        const char* cfg = "610500,aes128,ecb,2b7e151628aed2a6abf7158809cf4f3c,pkcs7\n";
        CHECK(ring.load_from_text(cfg, std::strlen(cfg)) == 1);
        uint8_t raw_out[64]{};
        char disp_out[128]{};
        const auto dr = ring.decrypt_transport(
            m.capcode, m.app.transport, m.text, m.text_length,
            raw_out, sizeof(raw_out), disp_out, sizeof(disp_out));
        CHECK(dr.status == orcsdr::pocsag_keys::DecryptStatus::candidate_plaintext);
        CHECK(std::strcmp(disp_out, plain) == 0);
      }
    }

    // 9f. Audit hardening regressions:
    // - ARIB bit 12 / bits 8..11 alongside G1.9 bit 8 / bits 9..12
    // - Empty 0-data-word binary message (hdr1 + hdr2, S=0xFF)
    // - Stale FragSlot eviction on complete frag=3,cont=0 for same (capcode, msg_n)
    // - Corrupted OOO fragment does not poison clean OOO retransmission
    // - H=1 + H=0 (B=8) non-transparent data does not pair; group addr excluded
    // - FIW cycle 14 -> 0 rollover + missed-frame expiration
    {
      // ARIB bit 12 + empty 0-bit binary message
      std::vector<float> samples;
      append_bin_frag(samples, 0, 610600, false, 15, 3, 0, {}, 8, 0xFFu, false, 0x1F00u);
      orcsdr::pocsag::Decoder dec;
      Capture cap;
      for (float s : samples) dec.process_discriminator_sample(s, on_msg, &cap);
      CHECK(cap.msgs.size() == 1);
      if (cap.msgs.size() == 1) {
        const auto& h = cap.msgs[0].flex_binary_header;
        CHECK(h.status_bit() && h.arib_status_bit() && h.arib_reserved() == 0xFu);
        CHECK(cap.msgs[0].payload_bit_len == 0 && cap.msgs[0].text_length == 0);
        CHECK(h.fragment_checksum == orcsdr::flex::Integrity::passed);
        CHECK(h.message_signature == orcsdr::flex::Integrity::passed);
      }

      // Stale slot eviction when a complete message arrives for same (capcode, msg_n)
      const uint8_t part0[] = {0x11, 0x22};
      const uint8_t full_new[] = {0x33, 0x44};
      const auto p0_bits = bytes_to_lsb_bits(part0, sizeof(part0));
      const auto fn_bits = bytes_to_lsb_bits(full_new, sizeof(full_new));
      samples.clear();
      append_bin_frag(samples, 1, 610601, false, 4, 3, 1, p0_bits, 8, bin_sig(p0_bits));
      append_bin_frag(samples, 2, 610601, false, 4, 3, 0, fn_bits, 8, bin_sig(fn_bits));
      for (int f = 3; f <= 30; ++f) {
        append_bin_frag(samples, static_cast<uint8_t>(f), 610699, false, 1, 3, 0, fn_bits, 8, bin_sig(fn_bits));
      }
      orcsdr::pocsag::Decoder dec_evict;
      Capture cap_evict;
      for (float s : samples) dec_evict.process_discriminator_sample(s, on_msg, &cap_evict);
      size_t count_610601 = 0;
      for (const auto& m : cap_evict.msgs) {
        if (m.capcode == 610601) ++count_610601;
      }
      CHECK(count_610601 == 1);

      // Corrupted OOO fragment followed by clean retransmission of that OOO fragment
      const uint8_t ooo_bytes[] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
      const auto ooo_all = bytes_to_lsb_bits(ooo_bytes, sizeof(ooo_bytes));
      const std::vector<uint8_t> of0(ooo_all.begin(), ooo_all.begin() + 16);
      const std::vector<uint8_t> of1(ooo_all.begin() + 16, ooo_all.begin() + 32);
      const std::vector<uint8_t> of2(ooo_all.begin() + 32, ooo_all.end());
      samples.clear();
      append_bin_frag(samples, 5, 610602, false, 9, 3, 1, of0, 8, bin_sig(ooo_all));
      append_bin_frag(samples, 6, 610602, false, 9, 1, 0, of2, 8, 0, true);   // corrupted K on OOO frag 1
      append_bin_frag(samples, 7, 610602, false, 9, 1, 0, of2, 8, 0, false);  // clean retransmission of OOO frag 1
      append_bin_frag(samples, 8, 610602, false, 9, 0, 1, of1, 8, 0, false);  // in-order frag 0 drains clean OOO
      orcsdr::pocsag::Decoder dec_ooo_rec;
      Capture cap_ooo_rec;
      for (float s : samples) dec_ooo_rec.process_discriminator_sample(s, on_msg, &cap_ooo_rec);
      CHECK(cap_ooo_rec.msgs.size() == 1);
      if (cap_ooo_rec.msgs.size() == 1) {
        const auto& m = cap_ooo_rec.msgs[0];
        CHECK(m.uncorrectable_words == 0);
        CHECK(m.duplicate_frags == 1);
        CHECK(m.flex_binary_header.fragment_checksum == orcsdr::flex::Integrity::passed);
        CHECK(m.flex_binary_header.message_signature == orcsdr::flex::Integrity::passed);
        CHECK(std::strcmp(m.text, "102030405060") == 0);
      }

      // A retransmission that fails K never displaces the clean copy: initial (after a continuation),
      // in-order continuation, and a buffered final out-of-order fragment.
      for (int scenario = 0; scenario < 3; ++scenario) {
        samples.clear();
        append_bin_frag(samples, 5, 610606, false, 9, 3, 1, of0, 8, bin_sig(ooo_all));
        if (scenario == 2) {
          append_bin_frag(samples, 6, 610606, false, 9, 1, 0, of2, 8, 0, false);
          append_bin_frag(samples, 7, 610606, false, 9, 1, 0, of2, 8, 0, true);
          append_bin_frag(samples, 8, 610606, false, 9, 0, 1, of1, 8, 0, false);
        } else {
          append_bin_frag(samples, 6, 610606, false, 9, 0, 1, of1, 8, 0, false);
          if (scenario == 0) append_bin_frag(samples, 7, 610606, false, 9, 3, 1, of0, 8, bin_sig(ooo_all), true);
          else append_bin_frag(samples, 7, 610606, false, 9, 0, 1, of1, 8, 0, true);
          append_bin_frag(samples, 8, 610606, false, 9, 1, 0, of2, 8, 0, false);
        }
        orcsdr::pocsag::Decoder dec_keep;
        Capture cap_keep;
        for (float s : samples) dec_keep.process_discriminator_sample(s, on_msg, &cap_keep);
        CHECK(cap_keep.msgs.size() == 1);
        if (cap_keep.msgs.size() == 1) {
          const auto& m = cap_keep.msgs[0];
          CHECK(!m.frag_gap && !m.incomplete && m.uncorrectable_words == 0 && m.duplicate_frags == 1);
          CHECK(m.flex_binary_header.message_signature == orcsdr::flex::Integrity::passed);
          CHECK(std::strcmp(m.text, "102030405060") == 0);
        }
      }

      // A clean copy of a fragment first received with a bad K is not appended a second time.
      {
        samples.clear();
        append_bin_frag(samples, 5, 610608, false, 9, 3, 1, of0, 8, bin_sig(ooo_all));
        append_bin_frag(samples, 6, 610608, false, 9, 0, 1, of1, 8, 0, true);
        append_bin_frag(samples, 7, 610608, false, 9, 0, 1, of1, 8, 0, false);
        append_bin_frag(samples, 8, 610608, false, 9, 1, 0, of2, 8, 0, false);
        orcsdr::pocsag::Decoder dec_late;
        Capture cap_late;
        for (float s : samples) dec_late.process_discriminator_sample(s, on_msg, &cap_late);
        CHECK(cap_late.msgs.size() == 1);
        if (cap_late.msgs.size() == 1) {
          CHECK(!cap_late.msgs[0].frag_gap && cap_late.msgs[0].duplicate_frags == 1);
          CHECK(std::strcmp(cap_late.msgs[0].text, "102030405060") == 0);
        }
      }

      // A complete replacement that fails K leaves the open assembly alone.
      {
        samples.clear();
        append_bin_frag(samples, 5, 610607, false, 9, 3, 1, of0, 8, bin_sig(ooo_all));
        append_bin_frag(samples, 6, 610607, false, 9, 3, 0, of2, 8, bin_sig(of2), true);
        append_bin_frag(samples, 7, 610607, false, 9, 0, 1, of1, 8, 0, false);
        append_bin_frag(samples, 8, 610607, false, 9, 1, 0, of2, 8, 0, false);
        orcsdr::pocsag::Decoder dec_repl;
        Capture cap_repl;
        for (float s : samples) dec_repl.process_discriminator_sample(s, on_msg, &cap_repl);
        CHECK(cap_repl.msgs.size() == 2);
        if (cap_repl.msgs.size() == 2) {
          CHECK(cap_repl.msgs[0].uncorrectable_words > 0);
          CHECK(!cap_repl.msgs[1].frag_gap && cap_repl.msgs[1].uncorrectable_words == 0);
          CHECK(std::strcmp(cap_repl.msgs[1].text, "102030405060") == 0);
        }
      }

      // H=1 followed by H=0 with B=8 (not B=1) must NOT pair; group addr 2029568 excluded
      samples.clear();
      append_bin_frag(samples, 10, 610603, false, 7, 3, 0, fn_bits, 8, bin_sig(fn_bits), false, 8u);
      append_bin_frag(samples, 11, 610603, false, 7, 3, 0, fn_bits, 8, bin_sig(fn_bits), false, 0u);
      append_bin_frag(samples, 12, 2029568, false, 7, 3, 0, fn_bits, 8, bin_sig(fn_bits), false, 8u);
      append_bin_frag(samples, 13, 2029568, false, 7, 3, 0, fn_bits, 1, bin_sig(fn_bits), false, 0u);
      orcsdr::pocsag::Decoder dec_assoc;
      Capture cap_assoc;
      for (float s : samples) dec_assoc.process_discriminator_sample(s, on_msg, &cap_assoc);
      CHECK(cap_assoc.msgs.size() == 4);
      if (cap_assoc.msgs.size() == 4) {
        CHECK(cap_assoc.msgs[0].flex_binary_header.association != 0);
        CHECK(cap_assoc.msgs[1].flex_binary_header.association == 0);
        CHECK(cap_assoc.msgs[2].flex_binary_header.association == 0);
        CHECK(cap_assoc.msgs[3].flex_binary_header.association == 0);
      }

      // Option 4: has_active_fragments() tracks open multi-fragment reassembly and clears on completion or reset()
      {
        orcsdr::pocsag::Decoder dec_frag_flag;
        Capture cap_frag_flag;
        CHECK(!dec_frag_flag.has_active_fragments());

        samples.clear();
        append_bin_frag(samples, 1, 610604, false, 4, 3, 1, p0_bits, 8, bin_sig(p0_bits));
        for (float s : samples) dec_frag_flag.process_discriminator_sample(s, on_msg, &cap_frag_flag);
        CHECK(dec_frag_flag.has_active_fragments());

        samples.clear();
        append_bin_frag(samples, 2, 610604, false, 4, 0, 0, fn_bits, 8, bin_sig(fn_bits));
        for (float s : samples) dec_frag_flag.process_discriminator_sample(s, on_msg, &cap_frag_flag);
        CHECK(!dec_frag_flag.has_active_fragments());

        samples.clear();
        append_bin_frag(samples, 3, 610605, false, 5, 3, 1, p0_bits, 8, bin_sig(p0_bits));
        for (float s : samples) dec_frag_flag.process_discriminator_sample(s, on_msg, &cap_frag_flag);
        CHECK(dec_frag_flag.has_active_fragments());
        dec_frag_flag.reset();
        CHECK(!dec_frag_flag.has_active_fragments());
      }
    }
  }

  if (g_failures != 0) {
    std::fprintf(stderr, "FLEX_DECODER_TESTS FAILED (%d failures)\n", g_failures);
    return 1;
  }
  std::printf("FLEX_DECODER_TESTS PASS\n");
  return 0;
}
