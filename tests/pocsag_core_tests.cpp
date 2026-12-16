#include <memory>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <vector>

#include "pocsag_decoder_core.hpp"
#include "pocsag_signal_anim.hpp"
#include "pocsag_golden_vectors.inc"

namespace {

[[noreturn]] void fail(const char* expression, int line) {
  std::fprintf(stderr, "FAIL line=%d check=%s\n", line, expression);
  std::exit(1);
}

#define CHECK(expression) \
  do { if (!(expression)) fail(#expression, __LINE__); } while (false)

void test_self_check() {
  CHECK(orcsdr::pocsag::Decoder::self_check());
}

void test_bad_input_is_inert() {
  using namespace orcsdr::pocsag;
  Decoder decoder;
  decoder.process_cu8(nullptr, 100, nullptr, nullptr);
  std::array<uint8_t, 4096> silence{};
  silence.fill(127);
  decoder.process_cu8(silence.data(), silence.size(), nullptr, nullptr);
  const Stats& stats = decoder.stats();
  CHECK(stats.messages_decoded == 0);
  CHECK(stats.batches_synced == 0);
  CHECK(stats.codewords_total == 0);
}

void test_manual_baud_polarity_restricts_search() {
  using namespace orcsdr::pocsag;
  Decoder decoder;
  decoder.configure(Baud::b1200, Polarity::normal);
  // Feed enough neutral (zero) samples that a 512 or 2400 baud / inverted
  // channel would never be exercised; this only proves configure() doesn't
  // crash and stats stay well-formed with a restricted candidate set. The
  // full decode-path proof lives in Decoder::self_check().
  for (int i = 0; i < 4000; ++i) decoder.process_discriminator_sample(0.0f, nullptr, nullptr);
  CHECK(decoder.stats().messages_decoded == 0);
}

uint32_t encode_word(uint32_t info) {
  uint32_t word = info << 11;
  uint32_t remainder = word;
  for (int bit = 31; bit >= 11; --bit)
    if (remainder & (1u << bit)) remainder ^= 0xED200000u >> (31 - bit);
  word |= remainder;
  unsigned parity = 0;
  for (uint32_t n = word; n; n >>= 1) parity ^= n & 1;
  return word | parity;
}

void test_iq(float offset_hz, int phase_samples, bool inverted, int samples_per_bit = 800,
             bool forced = false) {
  using namespace orcsdr::pocsag;
  std::vector<bool> bits;
  auto word = [&](uint32_t w) { for (int b = 31; b >= 0; --b) bits.push_back((w >> b) & 1); };
  for (int i = 0; i < 576; ++i) bits.push_back(i & 1);
  word(kSyncWord);
  word(encode_word((1234560u >> 3) << 2 | 3));
  std::vector<bool> text_bits;
  for (char c : "TEST") if (c) for (int i = 0; i < 7; ++i) text_bits.push_back((c >> i) & 1);
  while (text_bits.size() % 20) text_bits.push_back(false);
  for (size_t i = 0; i < text_bits.size(); i += 20) {
    uint32_t payload = 0;
    for (size_t j = 0; j < 20; ++j) payload = (payload << 1) | text_bits[i + j];
    word(encode_word(0x100000u | payload));
  }
  for (int i = 3; i < 16; ++i) word(kIdleWord);
  word(kSyncWord);
  Decoder decoder;
  if (forced) decoder.configure(samples_per_bit == 800 ? Baud::b1200 : samples_per_bit == 1875 ? Baud::b512 : Baud::b2400,
                                inverted ? Polarity::inverted : Polarity::normal);
  struct Capture { unsigned count = 0; Message message{}; } capture;
  std::array<uint8_t, 4096> iq{};
  size_t used = 0;
  double phase = 0;
  auto sample = [&](float frequency) {
    phase += 6.283185307179586 * frequency / kInputSampleRateHz;
    iq[used++] = static_cast<uint8_t>(127 + 65 * std::cos(phase));
    iq[used++] = static_cast<uint8_t>(127 + 65 * std::sin(phase));
    if (used == iq.size()) {
      decoder.process_cu8(iq.data(), used, [](const Message& m, void* ctx) {
        auto& c = *static_cast<Capture*>(ctx); ++c.count; c.message = m;
      }, &capture);
      used = 0;
    }
  };
  for (int i = 0; i < phase_samples; ++i) sample(offset_hz + 4500);
  for (bool bit : bits)
    for (int i = 0; i < samples_per_bit; ++i) sample(offset_hz + ((bit != inverted) ? -4500 : 4500));
  while (used) sample(offset_hz + 4500);
  std::printf("IQ offset=%.0f phase=%d inverted=%d sync=%u messages=%u text=%s reported=%d\n",
      offset_hz, phase_samples, inverted, decoder.stats().batches_synced, capture.count, capture.message.text, capture.message.inverted);
  std::fflush(stdout);
  CHECK(capture.count == 1);
  // Beyond the channel filter (about +/-10 kHz) one tone folds in the filtered path, which flips the reported
  // polarity of a correct decode, so the label is only checked inside it.
  if (std::fabs(offset_hz) <= 6000) CHECK(capture.message.inverted == inverted);
  CHECK(capture.message.capcode == 1234560);
  CHECK(std::strncmp(capture.message.text, "TEST", 4) == 0);
}


// ---- Independent golden vectors (tests/pocsag_golden_vectors.inc) ----------
// The words come from tools/pocsag_golden_vectors.py, an encoder written from
// ITU-R M.584-2 that shares nothing with the decoder, so these cases check
// the decoder against the standard rather than against itself.
using namespace orcsdr::pocsag;

struct Captured {
  std::vector<Message> messages;
  Decoder* decoder = nullptr;
};

const GoldenVector& vector_named(const char* name) {
  for (const auto& v : kGoldenVectors)
    if (std::strcmp(v.name, name) == 0) return v;
  fail(name, __LINE__);
}

Captured run_words(const uint32_t* words, size_t count, uint16_t samples_per_symbol, bool one_is_high,
                   Decoder* decoder) {
  std::vector<float> samples;
  auto push_bit = [&](bool bit) {
    const float level = (bit == one_is_high ? 1.0f : -1.0f) * 0.8f;
    for (uint16_t i = 0; i < samples_per_symbol; ++i) samples.push_back(level);
  };
  for (int i = 0; i < 576; ++i) push_bit((i & 1) == 0);   // preamble: 1010...
  for (size_t w = 0; w < count; ++w)
    for (int b = 31; b >= 0; --b) push_bit(((words[w] >> b) & 1u) != 0);
  Captured captured;
  captured.decoder = decoder;
  for (float sample : samples)
    decoder->process_discriminator_sample(
        sample,
        [](const Message& m, void* ctx) { static_cast<Captured*>(ctx)->messages.push_back(m); },
        &captured);
  return captured;
}

Captured run_golden(const char* name, uint16_t samples_per_symbol, bool one_is_high, Decoder* decoder) {
  const GoldenVector& v = vector_named(name);
  return run_words(v.words, v.count, samples_per_symbol, one_is_high, decoder);
}

void expect_text(const Message& m, uint32_t capcode, uint8_t function, MessageType type,
                 const char* text, int line) {
  if (m.capcode != capcode || m.function != function || m.type != type ||
      std::strcmp(m.text, text) != 0) {
    std::fprintf(stderr, "FAIL line=%d got cap=%u fn=%u type=%d text='%s' want cap=%u fn=%u type=%d text='%s'\n",
                 line, m.capcode, m.function, static_cast<int>(m.type), m.text, capcode, function,
                 static_cast<int>(type), text);
    std::exit(1);
  }
}
#define EXPECT_TEXT(m, cap, fn, type, text) expect_text((m), (cap), (fn), (type), (text), __LINE__)

void test_golden_numeric_and_functions() {
  using namespace orcsdr::pocsag;
  const uint16_t rates[] = {75, 32, 16};   // 512, 1200, 2400 bit/s
  for (uint16_t sps : rates) {
    for (bool high : {false, true}) {
      Decoder d;
      auto c = run_golden("numeric_every_symbol", sps, high, &d);
      CHECK(c.messages.size() == 1);
      EXPECT_TEXT(c.messages[0], 1234563, 0, MessageType::numeric, "0123456789 U-()");
      CHECK(c.messages[0].baud == 38400u / sps);

      Decoder e;
      c = run_golden("numeric_space_filled", sps, high, &e);
      CHECK(c.messages.size() == 1);
      EXPECT_TEXT(c.messages[0], 1234563, 0, MessageType::numeric, "5551234");   // fill is not text
    }
  }
  {
    Decoder d;
    auto c = run_golden("function1_alpha", 32, true, &d);
    CHECK(c.messages.size() == 1);
    EXPECT_TEXT(c.messages[0], 1234563, 1, MessageType::alpha, "PAGE ME NOW");
    CHECK(c.messages[0].format_inferred);
    CHECK(c.messages[0].raw_word_count == 4);
  }
  {
    Decoder d;
    auto c = run_golden("function2_numeric", 32, true, &d);
    CHECK(c.messages.size() == 1);
    EXPECT_TEXT(c.messages[0], 1234563, 2, MessageType::numeric, "123456");
    CHECK(c.messages[0].format_inferred);
  }
  {
    Decoder d;   // function 0 is numeric by the standard, but several networks send text there
    auto c = run_golden("function0_alpha_payload", 32, true, &d);
    CHECK(c.messages.size() == 1);
    EXPECT_TEXT(c.messages[0], 1234563, 0, MessageType::alpha, "PAGE ME NOW");
    CHECK(c.messages[0].format_inferred);
    Decoder n;   // a real numeric page on function 0 stays numeric, urgency and brackets included
    c = run_golden("numeric_every_symbol", 32, true, &n);
    CHECK(c.messages.size() == 1 && c.messages[0].type == MessageType::numeric);
    CHECK(!c.messages[0].format_inferred);
    // A short numeric page with the urgency symbol, padded with spaces, also reads as "U*H!K".
    {
      const uint32_t words[] = {kSyncWord, encode_word((1234560u >> 3) << 2), encode_word(0x100000u | 0xAAA84u),
                                encode_word(0x100000u | 0xC2D33u), kIdleWord, kIdleWord, kIdleWord, kIdleWord, kIdleWord,
                                kIdleWord, kIdleWord, kIdleWord, kIdleWord, kIdleWord, kIdleWord, kIdleWord, kIdleWord};
      std::vector<uint32_t> burst(18, 0xAAAAAAAAu);
      burst.insert(burst.end(), std::begin(words), std::end(words));
      burst.push_back(kSyncWord);
      Decoder u;
      const auto got = run_words(burst.data(), burst.size(), 32, true, &u);
      CHECK(got.messages.size() == 1);
      EXPECT_TEXT(got.messages[0], 1234560, 0, MessageType::numeric, "5551234U");
    }
    Decoder e;   // a network profile can still pin the format
    e.set_function_format(0, Format::alpha);
    c = run_golden("function0_alpha_payload", 32, true, &e);
    CHECK(c.messages.size() == 1);
    EXPECT_TEXT(c.messages[0], 1234563, 0, MessageType::alpha, "PAGE ME NOW");
    CHECK(!c.messages[0].format_inferred);
  }
}

void test_golden_loss_handling() {
  using namespace orcsdr::pocsag;
  const char* kLong = "ABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQR";
  {
    Decoder d;
    auto c = run_golden("three_pages_clean", 32, true, &d);
    CHECK(c.messages.size() == 3);
    EXPECT_TEXT(c.messages[0], 8001, 3, MessageType::alpha, kLong);
    EXPECT_TEXT(c.messages[1], 16001, 3, MessageType::alpha, "SECOND PAGE");
    EXPECT_TEXT(c.messages[2], 24002, 3, MessageType::alpha, "THIRD PAGE");
  }
  {
    // Six repaired words in a row are a weak link, not a dead one: the lock and the whole page survive.
    const GoldenVector& v = vector_named("three_pages_clean");
    std::vector<uint32_t> words(v.words, v.words + v.count);
    int flipped = 0;
    for (size_t i = 0; i < words.size() && flipped < 6; ++i)
      if (i % 17 && (words[i] >> 31)) { words[i] ^= 1u << 7; ++flipped; }
    Decoder d;
    auto c = run_words(words.data(), words.size(), 32, true, &d);
    CHECK(c.messages.size() == 3);
    EXPECT_TEXT(c.messages[0], 8001, 3, MessageType::alpha, kLong);
    CHECK(c.messages[0].corrected_bits == 6 && !c.messages[0].incomplete);
    CHECK(d.stats().sync_losses == 0);
  }
  {
    // One damaged sync word (3 bit errors) must not cost the message or the pages after it.
    Decoder d;
    auto c = run_golden("three_pages_sync_3bit_error", 32, true, &d);
    CHECK(c.messages.size() == 3);
    EXPECT_TEXT(c.messages[0], 8001, 3, MessageType::alpha, kLong);
    CHECK(!c.messages[0].incomplete);
    EXPECT_TEXT(c.messages[1], 16001, 3, MessageType::alpha, "SECOND PAGE");
    EXPECT_TEXT(c.messages[2], 24002, 3, MessageType::alpha, "THIRD PAGE");
    CHECK(d.stats().sync_misses == 1 && d.stats().sync_losses == 0);
  }
  {
    // Two in a row end the lock: the message is delivered but marked incomplete, and the receiver
    // finds the next batch without waiting for a new preamble.
    Decoder d;
    auto c = run_golden("dense_two_syncs_lost", 32, true, &d);
    CHECK(!c.messages.empty());
    CHECK(c.messages[0].capcode == 8001 && c.messages[0].incomplete);
    CHECK(c.messages.size() == 2);   // and it re-locks in time for the page that follows
    EXPECT_TEXT(c.messages[1], 16001, 3, MessageType::alpha, "AFTER");
    CHECK(!c.messages[1].incomplete);
    CHECK(d.stats().sync_losses == 1 && d.stats().messages_incomplete == 1);
  }
  {
    Decoder d;
    auto c = run_golden("adjacent_pages_clean", 32, true, &d);
    CHECK(c.messages.size() == 2);
    EXPECT_TEXT(c.messages[0], 9, 3, MessageType::alpha, "FIRST PAGE");
    EXPECT_TEXT(c.messages[1], 19, 3, MessageType::alpha, "SECOND PAGE");
  }
  {
    // The lost address must not let page 2's words join page 1.
    Decoder d;
    auto c = run_golden("adjacent_address_lost", 32, true, &d);
    CHECK(c.messages.size() == 1);
    EXPECT_TEXT(c.messages[0], 9, 3, MessageType::alpha, "FIRST PAGE");
    CHECK(c.messages[0].uncorrectable_words == 0);
    CHECK(d.stats().addresses_dropped >= 1);
  }
  {
    // A correctable address is believed once the lock has produced clean words.
    Decoder d;
    auto c = run_golden("address_one_bit_error", 32, true, &d);
    CHECK(c.messages.size() == 3);
    EXPECT_TEXT(c.messages[1], 16001, 3, MessageType::alpha, "SECOND PAGE");
    CHECK(c.messages[1].corrected_bits == 1);
  }
  {
    // A lost alpha word leaves '?' and the text after it is still aligned.
    Decoder d;
    auto c = run_golden("alpha_word_lost", 32, true, &d);
    CHECK(c.messages.size() == 1);
    CHECK(c.messages[0].uncorrectable_words == 1);
    CHECK(std::strncmp(c.messages[0].text, "ABCDE?", 6) == 0);
    CHECK(std::strstr(c.messages[0].text, "OPQRSTUVWXYZABCDEFGHIJ") != nullptr);
  }
  {
    // Bit errors in every word, within what the code corrects: the page still comes out.
    for (const char* name : {"every_word_1bit_error", "every_word_2bit_error"}) {
      Decoder d;
      auto c = run_golden(name, 32, true, &d);
      CHECK(c.messages.size() == 1);
      EXPECT_TEXT(c.messages[0], 1234563, 3, MessageType::alpha, "REF PAGE");
      CHECK(c.messages[0].corrected_bits > 0 && c.messages[0].uncorrectable_words == 0);
    }
  }
  {
    // The carrier dies after the page: zeros must not become a capcode-0 page.
    Decoder d;
    auto c = run_golden("dead_carrier_tail", 32, true, &d);
    CHECK(c.messages.size() == 1);
    EXPECT_TEXT(c.messages[0], 1234563, 3, MessageType::alpha, "LAST PAGE");
  }
  {
    Decoder d;
    auto c = run_golden("numeric_word_lost", 32, true, &d);
    CHECK(c.messages.size() == 1);
    EXPECT_TEXT(c.messages[0], 8001, 0, MessageType::numeric, "?????678901111122222");
    CHECK(c.messages[0].uncorrectable_words == 1);
  }
}


// A paging channel 25 kHz away must not capture the receiver: the wanted page
// is 15 counts, the neighbour (random FSK, same deviation) is 60 counts, 12 dB
// stronger. Before the channel filter this lost the page.
void test_neighbour_channel(float neighbour_offset_hz, int neighbour_amplitude) {
  using namespace orcsdr::pocsag;
  std::vector<bool> bits;
  auto word = [&](uint32_t w) { for (int b = 31; b >= 0; --b) bits.push_back((w >> b) & 1); };
  for (int i = 0; i < 576; ++i) bits.push_back(i & 1);
  word(kSyncWord);
  word(encode_word((1234560u >> 3) << 2 | 3));
  std::vector<bool> text_bits;
  for (char c : "TEST") if (c) for (int i = 0; i < 7; ++i) text_bits.push_back((c >> i) & 1);
  while (text_bits.size() % 20) text_bits.push_back(false);
  for (size_t i = 0; i < text_bits.size(); i += 20) {
    uint32_t payload = 0;
    for (size_t j = 0; j < 20; ++j) payload = (payload << 1) | text_bits[i + j];
    word(encode_word(0x100000u | payload));
  }
  for (int i = 3; i < 16; ++i) word(kIdleWord);
  word(kSyncWord);
  Decoder decoder;
  struct Capture { unsigned count = 0; Message message{}; } capture;
  std::array<uint8_t, 4096> iq{};
  size_t used = 0;
  double phase = 0, other_phase = 0;
  uint32_t lfsr = 0x1234567u;
  bool other_bit = false;
  const int samples_per_bit = 800;
  size_t total = bits.size() * samples_per_bit;
  for (size_t n = 0; n < total + 8192; ++n) {
    const bool bit = n < total ? bits[n / samples_per_bit] : false;
    if (n % samples_per_bit == 0) {
      lfsr = (lfsr >> 1) ^ ((lfsr & 1u) ? 0xD0000001u : 0u);
      other_bit = (lfsr & 1u) != 0;
    }
    phase += 6.283185307179586 * (bit ? -4500.0 : 4500.0) / kInputSampleRateHz;
    other_phase += 6.283185307179586 * (neighbour_offset_hz + (other_bit ? -4500.0 : 4500.0)) /
                   kInputSampleRateHz;
    const double i_value = 15.0 * std::cos(phase) + neighbour_amplitude * std::cos(other_phase);
    const double q_value = 15.0 * std::sin(phase) + neighbour_amplitude * std::sin(other_phase);
    iq[used++] = static_cast<uint8_t>(127 + i_value);
    iq[used++] = static_cast<uint8_t>(127 + q_value);
    if (used == iq.size()) {
      decoder.process_cu8(iq.data(), used, [](const Message& m, void* ctx) {
        auto& c = *static_cast<Capture*>(ctx); ++c.count; c.message = m;
      }, &capture);
      used = 0;
    }
  }
  std::printf("neighbour offset=%.0f amp=%d messages=%u text=%s narrow=%d ratio=%.3f\n",
              neighbour_offset_hz, neighbour_amplitude, capture.count, capture.message.text,
              decoder.stats().narrow_filter, decoder.stats().in_channel_ratio);
  CHECK(capture.count == 1);
  CHECK(capture.message.capcode == 1234560);
  CHECK(std::strncmp(capture.message.text, "TEST", 4) == 0);
}


// Transmissions that follow each other after a short gap of noise: the receiver must give up the old lock fast enough
// to catch every preamble. (A bench repeating a page every 1.2 to 3.8 s lost half of them at 512 and 1200 bit/s and
// seven in eight at 2400 bit/s while it waited out two missed batch syncs.)
void test_repeated_transmissions() {
  using namespace orcsdr::pocsag;
  const uint16_t rates[] = {75, 32, 16};   // 512, 1200, 2400 bit/s
  for (uint16_t sps : rates) {
    for (float gap_seconds : {0.5f, 0.2f}) {
      Decoder d;
      const GoldenVector& v = vector_named("function1_alpha");
      std::vector<float> samples;
      uint32_t lfsr = 0x2468ACEu;
      auto noise = [&](size_t n) {
        for (size_t i = 0; i < n; ++i) {
          lfsr = lfsr * 1664525u + 1013904223u;
          samples.push_back((static_cast<float>(lfsr >> 8) / 8388608.0f - 1.0f) * 0.3f);
        }
      };
      auto push_bit = [&](bool bit) { for (uint16_t i = 0; i < sps; ++i) samples.push_back(bit ? 0.8f : -0.8f); };
      noise(static_cast<size_t>(0.2f * 38400));   // once: between repeats only the stated gap
      for (int repeat = 0; repeat < 4; ++repeat) {
        for (int i = 0; i < 576; ++i) push_bit((i & 1) == 0);
        for (size_t w = 0; w < v.count; ++w)
          for (int b = 31; b >= 0; --b) push_bit(((v.words[w] >> b) & 1u) != 0);
        noise(static_cast<size_t>(gap_seconds * 38400));
      }
      Captured captured;
      for (float sample : samples)
        d.process_discriminator_sample(
            sample, [](const Message& m, void* ctx) { static_cast<Captured*>(ctx)->messages.push_back(m); }, &captured);
      int good = 0;
      for (const auto& m : captured.messages)
        if (m.capcode == 1234563 && std::strcmp(m.text, "PAGE ME NOW") == 0) ++good;
      if (good != 4 || captured.messages.size() != 4)
        std::fprintf(stderr, "sps=%u gap=%.1f: %d good of 4, %zu messages in all\n", sps,
                     static_cast<double>(gap_seconds), good, captured.messages.size());
      CHECK(good == 4);
      CHECK(captured.messages.size() == 4);
    }
  }
}

}  // namespace

// ---- Weak signals in noise, through the whole IQ front end ------------------
// White Gaussian noise from a fixed generator (not std::normal_distribution, whose output differs between libraries).
// snr_db is signal power over the noise power in a 12.5 kHz channel.
unsigned decode_in_noise(uint32_t seed, unsigned samples_per_bit, float snr_db, float offset_hz) {
  using namespace orcsdr::pocsag;
  const GoldenVector& v = vector_named("function1_alpha");
  std::vector<bool> bits;
  for (int i = 0; i < 576; ++i) bits.push_back((i & 1) == 0);
  for (size_t w = 0; w < v.count; ++w)
    for (int b = 31; b >= 0; --b) bits.push_back(((v.words[w] >> b) & 1u) != 0);
  constexpr double kTwoPi = 6.283185307179586;
  const double sigma = 0.08;   // per component, in full-scale units
  const double amplitude = std::sqrt(2.0 * sigma * sigma * 12500.0 / kInputSampleRateHz * std::pow(10.0, snr_db / 10.0));
  uint32_t state = seed * 2654435761u + 1u;
  auto uniform = [&]() {
    state ^= state << 13; state ^= state >> 17; state ^= state << 5;
    return (static_cast<double>(state) + 0.5) / 4294967296.0;
  };
  Decoder decoder;
  struct Count { unsigned exact = 0, all = 0; } count;
  std::array<uint8_t, 4096> iq{};
  size_t used = 0;
  double phase = 0;
  auto flush = [&]() {
    decoder.process_cu8(iq.data(), used, [](const Message& m, void* ctx) {
      Count& c = *static_cast<Count*>(ctx);
      ++c.all;
      if (m.capcode == 1234563 && !m.incomplete && std::strcmp(m.text, "PAGE ME NOW") == 0) ++c.exact;
    }, &count);
    used = 0;
  };
  auto sample = [&](double level, double frequency) {
    phase = std::fmod(phase + kTwoPi * frequency / kInputSampleRateHz, kTwoPi);
    const double radius = sigma * std::sqrt(-2.0 * std::log(uniform())), angle = kTwoPi * uniform();
    const double i = level * std::cos(phase) + radius * std::cos(angle);
    const double q = level * std::sin(phase) + radius * std::sin(angle);
    iq[used++] = static_cast<uint8_t>(std::fmin(255.0, std::fmax(0.0, std::floor(i * 127.5 + 128.0))));
    iq[used++] = static_cast<uint8_t>(std::fmin(255.0, std::fmax(0.0, std::floor(q * 127.5 + 128.0))));
    if (used == iq.size()) flush();
  };
  for (int n = 0; n < 300000; ++n) sample(0.0, 0.0);
  for (bool bit : bits)
    for (unsigned n = 0; n < samples_per_bit; ++n) sample(amplitude, offset_hz + (bit ? 4500.0 : -4500.0));
  for (int n = 0; n < 300000; ++n) sample(0.0, 0.0);
  flush();
  return count.exact == 1 && count.all == 1 ? 1u : 0u;   // the page, exactly, and nothing else
}

// A page must survive a signal only a few dB above the noise at every rate. The earlier symbol timing, nudged on every
// raw zero crossing, decoded none of these.
void test_weak_signal(unsigned samples_per_bit, float snr_db) {
  unsigned decoded = 0;
  for (uint32_t seed = 1; seed <= 6; ++seed) decoded += decode_in_noise(seed, samples_per_bit, snr_db, 0.0f) ? 1 : 0;
  std::printf("weak signal sps=%u snr=%.0f dB decoded=%u/6\n", samples_per_bit, snr_db, decoded);
  CHECK(decoded >= 5);
}

// A carrier off by exactly the deviation puts one tone on zero hertz, where the DC blocker must not swallow it.
void test_tone_on_dc(float offset_hz) {
  const unsigned decoded = decode_in_noise(11, 800, 20.0f, offset_hz);
  std::printf("tone on DC offset=%.0f decoded=%u\n", offset_hz, decoded);
  CHECK(decoded == 1);
}

// ---- The Signal tab's moving baseline ---------------------------------------
void test_idle_samples_and_strip() {
  using namespace orcsdr::pocsag;
  std::unique_ptr<Decoder> decoder(new Decoder());
  CodewordStrip strip;
  CHECK(!strip.advance(decoder->stats()));   // nothing received: nothing moves
  auto feed = [&](int samples) {
    uint32_t state = 12345u + static_cast<uint32_t>(decoder->stats().soft_symbol_write);
    for (int i = 0; i < samples; ++i) {
      state ^= state << 13; state ^= state >> 17; state ^= state << 5;
      decoder->process_discriminator_sample(static_cast<float>(state % 2001u) / 4000.0f - 0.25f,
                                            [](const Message&, void*) {}, nullptr);
    }
  };
  feed(38400);   // one second without a lock
  const Stats& s = decoder->stats();
  CHECK(s.soft_symbol_count == Stats::kSoftSymbolCapacity);
  CHECK(s.soft_idle_mask == ~uint64_t{0});   // every dot is marked as taken without a lock
  CHECK(s.codewords_total == 0);
  CHECK(strip.advance(s));
  CHECK(strip.count == 1 && (strip.bar[0] & CodewordStrip::kNoise));
  CHECK(!strip.advance(s));   // no new samples: the strip holds still
  for (int i = 0; i < 100; ++i) { feed(4800); CHECK(strip.advance(s)); }
  CHECK(strip.count == CodewordStrip::kBars);

  Stats words = s;   // three codewords arrive: full bars, in order, after the noise
  words.fec_history[0] = 0; words.fec_history[1] = 1; words.fec_history[2] = 2;
  words.fec_history_write = 3; words.fec_history_count = 3; words.codewords_total = 3;
  CHECK(strip.advance(words));
  CHECK(strip.bar[CodewordStrip::kBars - 3] == 0 && strip.bar[CodewordStrip::kBars - 2] == 1 &&
        strip.bar[CodewordStrip::kBars - 1] == 2);
  CHECK(strip.bar[CodewordStrip::kBars - 4] & CodewordStrip::kNoise);
  words.lock = LockState::locked;   // locked with nothing new: no noise bars pushed between codewords
  ++words.soft_samples_total;
  CHECK(!strip.advance(words));
  Stats restarted;   // a decoder restart empties the strip
  restarted.soft_samples_total = 1; restarted.soft_symbol_write = 1; restarted.soft_symbol_count = 1;
  CHECK(strip.advance(restarted));
  CHECK(strip.count == 1);
}

void test_wideband_ddc_2304k() {
  using namespace orcsdr::pocsag;
  std::vector<bool> bits;
  auto word = [&](uint32_t w) { for (int b = 31; b >= 0; --b) bits.push_back((w >> b) & 1); };
  for (int i = 0; i < 576; ++i) bits.push_back(i & 1);
  word(kSyncWord);
  word(encode_word((1234560u >> 3) << 2 | 3));
  std::vector<bool> text_bits;
  for (char c : "TEST") if (c) for (int i = 0; i < 7; ++i) text_bits.push_back((c >> i) & 1);
  while (text_bits.size() % 20) text_bits.push_back(false);
  for (size_t i = 0; i < text_bits.size(); i += 20) {
    uint32_t payload = 0;
    for (size_t j = 0; j < 20; ++j) payload = (payload << 1) | text_bits[i + j];
    word(encode_word(0x100000u | payload));
  }
  for (int i = 3; i < 16; ++i) word(kIdleWord);
  word(kSyncWord);

  Decoder decoder;
  struct Capture { unsigned count = 0; Message message{}; } capture;
  std::array<uint8_t, 4096> iq{};
  size_t used = 0;
  double ph_sig = 0.0, ph_i1 = 0.0, ph_i2 = 0.0;
  constexpr double kFs = static_cast<double>(kWidebandSampleRateHz);
  constexpr int kSpb = 2304000 / 1200;  // 1920 samples/bit
  const size_t total = bits.size() * kSpb;
  for (size_t n = 0; n < total + 16384; ++n) {
    const bool bit = n < total ? bits[n / kSpb] : false;
    ph_sig += 6.283185307179586 * (475000.0 + (bit ? -4500.0 : 4500.0)) / kFs;
    ph_i1  += 6.283185307179586 * (-300000.0) / kFs;
    ph_i2  += 6.283185307179586 * (475000.0 + 192000.0) / kFs;
    const double si = 24.0 * std::cos(ph_sig) + 40.0 * std::cos(ph_i1) + 32.0 * std::cos(ph_i2);
    const double sq = 24.0 * std::sin(ph_sig) + 40.0 * std::sin(ph_i1) + 32.0 * std::sin(ph_i2);
    iq[used++] = static_cast<uint8_t>(std::lround(127.5 + si));
    iq[used++] = static_cast<uint8_t>(std::lround(127.5 + sq));
    if (used == iq.size()) {
      decoder.process_cu8_ddc(iq.data(), used, kWidebandSampleRateHz, 475000,
                              [](const Message& m, void* c) {
                                auto* cap = static_cast<Capture*>(c);
                                ++cap->count;
                                cap->message = m;
                              }, &capture);
      used = 0;
    }
  }
  if (used > 0) {
    decoder.process_cu8_ddc(iq.data(), used, kWidebandSampleRateHz, 475000,
                            [](const Message& m, void* c) {
                              auto* cap = static_cast<Capture*>(c);
                              ++cap->count;
                              cap->message = m;
                            }, &capture);
  }
  CHECK(capture.count == 1);
  CHECK(capture.message.capcode == 1234560u);
  CHECK(std::strcmp(capture.message.text, "TEST") == 0);
  CHECK(capture.message.uncorrectable_words == 0);
  std::printf("wideband_ddc 2304k offset=+475k decoded=%u text=%s\n",
              capture.count, capture.message.text);
}

int main() {
  test_self_check();
  test_bad_input_is_inert();
  test_manual_baud_polarity_restricts_search();
  test_iq(0, 0, false);
  test_iq(0, 317, true);
  test_iq(6000, 317, false);
  test_iq(-6000, 613, true);
  test_iq(-13500, 317, false);
  test_iq(13500, 451, true);
  test_iq(6000, 123, false, 792);
  test_iq(-6000, 451, true, 808);
  test_iq(0, 0, false, 800, true);    // forced NORMAL must hear a standard transmitter
  test_iq(0, 317, true, 800, true);
  test_iq(0, 0, false, 1875, true);
  test_iq(0, 0, false, 400, true);
  test_neighbour_channel(25000.0f, 60);
  test_neighbour_channel(-25000.0f, 60);
  test_neighbour_channel(50000.0f, 100);
  test_golden_numeric_and_functions();
  test_repeated_transmissions();
  test_weak_signal(1875, 9.0f);
  test_weak_signal(800, 9.0f);
  test_weak_signal(400, 9.0f);
  test_tone_on_dc(4500.0f);
  test_tone_on_dc(-4500.0f);
  test_idle_samples_and_strip();
  test_wideband_ddc_2304k();
  test_golden_loss_handling();
  std::puts("pocsag_core_tests: all checks passed");
  return 0;
}
