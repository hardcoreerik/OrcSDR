// Host tests for the ERMES decoder. The transmitter here is written independently of the decoder (it builds batches
// from ETS 300 133-4 and shapes the 4-level signal), but both come from the same reading of the specification:
// what independently confirms the constants is checked first (the worked codewords printed in clause 6 and the
// property that the terminator and delimiter are not codewords).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "flex_test_signal.hpp"
#include "pocsag_decoder_core.hpp"

using namespace orcsdr;

static int g_fail = 0;
#define CHECK(c)                                                                  \
  do {                                                                            \
    if (!(c)) {                                                                   \
      std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                    \
      ++g_fail;                                                                   \
    }                                                                             \
  } while (0)

namespace {

constexpr double kSps = 38400.0 / 3125.0;

struct Bits {
  std::vector<uint8_t> v;
  void put(uint32_t value, int n) {
    for (int i = n - 1; i >= 0; --i) v.push_back((value >> i) & 1u);
  }
};

uint32_t bits_of(const char* s) {
  uint32_t v = 0;
  for (; *s; ++s)
    if (*s == '0' || *s == '1') v = (v << 1) | (*s - '0');
  return v;
}

const uint32_t kSw = bits_of("10 00 10 10 00 10 00 00 10 10 00 00 10 10 10");
const uint32_t kPre = bits_of("00 10 00 10 00 10 00 10 00 10 00 10 00 10 00");

struct Msg {
  Msg(uint32_t a, int c, const char* t) : local_address(a), category(c), text(t) {}
  uint32_t local_address;  // 22 bits
  int category;            // 1 numeric, 2 alpha, 3 transparent, 0 tone
  std::string text;
  bool external = false;
  int ait = -1;  // >= 0: additional information present, with this type (long message: 0, 1, 5, 6)
  std::vector<uint8_t> raw_bits;
};

int alpha_code(unsigned char c) {
  switch (c) {
    case '@': return 0x00;
    case '$': return 0x02;
    case 0xE9: return 0x05;  // e acute
    case 0xE4: return 0x7B;  // a diaeresis
    case 0xDF: return 0x1E;  // sharp s
    case 0xE0: return 0x7F;  // a grave
    default: return c;
  }
}

// Message words (18 bits each) for one message, without delimiters.
std::vector<uint32_t> message_words(const Msg& m, int msg_number) {
  Bits b;
  b.put(m.local_address, 22);
  b.put(msg_number, 5);
  b.put(m.external ? 1 : 0, 1);
  b.put(m.ait >= 0 ? 1 : 0, 1);  // AII
  b.put(m.ait >= 0 ? (m.ait << 4) : (m.category << 4), 7);  // AII 1: type and number; AII 0: category, urgency, alert
  if (m.external) b.put(0x123, 13);
  if (m.ait >= 0) {
    b.put(m.category, 2);
    b.put(static_cast<uint32_t>(m.text.size()), 16);
    if (m.ait == 5 || m.ait == 6) b.put(0, 7);
  }
  while (b.v.size() % 18) b.v.push_back(0);
  if (m.category == 2) {
    for (unsigned char c : m.text) b.put(alpha_code(c), 7);
    b.put(0x11, 7);
    while (b.v.size() % 18) {  // repeat the end-of-message character to fill
      static const int eom[7] = {0, 0, 1, 0, 0, 0, 1};
      static int k = 0;
      b.v.push_back(eom[k++ % 7]);
    }
  } else if (m.category == 1) {
    const char* digits = "0123456789/ U-.%";
    for (char c : m.text) b.put(static_cast<uint32_t>(std::strchr(digits, c) - digits), 4);
    while (b.v.size() % 18) b.put(0xB, 4 > (18 - b.v.size() % 18) ? (18 - b.v.size() % 18) : 4);
  } else if (m.category == 3) {
    for (uint8_t bit : m.raw_bits) b.v.push_back(bit);
    b.v.push_back(1);
    while (b.v.size() % 18) b.v.push_back(0);
  }
  std::vector<uint32_t> w;
  for (size_t i = 0; i < b.v.size(); i += 18) {
    uint32_t x = 0;
    for (int k = 0; k < 18; ++k) x = (x << 1) | b.v[i + k];
    w.push_back(x);
  }
  return w;
}

struct Flip {
  int codeword_index = -1;  // index in the transmitted batch after the synchronisation word
  std::vector<int> bits;
};

// Whole batch as a bit stream: preamble, SW, SI, SSI, addresses, APTs, codeblocks.
// close_last false: the batch runs out before the last message's closing delimiter (filler words instead).
Bits build_batch(const std::vector<Msg>& msgs, int batch_type, int num_addresses, const std::vector<Flip>& flips = {},
                 bool close_last = true) {
  std::vector<uint32_t> words;  // 30-bit words after the SW
  // system information: country 250 -> 0x..., operator 1, area 2, ETI 0, BAI 0, FSI 0, cycle 7, SSN 3, batch
  Bits si;
  si.put(0x22, 7); si.put(1, 3); si.put(2, 6); si.put(0, 1); si.put(0, 1); si.put(0, 5);
  si.put(7, 6); si.put(3, 3); si.put(batch_type, 4);
  words.push_back(ermes::encode_codeword(static_cast<uint32_t>(
      (si.v[0] << 17) | (si.v[1] << 16) | 0)));  // placeholder replaced below
  words.clear();
  uint32_t a = 0, b2 = 0;
  for (int i = 0; i < 18; ++i) a = (a << 1) | si.v[i];
  for (int i = 18; i < 36; ++i) b2 = (b2 << 1) | si.v[i];
  words.push_back(ermes::encode_codeword(a));
  words.push_back(ermes::encode_codeword(b2));
  words.push_back(ermes::encode_codeword((0u << 14) | 0x0123u));  // SSI: type 0000, 14 bits
  for (int i = 0; i < num_addresses; ++i) words.push_back(ermes::encode_codeword(0x1000u + i * 37u));
  const int j = 9 - (4 + num_addresses) % 9;
  for (int i = 0; i < j; ++i) words.push_back(ermes::kAddressPartitionTerminator);
  std::vector<uint32_t> mp;  // message partition words
  int n = 1;
  for (const Msg& m : msgs) {
    mp.push_back(ermes::kMessageDelimiter);
    for (uint32_t w : message_words(m, n++)) mp.push_back(ermes::encode_codeword(w));
  }
  const uint32_t closing = close_last ? ermes::kMessageDelimiter : ermes::kAddressPartitionTerminator;
  mp.push_back(closing);
  while (mp.size() % 9) mp.push_back(closing);
  Bits out;
  out.put(kPre, 30);
  out.put(kSw, 30);
  for (const Flip& f : flips) {
    if (f.codeword_index >= 0 && f.codeword_index < static_cast<int>(words.size()))
      for (int bit : f.bits) words[f.codeword_index] ^= 1u << bit;
  }
  for (uint32_t w : words) out.put(w, 30);
  // interleave each block of nine
  const size_t base = words.size();
  for (size_t blk = 0; blk < mp.size(); blk += 9) {
    for (int col = 0; col < 30; ++col) {
      for (int row = 0; row < 9; ++row) {
        uint32_t w = mp[blk + row];
        const size_t idx = base + blk + row;
        for (const Flip& f : flips)
          if (f.codeword_index == static_cast<int>(idx))
            for (int bit : f.bits) if (bit == 29 - col) w ^= 1u << bit;
        out.v.push_back((w >> (29 - col)) & 1u);
      }
    }
  }
  return out;
}

// Dibits -> discriminator samples at 38.4 kS/s. Level step 1562.5 Hz, shaped by a short moving average.
std::vector<float> modulate(const Bits& bits, float offset_hz, bool invert, float noise_sigma, unsigned seed,
                            size_t lead_in_samples = 3000, size_t tail_samples = 3000, double sps = kSps) {
  std::mt19937 rng(seed);
  std::normal_distribution<float> gauss(0.0f, 1.0f);
  const size_t symbols = bits.v.size() / 2;
  std::vector<float> freq(static_cast<size_t>(symbols * sps) + 64, 0.0f);
  for (size_t s = 0; s < symbols; ++s) {
    const unsigned d = (bits.v[2 * s] << 1) | bits.v[2 * s + 1];
    static const int lv[4] = {-3, -1, 3, 1};
    float level = static_cast<float>(lv[d]) * (invert ? -1.0f : 1.0f);
    const size_t a = static_cast<size_t>(s * sps), e = static_cast<size_t>((s + 1) * sps);
    for (size_t i = a; i < e && i < freq.size(); ++i) freq[i] = level * 1562.5f;
  }
  std::vector<float> shaped(freq.size());
  for (size_t i = 0; i < freq.size(); ++i) {
    float acc = 0;
    int cnt = 0;
    for (int k = -4; k <= 4; ++k) {
      const long j = static_cast<long>(i) + k;
      if (j >= 0 && j < static_cast<long>(freq.size())) { acc += freq[j]; ++cnt; }
    }
    shaped[i] = acc / cnt;
  }
  std::vector<float> out;
  for (size_t i = 0; i < lead_in_samples; ++i) out.push_back(noise_sigma * gauss(rng) * 3.0f);
  for (float f : shaped) out.push_back((f + offset_hz) / 19200.0f + noise_sigma * gauss(rng));
  for (size_t i = 0; i < tail_samples; ++i) out.push_back(noise_sigma * gauss(rng) * 3.0f);
  return out;
}

struct Result {
  std::vector<pocsag::Message> msgs;
  pocsag::Stats stats;
  bool ever_locked = false;
};

void on_msg(const pocsag::Message& m, void* ctx) { static_cast<Result*>(ctx)->msgs.push_back(m); }

Result run(const std::vector<float>& samples) {
  Result r;
  ermes::Decoder d;
  pocsag::Stats stats{};
  for (float s : samples) {
    d.process_sample(s, &stats, on_msg, &r);
    if (d.locked()) r.ever_locked = true;
  }
  r.stats = stats;
  return r;
}

std::vector<Msg> sample_messages() {
  Msg a{0x2468AC, 2, "HELLO ERMES 123: caf\xE9 stra\xDF" "e"};
  Msg n{0x0F00B1, 1, "0123456789 -./%"};
  Msg t{0x12345E, 0, ""};
  return {a, n, t};
}

// One POCSAG alphanumeric page at 1200 baud (ITU-R M.584): preamble, one batch, 4.5 kHz deviation, 1 = lower frequency.
// The page must fit in the batch: use a capcode in an early frame (capcode modulo 8).
std::vector<float> pocsag_page(uint32_t capcode, const char* text) {
  const auto codeword = [](uint32_t info21) {
    uint32_t w = info21 << 11, r = w;
    for (int i = 31; i >= 11; --i) if ((r >> i) & 1u) r ^= 0x769u << (i - 10);
    w |= r & 0x7FEu;
    uint32_t parity = 0;
    for (int i = 1; i < 32; ++i) parity ^= (w >> i) & 1u;
    return w | parity;
  };
  std::vector<uint32_t> batch(16, pocsag::kIdleWord);
  size_t at = (capcode & 7u) * 2u;
  batch[at++] = codeword(((capcode >> 3) << 2) | 3u);
  uint32_t data = 0;
  int bits = 0;
  for (const char* c = text; *c; ++c)
    for (int i = 0; i < 7; ++i) {
      data = (data << 1) | ((static_cast<unsigned>(*c) >> i) & 1u);
      if (++bits == 20) { batch.at(at++) = codeword((1u << 20) | data); data = 0; bits = 0; }
    }
  if (bits) batch.at(at++) = codeword((1u << 20) | (data << (20 - bits)));
  Bits b;
  for (int i = 0; i < 576; ++i) b.v.push_back(i % 2 == 0);
  b.put(pocsag::kSyncWord, 32);
  for (uint32_t w : batch) b.put(w, 32);
  std::vector<float> out;
  for (uint8_t bit : b.v) out.insert(out.end(), 32, bit ? -4500.0f / 19200.0f : 4500.0f / 19200.0f);
  return out;
}

}  // namespace

int main() {
  // 1. Worked examples printed in ETS 300 133-4 clause 6 (not produced by this code's own logic).
  CHECK(ermes::encode_codeword(1) == bits_of("000000000000000001 101011001101"));
  CHECK(ermes::encode_codeword(0x3FFFF) == bits_of("111111111111111111 110001001011"));
  // 2. Terminator and delimiter are not codewords and are far from every codeword.
  uint32_t tmp = 0;
  CHECK(ermes::correct_codeword(ermes::kAddressPartitionTerminator, &tmp) < 0);
  CHECK(ermes::correct_codeword(ermes::kMessageDelimiter, &tmp) < 0);
  for (uint32_t m = 0; m < 3000; ++m) {
    const uint32_t w = ermes::encode_codeword(m * 87u);
    CHECK(ermes::correct_codeword(w, &tmp) == 0 && tmp == w);
    CHECK(ermes::correct_codeword(w ^ 0x00040010u, &tmp) == 2 && tmp == w);
    CHECK(ermes::correct_codeword(w ^ 0x00000100u, &tmp) == 1 && tmp == w);
    CHECK(ermes::correct_codeword(w ^ 0x20000000u ^ 0x1u ^ 0x400u, &tmp) < 0 ||
          tmp != w);  // three errors must never be reported as the original
  }

  const std::vector<Msg> msgs = sample_messages();
  {
    Result r = run(modulate(build_batch(msgs, 5, 3), 0, false, 0.0f, 1));
    CHECK(r.ever_locked);
    CHECK(r.msgs.size() == 3);
    if (r.msgs.size() == 3) {
      CHECK(r.msgs[0].is_ermes && r.msgs[0].type == pocsag::MessageType::alpha);
      CHECK(r.msgs[0].capcode == 0x2468AC);
      CHECK(r.msgs[0].app.payload_bits == 28 * 7);  // 28 codes (two are non-ASCII, two bytes each in UTF-8)
      CHECK(std::strcmp(r.msgs[0].text, "HELLO ERMES 123: caf\xC3\xA9 stra\xC3\x9F" "e") == 0);
      CHECK(r.msgs[1].type == pocsag::MessageType::numeric && std::strcmp(r.msgs[1].text, "0123456789 -./%") == 0);
      CHECK(r.msgs[2].type == pocsag::MessageType::tone_only && r.msgs[2].capcode == 0x12345E);
      CHECK(r.msgs[0].uncorrectable_words == 0 && r.msgs[0].corrected_bits == 0);
    }
    CHECK(r.stats.detected_baud == 6250);
  }
  // Carrier offset up to +-3.5 kHz (an RTL-SDR at 169 MHz is within a few kHz), both polarities.
  for (float off : {-3500.0f, -1200.0f, 2500.0f, 3500.0f}) {
    for (bool inv : {false, true}) {
      Result r = run(modulate(build_batch(msgs, 2, 17), off, inv, 0.0f, 2));
      CHECK(r.msgs.size() == 3);
      if (!r.msgs.empty()) CHECK(r.msgs[0].inverted == inv);
    }
  }
  // Several batches back to back with different address counts.
  {
    Bits all = build_batch({msgs[0]}, 0, 0);
    Bits b2 = build_batch({msgs[1]}, 1, 5);
    Bits b3 = build_batch({msgs[0], msgs[1]}, 2, 139 > 20 ? 20 : 0);
    all.v.insert(all.v.end(), b2.v.begin(), b2.v.end());
    all.v.insert(all.v.end(), b3.v.begin(), b3.v.end());
    Result r = run(modulate(all, 800.0f, false, 0.0f, 3));
    CHECK(r.msgs.size() == 4);
    CHECK(r.stats.batches_synced == 3);
  }
  // Transparent data
  {
    Msg t{0x00ABCD, 3, ""};
    t.raw_bits = {1, 0, 1, 1, 0, 0, 1, 0, 1, 1, 1, 1};
    Result r = run(modulate(build_batch({t}, 4, 2), 0, false, 0.0f, 4));
    CHECK(r.msgs.size() == 1 && r.msgs[0].type == pocsag::MessageType::raw);
    if (!r.msgs.empty()) CHECK(r.msgs[0].payload_bit_len == 12 && std::strcmp(r.msgs[0].text, "B2F") == 0);
    if (!r.msgs.empty()) CHECK(r.msgs[0].app.decoded_bytes == 2 && !r.msgs[0].app.aligned16 &&
                                 r.msgs[0].app.format == orcsdr::pager_app::PayloadFormat::binary_unaligned);
  }
  // Bit errors in message codewords are corrected, and counted; a destroyed word is reported, not hidden.
  {
    std::vector<Flip> f;
    const int base = 3 + 4 + 5;  // SI,SI,SSI, 4 addresses, 5 APTs (I=4,J=1?) computed below
    (void)base;
    Bits clean = build_batch({msgs[0]}, 3, 4);
    const int j = 9 - (4 + 4) % 9;
    const int first_msg_word = 3 + 4 + j + 2;  // after delimiter and the two header words
    f.push_back({first_msg_word, {3, 11}});
    f.push_back({first_msg_word + 1, {20}});
    Result r = run(modulate(build_batch({msgs[0]}, 3, 4, f), 0, false, 0.0f, 5));
    CHECK(r.msgs.size() == 1);
    if (!r.msgs.empty()) {
      CHECK(r.msgs[0].corrected_bits == 3);
      CHECK(r.msgs[0].uncorrectable_words == 0);
      CHECK(std::strncmp(r.msgs[0].text, "HELLO", 5) == 0);
    }
    std::vector<Flip> g;
    g.push_back({first_msg_word + 1, {0, 1, 2, 3, 4, 5, 6, 7}});
    Result r2 = run(modulate(build_batch({msgs[0]}, 3, 4, g), 0, false, 0.0f, 6));
    CHECK(r2.msgs.size() == 1);
    if (!r2.msgs.empty()) CHECK(r2.msgs[0].uncorrectable_words == 1 && std::strchr(r2.msgs[0].text, '?') != nullptr);
    (void)clean;
    // A destroyed header means the text cannot be attributed to anyone: nothing is reported, and it is counted.
    std::vector<Flip> h;
    h.push_back({first_msg_word, {0, 1, 2, 3, 4, 5, 6, 7}});
    Result r3 = run(modulate(build_batch({msgs[0]}, 3, 4, h), 0, false, 0.0f, 8));
    CHECK(r3.msgs.empty() && r3.stats.addresses_dropped == 1);
  }
  // Long alphanumeric page: payload_bits counts every 7-bit code received (the end marker excluded).
  {
    std::string big_text;
    for (int i = 0; i < 300; ++i) big_text += "\xE9";  // Latin-1 e-acute: one code each, two UTF-8 bytes shown: 600 > 512
    Msg big{0x00ABCD, 2, big_text.c_str()};
    Result r = run(modulate(build_batch({big}, 3, 4), 0, false, 0.0f, 16));
    CHECK(r.msgs.size() == 1 && r.msgs[0].truncated && r.msgs[0].app.payload_bits == 300 * 7);
  }
  // A page whose end-of-message character arrived is complete, even if the batch ended before its delimiter.
  {
    Bits two = build_batch({msgs[0]}, 3, 4, {}, false);
    const Bits next = build_batch({msgs[1]}, 4, 4);  // its synchronisation word is what ends the first batch
    two.v.insert(two.v.end(), next.v.begin(), next.v.end());
    Result r = run(modulate(two, 0, false, 0.0f, 17));
    CHECK(r.msgs.size() == 2 && !r.msgs[0].incomplete);
  }
  // Fade regression 1: early burst that recovered before the final fade is NOT trimmed away.
  {
    const std::string sent(300, 'A');
    Msg big{0x00ABCD, 2, sent.c_str()};
    std::vector<Flip> burst;
    for (int w = 18; w <= 21; ++w) burst.push_back({w, {0, 1, 2, 3, 4, 5, 6, 7}});
    Bits b = build_batch({big}, 3, 4, burst);
    b.v.resize((b.v.size() * 6 / 10) & ~size_t{1});
    Result r = run(modulate(b, 0, false, 0.02f, 25, 3000, 38400 * 3));
    CHECK(r.msgs.size() == 1);
    if (r.msgs.size() == 1) {
      CHECK(r.msgs[0].incomplete && r.msgs[0].text_length > 100 && r.msgs[0].uncorrectable_words >= 4);
      CHECK(std::strspn(r.msgs[0].text, "A?") == r.msgs[0].text_length);
    }
  }
  // Fade regression 2: complete 300-char page whose closing delimiter faded keeps all 300 chars and EOM.
  {
    const std::string sent(300, 'A');
    Msg big{0x00ABCD, 2, sent.c_str()};
    Bits b = build_batch({big}, 3, 4, {}, false);
    Result r = run(modulate(b, 0, false, 0.02f, 26, 3000, 38400 * 3));
    CHECK(r.msgs.size() == 1);
    if (r.msgs.size() == 1) {
      CHECK(!r.msgs[0].incomplete && r.msgs[0].text_length == 300);
    }
  }
  // Unreadable delimiter between two alpha pages: the second page is counted as dropped, never silently hidden.
  {
    Msg p1{0x00ABCD, 2, "FIRST PAGE"};
    Msg p2{0x00ABCE, 2, "SECOND PAGE"};
    const int base = 3 + 4 + (9 - (4 + 4) % 9);  // SI (2) + SSI (1) + 4 addresses + APT filler
    const int delim_word = base + 1 + static_cast<int>(message_words(p1, 1).size());
    std::vector<Flip> bad_delim = {{delim_word, {0, 1, 2, 4}}};
    Result r = run(modulate(build_batch({p1, p2}, 3, 4, bad_delim), 0, false, 0.0f, 31));
    CHECK(r.msgs.size() == 1 && std::strcmp(r.msgs[0].text, "FIRST PAGE") == 0);
    CHECK(r.stats.addresses_dropped >= 1);
  }
  // Truncated numeric page: display stops at 511 chars, but payload_bits counts every received digit.
  {
    const std::string digits(700, '5');
    Msg num{0x00ABCD, 1, digits.c_str()};
    Result r = run(modulate(build_batch({num}, 3, 4), 0, false, 0.0f, 32));
    CHECK(r.msgs.size() == 1 && r.msgs[0].truncated);
    if (r.msgs.size() == 1) {
      CHECK(r.msgs[0].text_length == 511 && r.msgs[0].app.decoded_bytes == 511);
      CHECK(r.msgs[0].app.payload_bits == 700 * 4);
    }
  }
  // The signal fades in the middle of a long page: what is shown is the page's own text, not decoded noise.
  for (unsigned seed = 20; seed < 40; ++seed) {
    const std::string sent(300, 'A');
    Msg big{0x00ABCD, 2, sent.c_str()};
    Bits b = build_batch({big}, 3, 4);
    b.v.resize((b.v.size() * 6 / 10) & ~size_t{1});
    Result r = run(modulate(b, 0, false, 0.02f, seed, 3000, 38400 * 3));
    CHECK(r.msgs.size() == 1);
    if (r.msgs.size() != 1) continue;
    CHECK(r.msgs[0].incomplete && r.msgs[0].text_length > 50);
    CHECK(std::strspn(r.msgs[0].text, "A?") == r.msgs[0].text_length);
  }
  // A synchronisation pattern whose system information is unreadable is not a batch: it is not locked on, holds
  // nothing off, and leaves no trace in the shared statistics (Burst Watch reads them).
  {
    std::vector<Flip> bad;
    for (int i = 0; i < 3; ++i) bad.push_back({i, {0, 1, 2, 3, 4, 5, 6, 7, 8}});
    Result r = run(modulate(build_batch(msgs, 3, 4, bad), 0, false, 0.0f, 13));
    CHECK(!r.ever_locked && r.msgs.empty());
    CHECK(r.stats.codewords_total == 0 && r.stats.batches_synced == 0 && r.stats.sync_misses >= 1);
  }
  // Long message whose additional header word is lost: dropped and counted, never shown as a tone page.
  for (int ait : {0, 5}) {
    for (bool ext : {false, true}) {
      Msg lm{0x00ABCD, 2, "long page piece"};
      lm.ait = ait;
      lm.external = ext;
      Result ok = run(modulate(build_batch({lm}, 3, 4), 0, false, 0.0f, 14));
      CHECK(ok.msgs.size() == 1 && ok.msgs[0].incomplete && std::strcmp(ok.msgs[0].text, "long page piece") == 0);
      // Destroy each word the additional information occupies, one at a time (words 2..4 after the two header words).
      const int first = 3 + 4 + (9 - (4 + 4) % 9) + 1;  // first message word: after SI, SSI, addresses, filler, delimiter
      const int last_word = (36 + (ext ? 13 : 0) + 18 + (ait == 5 ? 7 : 0) - 1) / 18;
      for (int w = 2; w <= last_word; ++w) {
        std::vector<Flip> f;
        f.push_back({first + w, {0, 1, 2, 3, 4, 5, 6, 7}});
        Result r = run(modulate(build_batch({lm}, 3, 4, f), 0, false, 0.0f, 15));
        CHECK(r.msgs.empty() && r.stats.addresses_dropped == 1);
      }
    }
  }
  // Noise: a moderate noise level still decodes; noise alone yields neither lock nor messages.
  {
    int ok = 0;
    for (unsigned seed = 10; seed < 20; ++seed) {
      Result r = run(modulate(build_batch(msgs, 6, 8), 1000.0f, false, 0.012f, seed));
      if (r.msgs.size() == 3 && r.msgs[0].uncorrectable_words == 0) ++ok;
    }
    std::printf("noise runs decoded cleanly: %d/10\n", ok);
    CHECK(ok >= 9);
    std::mt19937 rng(99);
    std::normal_distribution<float> gauss(0.0f, 0.35f);
    std::vector<float> noise(38400 * 60);
    for (float& s : noise) s = gauss(rng);
    Result r = run(noise);
    CHECK(!r.ever_locked && r.msgs.empty());
  }
  // The whole decoder (POCSAG + FLEX + ERMES search together) reports an ERMES message through its public entry.
  {
    Result via;
    pocsag::Decoder dec;
    for (float s : modulate(build_batch({msgs[0]}, 3, 6), 600.0f, false, 0.0f, 7))
      dec.process_discriminator_sample(s, on_msg, &via);
    CHECK(via.msgs.size() == 1 && via.msgs[0].is_ermes);
  }
  // One receiver in AUTO hears all three protocols in turn. Each page comes out once, under its own protocol, whichever
  // came before it: an ERMES lock must not hold off POCSAG or FLEX, nor they it.
  {
    const std::vector<float> ermes_page = modulate(build_batch({msgs[0]}, 3, 6), 600.0f, false, 0.0f, 7, 0, 0);
    const std::vector<float> pocsag_sent = pocsag_page(1234560u, "POCSAG PAGE");
    std::vector<float> flex_sent;
    build_flex_frame(flex_sent, 0x870Cu, 2, 1, 24, 123456u, "FLEX1600", false);
    const std::vector<float>* const sent[3] = {&ermes_page, &pocsag_sent, &flex_sent};
    const char* const text[3] = {"HELLO ERMES 123: caf\xC3\xA9 stra\xC3\x9F" "e", "POCSAG PAGE", "FLEX1600"};
    for (const char* order : {"0120", "0210", "1020", "2010", "00110022", "121"}) {
      std::mt19937 rng(41);
      std::normal_distribution<float> gauss(0.0f, 0.35f);   // what an FM discriminator gives with no carrier
      Result via;
      pocsag::Decoder dec;
      const auto feed = [&](float v) { dec.process_discriminator_sample(v, on_msg, &via); };
      for (const char* o = order; *o; ++o) {
        for (int i = 0; i < 38400 / 2; ++i) feed(gauss(rng));
        for (float v : *sent[*o - '0']) feed(v);
      }
      for (int i = 0; i < 38400 * 3; ++i) feed(gauss(rng));
      bool same = via.msgs.size() == std::strlen(order);
      for (size_t i = 0; same && i < via.msgs.size(); ++i) {
        const int kind = order[i] - '0';
        same = via.msgs[i].is_ermes == (kind == 0) && via.msgs[i].is_flex == (kind == 2) &&
               std::strcmp(via.msgs[i].text, text[kind]) == 0;
      }
      if (!same) {
        std::printf("order %s:", order);
        for (const auto& m : via.msgs) std::printf(" [%s %s]", pocsag::protocol_name(m.is_flex, m.is_ermes), m.text);
        std::printf("\n");
      }
      CHECK(same);
      CHECK(!dec.stats().is_ermes);   // the label does not outlive the signal
    }
  }
  // Clock difference between transmitter and receiver (the symbol clock moves across the 0.7 s batch).
  for (double scale : {0.9994, 0.9997, 1.0003, 1.0006}) {
    Result r = run(modulate(build_batch(msgs, 7, 20), 0, false, 0.0f, 12, 3000, 3000, kSps * scale));
    CHECK(r.msgs.size() == 3);
    if (!r.msgs.empty()) CHECK(r.msgs[0].uncorrectable_words == 0);
  }
  // End to end from 960 kS/s IQ (the 10.5 kHz channel filter limits the usable carrier offset to about +-2.5 kHz): FM-modulate the 4-level signal, quantise to 8 bits, decode through the full chain.
  for (float off : {0.0f, 2200.0f, -2200.0f}) {
    const std::vector<float> norm = modulate(build_batch({msgs[0], msgs[1]}, 9, 10), off, false, 0.0f, 11, 8000, 8000);
    std::vector<uint8_t> iq;
    double phase = 0.0;
    for (float v : norm) {
      for (int k = 0; k < 25; ++k) {
        phase += 2.0 * 3.14159265358979 * (v * 19200.0) / 960000.0;
        iq.push_back(static_cast<uint8_t>(std::lround(127.5 + 90.0 * std::cos(phase))));
        iq.push_back(static_cast<uint8_t>(std::lround(127.5 + 90.0 * std::sin(phase))));
      }
    }
    Result via;
    pocsag::Decoder dec;
    for (size_t at = 0; at < iq.size(); at += 65536) {
      dec.process_cu8(iq.data() + at, std::min<size_t>(65536, iq.size() - at), on_msg, &via);
    }
    CHECK(via.msgs.size() == 2 && via.msgs[0].is_ermes);
    if (via.msgs.size() == 2) CHECK(via.msgs[1].type == pocsag::MessageType::numeric);
  }
  std::printf(g_fail ? "ERMES tests FAILED (%d)\n" : "ERMES tests passed\n", g_fail);
  return g_fail ? 1 : 0;
}
