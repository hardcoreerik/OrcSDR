#include "pocsag_decoder_core.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

namespace orcsdr::pocsag {
namespace {

constexpr float kPi = 3.14159265358979323846f;

int bit_count(uint32_t value) {
  int count = 0;
  while (value != 0) {
    value &= value - 1;
    ++count;
  }
  return count;
}

uint8_t reverse_bits(uint8_t value, int width) {
  uint8_t result = 0;
  for (int i = 0; i < width; ++i) {
    result = static_cast<uint8_t>((result << 1) | (value & 1u));
    value = static_cast<uint8_t>(value >> 1);
  }
  return result;
}

// BCH(31,21) generator g(x) = x^10+x^9+x^8+x^6+x^5+x^3+1. This constant holds
// only the x^9..x^0 coefficients (0x369); the implicit x^10 leading term is
// realized by the shift-register structure below, the standard construction
// for polynomial-division-as-CRC (same technique already used for the P25
// NID/TSBK checks elsewhere in this codebase, applied to POCSAG's public
// generator polynomial rather than P25's).
constexpr uint16_t kBchPoly = 0x369u;

// Runs the 31-bit value (bit30 downto bit0, MSB first) through the BCH(31,21)
// polynomial-division shift register. For an already-encoded 31-bit
// codeword this returns the syndrome (0 == no detected error); for a 21-bit
// message left-shifted by 10 (parity bits zeroed) this returns the parity to
// place in those 10 low bits.
uint16_t bch_remainder(uint32_t value31) {
  uint32_t reg = 0;
  for (int i = 30; i >= 0; --i) {
    const uint32_t bit_in = (value31 >> i) & 1u;
    reg = (reg << 1) | bit_in;
    // reg momentarily carries an x^10 (bit10) term when a 1 bit shifts in
    // at that position; XOR by the generator (bit10 implicit + kBchPoly's
    // lower 10 bits) cancels it back into a <10-degree remainder.
    if (reg & 0x400u) reg ^= (0x400u | kBchPoly);
  }
  return static_cast<uint16_t>(reg & 0x3FFu);
}

uint32_t bch_encode(uint32_t data21) {
  const uint32_t shifted = (data21 & 0x1FFFFFu) << 10;
  return shifted | bch_remainder(shifted);
}

// Bounded (no heap) syndrome -> correction-pattern table, built once. Only
// weight-1 and weight-2 error patterns are populated: BCH(31,21) has minimum
// distance 5, so those are exactly the uniquely-correctable patterns: any
// other nonzero syndrome is a detected-but-uncorrectable (3+ bit) error.
struct CorrectionTable {
  std::array<int32_t, 1024> pattern{};
  CorrectionTable() {
    pattern.fill(-1);
    pattern[0] = 0;
    for (int i = 0; i < 31; ++i) {
      const uint32_t e = 1u << i;
      const uint16_t syndrome = bch_remainder(e);
      if (pattern[syndrome] < 0) pattern[syndrome] = static_cast<int32_t>(e);
    }
    for (int i = 0; i < 31; ++i) {
      for (int j = i + 1; j < 31; ++j) {
        const uint32_t e = (1u << i) | (1u << j);
        const uint16_t syndrome = bch_remainder(e);
        if (pattern[syndrome] < 0) pattern[syndrome] = static_cast<int32_t>(e);
      }
    }
  }
};

const CorrectionTable* correction_table() {
#if defined(ESP_PLATFORM)
  // PSRAM-allocated on target: this 4 KB table is a function-local static
  // independent of any Decoder instance (shared across all decoders), so
  // moving Decoder itself to PSRAM does not move this. A plain
  // `static const CorrectionTable table;` here still reserves its full
  // size in internal-DRAM BSS at link time -- confirmed on real hardware
  // to starve ESP-IDF's own early internal/DMA heap-pool reservation
  // (see the allocate_pocsag_state() comment in main.cpp for the full
  // story). Kept as a plain static off-target, where host tests build
  // this file with plain g++ and have no heap_caps/PSRAM to use.
  static CorrectionTable* table = nullptr;
  if (!table) {
    void* memory = heap_caps_malloc(sizeof(CorrectionTable), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) memory = heap_caps_malloc(sizeof(CorrectionTable), MALLOC_CAP_8BIT);
    if (memory) table = new (memory) CorrectionTable();
  }
  return table;
#else
  static const CorrectionTable table;
  return &table;
#endif
}

// status: 0 = no error, 1 = corrected, 2 = uncorrectable (3+ bit errors).
int decode_bch31(uint32_t received31, uint32_t* corrected31, int* error_bits) {
  const uint16_t syndrome = bch_remainder(received31);
  if (syndrome == 0) {
    *corrected31 = received31;
    *error_bits = 0;
    return 0;
  }
  const CorrectionTable* table = correction_table();
  if (!table) {
    *corrected31 = received31;
    *error_bits = -1;
    return 2;
  }
  const int32_t pattern = table->pattern[syndrome];
  if (pattern < 0) {
    *corrected31 = received31;
    *error_bits = -1;
    return 2;
  }
  *corrected31 = received31 ^ static_cast<uint32_t>(pattern);
  *error_bits = bit_count(static_cast<uint32_t>(pattern));
  return 1;
}

// Builds a full 32-bit POCSAG codeword (flag + 20-bit data + 10-bit BCH
// parity + 1 even-parity bit) from a 21-bit info word (flag<<20 | data20).
// Used by encoders (host tests / a future TX-side test-vector generator);
// the live decode path only ever calls decode_bch31/bch_remainder.
uint32_t pocsag_encode_codeword(uint32_t info21) {
  const uint32_t bch31 = bch_encode(info21);
  const int parity = bit_count(bch31) & 1;
  return (bch31 << 1) | static_cast<uint32_t>(parity);
}

// POCSAG numeric 4-bit character set, ITU-R M.584-2 Annex 1 Table 3 (indexed
// by the code as numbered there, bit 4..bit 1). Bits go on air starting with
// bit 1, so each nibble read MSB-first from a codeword is bit-reversed
// relative to this index; callers pass the already-reversed nibble.
//   0-9 digits, 10 spare, 11 urgency "U", 12 space, 13 hyphen,
//   14 closing bracket, 15 opening bracket.
// The recommendation fixes the meaning of the two bracket codes but not their
// glyphs; they are shown as ')' and '(' here (some decoders print ']' and '[').
// The spare code is shown as '*' so it is visible rather than silently lost.
// Unused trailing positions of the last codeword are filled with spaces (12).
constexpr char kNumericTable[16] = {'0', '1', '2', '3', '4', '5', '6', '7',
                                     '8', '9', '*', 'U', ' ', '-', ')', '('};

uint8_t numeric_char_to_nibble(char c) {
  for (uint8_t i = 0; i < 16; ++i)
    if (kNumericTable[i] == c) return i;
  return 0xFu;  // '(' collides with none normally; unmapped input -> 0xF (' ')
}

}  // namespace

Decoder::Decoder() {
  design_channel_filter();
  for (size_t i = 0; i < 1024; ++i) {
    ddc_sin_lut_[i] = static_cast<int16_t>(std::llround(
        std::sin(2.0 * kPi * static_cast<double>(i) / 1024.0) * 16383.0));
  }
  for (int i = 0; i < 256; ++i) {
    ddc_u8_lut_[i] = static_cast<int16_t>(2 * i - 255);
  }
  reset();
}

namespace {

double bessel_i0(double x) {
  double sum = 1.0, term = 1.0;
  for (int k = 1; k < 40; ++k) {
    term *= (x / (2.0 * k)) * (x / (2.0 * k));
    sum += term;
  }
  return sum;
}

}  // namespace

// Windowed-sinc low-pass at 192 kS/s: 10.5 kHz cutoff keeps +/-6 kHz CFO +
// +/-4.5 kHz deviation inside the passband while tightening 25 kHz adjacent-
// channel rejection (>65 dB, Kaiser beta 6.5) and cutting out-of-band FM noise.
void Decoder::design_channel_filter() {
  constexpr double kRate = 192000.0;
  constexpr double kCutoff = 10500.0 / kRate;
  constexpr double kBeta = 6.5;
  const double mid = (static_cast<double>(kFirTaps) - 1.0) / 2.0;
  double sum = 0.0;
  for (size_t n = 0; n < kFirTaps; ++n) {
    const double x = static_cast<double>(n) - mid;
    const double sinc = x == 0.0 ? 2.0 * kCutoff : std::sin(2.0 * kPi * kCutoff * x) / (kPi * x);
    const double r = x / mid;
    const double window = bessel_i0(kBeta * std::sqrt(std::max(0.0, 1.0 - r * r))) / bessel_i0(kBeta);
    fir_taps_[n] = static_cast<float>(sinc * window);
    sum += fir_taps_[n];
  }
  for (size_t n = 0; n < kFirTaps; ++n) fir_taps_[n] = static_cast<float>(fir_taps_[n] / sum);
}

void Decoder::reset() {
  stats_ = Stats{};
  flex_.reset();
  ermes_.reset();
  active_channel_ = -1;
  held_channel_ = -1;
  held_samples_left_ = 0;
  take_held_ = false;
  idle_accum_ = 0.0f;
  idle_count_ = 0;
  codeword_index_in_batch_ = 0;
  codeword_accum_ = 0;
  codeword_bit_count_ = 0;
  message_active_ = false;
  message_capcode_ = 0;
  message_function_ = 0;
  message_type_ = MessageType::unknown;
  message_codeword_count_ = 0;
  message_corrected_bits_ = 0;
  message_uncorrectable_words_ = 0;
  message_truncated_ = false;
  message_incomplete_ = false;
  message_raw_count_ = 0;
  lock_valid_words_ = 0;
  recent_unclean_ = 0;
  recent_lost_ = 0;
  message_lost_run_ = 0;
  sync_miss_run_ = 0;
  valid_since_miss_ = 0;
  reacquire_channel_ = -1;
  reacquire_samples_left_ = 0;
  cic_stage1_ = CicStage{};
  cic_stage2_ = CicStage{};
  dc_prev_i_ = dc_prev_q_ = dc_prev_y_i_ = dc_prev_y_q_ = 0.0f;
  discriminator_prev_i_ = 1.0f;
  discriminator_prev_q_ = 0.0f;
  discriminator_primed_ = false;
  discriminator_center_ = 0.0f;
  for (size_t i = 0; i < 2 * kFirTaps; ++i) fir_hist_i_[i] = fir_hist_q_[i] = 0.0f;
  fir_pos_ = 0;
  narrow_prev_i_ = 1.0f;
  narrow_prev_q_ = 0.0f;
  narrow_primed_ = false;
  narrow_center_ = 0.0f;
  power_total_ = power_in_channel_ = 0.0f;
  power_samples_ = 0;
  wide_blocked_ = false;
  mark_mean_ = 0.5f;
  space_mean_ = -0.5f;
  reset_ddc();

  struct Spec {
    uint16_t sps;
    bool inverted;
    Baud baud;
    Polarity polarity;
  };
  static constexpr Spec kSpecs[6] = {
      {75, false, Baud::b512, Polarity::normal},
      {75, true, Baud::b512, Polarity::inverted},
      {32, false, Baud::b1200, Polarity::normal},
      {32, true, Baud::b1200, Polarity::inverted},
      {16, false, Baud::b2400, Polarity::normal},
      {16, true, Baud::b2400, Polarity::inverted},
  };
  for (size_t i = 0; i < kChannelCount; ++i) {
    channels_[i] = Channel{};
    const Spec& spec = kSpecs[i % 6];
    const bool baud_ok =
        configured_baud_ == Baud::auto_detect || configured_baud_ == spec.baud;
    const bool polarity_ok = configured_polarity_ == Polarity::auto_detect ||
                              configured_polarity_ == spec.polarity;
    channels_[i].samples_per_symbol = (baud_ok && polarity_ok) ? spec.sps : 0;
    // ITU-R M.584: a 1 is sent as the lower frequency, so NORMAL polarity slices the negated discriminator.
    channels_[i].negate = !spec.inverted;
    channels_[i].path = i < 6 ? 1 : 0;
  }
}

void Decoder::configure(Baud baud, Polarity polarity) {
  configured_baud_ = baud;
  configured_polarity_ = polarity;
  reset();
}

void Decoder::sample_idle(float narrow) {
  ++idle_count_;
  if (idle_count_ > kIdleSamplePeriod - kIdleSampleSpan) idle_accum_ += narrow;
  if (idle_count_ < kIdleSamplePeriod) return;
  record_soft_sample(idle_accum_ / kIdleSampleSpan, true);
  idle_accum_ = 0.0f;
  idle_count_ = 0;
}

void Decoder::record_soft_sample(float sample, bool idle) {
  ++stats_.soft_samples_total;
  const uint64_t bit = uint64_t{1} << stats_.soft_symbol_write;
  stats_.soft_idle_mask = idle ? stats_.soft_idle_mask | bit : stats_.soft_idle_mask & ~bit;
  stats_.soft_symbols[stats_.soft_symbol_write] = sample;
  stats_.soft_symbol_write = (stats_.soft_symbol_write + 1) % Stats::kSoftSymbolCapacity;
  if (stats_.soft_symbol_count < Stats::kSoftSymbolCapacity) ++stats_.soft_symbol_count;
}

void Decoder::record_fec_outcome(uint8_t outcome) {
  stats_.fec_history[stats_.fec_history_write] = outcome;
  stats_.fec_history_write = (stats_.fec_history_write + 1) % Stats::kFecHistoryCapacity;
  if (stats_.fec_history_count < Stats::kFecHistoryCapacity) ++stats_.fec_history_count;
}

void Decoder::set_function_format(uint8_t function, Format format) {
  if (function < 4) function_format_[function] = format;
}

void Decoder::append_raw_word(uint32_t data20) {
  if (message_raw_count_ >= kMaxRawWords) {
    message_truncated_ = true;
    return;
  }
  message_raw_[message_raw_count_++] = data20;
}

// Numeric format: five 4-bit characters per codeword, first character in the
// most significant nibble, each nibble's bits reversed (bit 1 is sent first).
// A lost codeword leaves five '?' so digits are never silently dropped.
uint16_t Decoder::render_numeric(const uint32_t* words, size_t count, char* out, uint16_t capacity,
                                 bool* truncated) {
  uint16_t length = 0;
  for (size_t w = 0; w < count; ++w) {
    for (int i = 0; i < 5; ++i) {
      char c = '?';
      if (words[w] != kRawLost) {
        const uint8_t nibble = static_cast<uint8_t>((words[w] >> (16 - 4 * i)) & 0xFu);
        c = kNumericTable[reverse_bits(nibble, 4)];
      }
      if (length + 1u >= capacity) {
        *truncated = true;
        return length;
      }
      out[length++] = c;
    }
  }
  return length;
}

namespace {
// The last codeword is filled out with End of Message / End of Text / End of Transmission / Null characters
// (M.584-2 s2.2): padding, not text.
bool is_alpha_fill(char c) { return c == 0x00 || c == 0x03 || c == 0x04 || c == 0x19; }
}  // namespace

// Alphanumeric format: 7-bit characters (bit 1 first) packed into the
// consecutive 20-bit blocks, so a character may straddle two codewords. A lost
// codeword costs the characters it carried: one '?' stands for them, and the
// character grid is re-found from the number of bits that went missing, so the
// text after the gap is still right instead of shifted.
uint16_t Decoder::render_alpha(const uint32_t* words, size_t count, char* out, uint16_t capacity,
                               bool* truncated) {
  uint16_t length = 0;
  uint32_t pending = 0;     // bits of a character begun in an earlier word
  int pending_bits = 0;
  bool in_gap = false;      // the previous word was lost
  int gap_phase = 0;        // bits into a character at the end of the lost span
  const auto put = [&](char c) -> bool {
    if (length + 1u >= capacity) {
      if (is_alpha_fill(c)) return true;   // fill that does not fit loses nothing
      *truncated = true;
      return false;
    }
    out[length++] = c;
    return true;
  };
  for (size_t w = 0; w < count; ++w) {
    if (words[w] == kRawLost) {
      if (!in_gap) {
        gap_phase = pending_bits;
        if (!put('?')) return length;
      }
      in_gap = true;
      gap_phase = (gap_phase + 20) % 7;
      pending = 0;
      pending_bits = 0;
      continue;
    }
    uint32_t data = words[w] & 0xFFFFFu;
    int bits = 20;
    if (in_gap) {
      const int skip = (7 - gap_phase) % 7;   // the rest of a character that began in the gap
      bits -= skip;
      data &= (1u << bits) - 1u;
      in_gap = false;
    }
    uint32_t combined = (pending << bits) | data;
    int total = pending_bits + bits;
    while (total >= 7) {
      total -= 7;
      const uint8_t chunk = static_cast<uint8_t>((combined >> total) & 0x7Fu);
      if (!put(static_cast<char>(reverse_bits(chunk, 7)))) return length;
    }
    pending = combined & ((1u << total) - 1u);
    pending_bits = total;
  }
  return length;
}

namespace {

bool alpha_plausible(const char* text, uint16_t length) {
  // Trailing fill is padding, not text.
  while (length > 0 && is_alpha_fill(text[length - 1])) --length;
  if (length == 0) return false;
  unsigned printable = 0;
  for (uint16_t i = 0; i < length; ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if ((c >= 0x20 && c < 0x7F) || c == 0x0A || c == 0x0D || c == 0x09) ++printable;
  }
  return printable * 10u >= static_cast<unsigned>(length) * 9u;
}

// Only digits, spaces and hyphens: what an ordinary numeric page contains.
bool numeric_plausible(const char* text, uint16_t length) {
  while (length > 0 && text[length - 1] == ' ') --length;
  if (length == 0) return false;
  for (uint16_t i = 0; i < length; ++i) {
    const char c = text[i];
    if (!((c >= '0' && c <= '9') || c == ' ' || c == '-')) return false;
  }
  return true;
}

// Stricter than alpha_plausible: enough characters, mostly letters and spaces. Used where the standard says the
// payload is numeric (function 0), so only unmistakable text overrides it.
bool reads_as_text(const char* text, uint16_t length) {
  while (length > 0 && is_alpha_fill(text[length - 1])) --length;
  if (length < 5 || !alpha_plausible(text, length)) return false;
  unsigned words = 0;
  for (uint16_t i = 0; i < length; ++i) {
    const char c = text[i];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == ' ') ++words;
  }
  // Padded numeric pages can render as a few letters ("5551234U" reads "U*H!K"): ask for mostly letters and
  // spaces, and for either a space or a longer run.
  bool spaced = false;
  for (uint16_t i = 0; i < length; ++i) spaced = spaced || text[i] == ' ';
  return words * 5u >= length * 4u && (spaced || length >= 8);
}

}  // namespace

void Decoder::finalize_message(MessageCallback callback, void* ctx) {
  Message msg{};
  msg.capcode = message_capcode_;
  msg.function = message_function_;
  msg.baud = active_channel_ >= 0
                 ? static_cast<uint16_t>(kInternalSampleRateHz /
                                          channels_[active_channel_].samples_per_symbol)
                 : 0;
  msg.inverted = active_channel_ >= 0 && !channels_[active_channel_].negate;
  msg.truncated = message_truncated_;
  msg.incomplete = message_incomplete_;
  msg.corrected_bits = message_corrected_bits_;
  msg.uncorrectable_words = message_uncorrectable_words_;
  msg.raw_word_count = static_cast<uint8_t>(message_raw_count_);
  for (uint16_t i = 0; i < message_raw_count_; ++i) msg.raw_words[i] = message_raw_[i];

  char numeric[kMaxMessageChars];
  char alpha[kMaxMessageChars];
  const Format format = function_format_[message_function_ & 3u];
  bool numeric_cut = false, alpha_cut = false;
  uint16_t numeric_length = 0, alpha_length = 0;
  if (format != Format::alpha)
    numeric_length = render_numeric(message_raw_, message_raw_count_, numeric, sizeof(numeric), &numeric_cut);
  if (format != Format::numeric)
    alpha_length = render_alpha(message_raw_, message_raw_count_, alpha, sizeof(alpha), &alpha_cut);

  MessageType type = MessageType::numeric;
  const char* text = numeric;
  uint16_t length = numeric_length;
  bool cut = numeric_cut;
  if (message_raw_count_ == 0) {
    type = MessageType::tone_only;
    length = 0;
  } else if (format == Format::alpha) {
    type = MessageType::alpha; text = alpha; length = alpha_length; cut = alpha_cut;
  } else if (format == Format::auto_detect) {
    msg.format_inferred = true;
    const bool function_zero = (message_function_ & 3u) == 0;
    const bool is_alpha = function_zero ? reads_as_text(alpha, alpha_length) : alpha_plausible(alpha, alpha_length);
    const bool is_numeric = numeric_plausible(numeric, numeric_length);
    if (function_zero && !is_alpha) {
      type = MessageType::numeric;
      msg.format_inferred = false;   // the standard's own reading
    } else if (is_alpha && !is_numeric) {
      type = MessageType::alpha; text = alpha; length = alpha_length; cut = alpha_cut;
    } else if (is_numeric && !is_alpha) {
      type = MessageType::numeric;
    } else if (is_alpha && is_numeric) {
      // Digits-only text reads the same either way up to coding: keep the
      // numeric reading, which is what a numeric pager would show.
      type = MessageType::numeric;
    } else {
      // Neither reading is plausible: show the words themselves rather than
      // text that only looks like a message.
      type = MessageType::raw;
      static const char kHex[] = "0123456789ABCDEF";
      length = 0;
      for (uint16_t i = 0; i < message_raw_count_; ++i) {
        const uint32_t w = message_raw_[i];
        if (length + (i ? 6u : 5u) >= sizeof(numeric)) { cut = true; break; }   // the word, its space and the NUL
        if (i) numeric[length++] = ' ';
        for (int sh = 16; sh >= 0; sh -= 4) numeric[length++] = w == kRawLost ? '?' : kHex[(w >> sh) & 0xFu];
      }
    }
  }
  msg.type = type;
  if (type == MessageType::numeric)
    while (length > 0 && text[length - 1] == ' ') --length;   // fill, not information (M.584-2 s2.1)
  if (type == MessageType::alpha)
    while (length > 0 && is_alpha_fill(text[length - 1])) --length;
  if (cut) msg.truncated = true;
  msg.text_length = length;
  if (length) std::memcpy(msg.text, text, length);
  for (uint16_t i = 0; i < length; ++i)
    if (msg.text[i] == 0) msg.text[i] = ' ';   // the text is a C string; the raw words keep the original
  msg.text[length] = 0;

  switch (msg.type) {
    case MessageType::alpha: msg.vector_type = pager_app::VectorType::pocsag_alpha; break;
    case MessageType::numeric: msg.vector_type = pager_app::VectorType::pocsag_numeric; break;
    case MessageType::tone_only: msg.vector_type = pager_app::VectorType::pocsag_tone; break;
    default: msg.vector_type = pager_app::VectorType::unknown; break;
  }
  msg.app = pager_app::classify_and_decode(
      msg.vector_type, msg.text, msg.text_length, msg.incomplete, false, msg.truncated);
  msg.encrypted = (msg.app.security == pager_app::SecurityClass::secure_vector ||
                   msg.app.security == pager_app::SecurityClass::encrypted_documented);
  msg.decrypted = false;

  ++stats_.messages_decoded;
  if (msg.truncated) ++stats_.messages_truncated;
  if (msg.incomplete) ++stats_.messages_incomplete;
  switch (msg.type) {
    case MessageType::alpha: ++stats_.messages_alpha; break;
    case MessageType::numeric: ++stats_.messages_numeric; break;
    case MessageType::tone_only: ++stats_.messages_tone_only; break;
    default: break;
  }
  if (callback) callback(msg, ctx);

  message_active_ = false;
  message_raw_count_ = 0;
}

void Decoder::drop_lock(MessageCallback callback, void* ctx) {
  if (message_active_) {
    message_incomplete_ = true;   // the lock ended it: no idle or next address closed the page
    finalize_message(callback, ctx);
  }
  ++stats_.sync_losses;
  stats_.lock = LockState::lost;
  reacquire_channel_ = active_channel_;
  reacquire_samples_left_ = 3u * kInternalSampleRateHz;
  active_channel_ = -1;
  flush_search();
}

void Decoder::on_codeword(uint32_t codeword32, MessageCallback callback, void* ctx) {
  ++stats_.codewords_total;
  const uint32_t bch31 = codeword32 >> 1;
  uint32_t corrected31 = 0;
  int error_bits = 0;
  int status = decode_bch31(bch31, &corrected31, &error_bits);
  // A dead carrier or silence slices to a constant bit stream: 32 zeros is a valid address codeword (capcode 0) and
  // would be reported as a page. No real transmission sends a word with no transitions at all.
  if (codeword32 == 0u || codeword32 == 0xFFFFFFFFu) {
    status = 2;
    ++stats_.parity_failures;
  }

  if (status != 2) {
    const int expected_parity = bit_count(corrected31) & 1;
    const int received_parity = static_cast<int>(codeword32 & 1u);
    if (expected_parity != received_parity) {
      status = 2;
      ++stats_.parity_failures;
    }
  }

  // A word that FEC repaired into exactly the idle codeword is as good as a clean word for judging the link: the
  // chance that noise lands on that one value is negligible. (On a link where every word needs a repair, as in the
  // multimon-ng BCH reference recordings, this is what proves the signal real.)
  const bool confirmed_idle = status == 1 && corrected31 == (kIdleWord >> 1);

  // Quality of the words just before this one (before this word is counted).
  const int recent_unclean = bit_count(recent_unclean_);
  recent_unclean_ = static_cast<uint8_t>((recent_unclean_ << 1) | ((status != 0 && !confirmed_idle) ? 1u : 0u));
  if (confirmed_idle) {
    if (lock_valid_words_ < 0xFFFFu) ++lock_valid_words_;
    if (valid_since_miss_ < 0xFFu) ++valid_since_miss_;
  }
  recent_lost_ = static_cast<uint8_t>((recent_lost_ << 1) | (status == 2 ? 1u : 0u));

  if (status == 0) {
    ++stats_.codewords_valid;
    if (lock_valid_words_ < 0xFFFFu) ++lock_valid_words_;
    if (valid_since_miss_ < 0xFFu) ++valid_since_miss_;
    record_fec_outcome(0);
  } else if (status == 1) {
    ++stats_.codewords_corrected;
    stats_.corrected_bit_count += static_cast<uint32_t>(error_bits);
    record_fec_outcome(1);
  } else {
    ++stats_.codewords_uncorrectable;
    record_fec_outcome(2);
  }

  // Six codewords in a row that are not clean, at least half of them unreadable, is not a fade, it is the end of the
  // transmission: waiting for two missed batch syncs (up to two batches of noise) let the lock sit through the next
  // transmission's preamble, so a page that followed another by less than a second or so was missed. A bench with
  // repeated transmissions lost about half of them at 512 and 1200 bit/s and seven in eight at 2400. Words the FEC
  // keeps repairing do not count on their own: that is a weak link, not a dead one.
  if (status != 0 && !confirmed_idle && (recent_unclean_ & 0x3Fu) == 0x3Fu && bit_count(recent_lost_ & 0x3Fu) >= 3) {
    drop_lock(callback, ctx);
    return;
  }

  if (status == 2) {
    // The word cannot be read. Its flag bit (the first bit received) still
    // says what kind of word it was most of the time: a message word that is
    // lost leaves a visible gap in its message; an address-position word that
    // is lost ends the message in progress (it was either idle fill or the
    // next page's address, which cannot be reported) and must not let the next
    // page's payload be appended to this one.
    const bool flag = ((bch31 >> 30) & 1u) != 0;
    if (message_active_) {
      if (flag) {
        ++message_uncorrectable_words_;
        append_raw_word(kRawLost);
        // ITU-R M.584-2 s2.5.1: stop decoding a message when two successive
        // information codewords are indecipherable. What follows is noise or
        // another page, not more of this one.
        if (++message_lost_run_ >= 2) {
          message_incomplete_ = true;
          finalize_message(callback, ctx);
        }
      } else {
        finalize_message(callback, ctx);
      }
    }
    if (!flag) ++stats_.addresses_dropped;
    return;
  }

  const bool flag = ((corrected31 >> 30) & 1u) != 0;
  const uint32_t data20 = (corrected31 >> 10) & 0xFFFFFu;

  if (!flag) {
    if (corrected31 == (kIdleWord >> 1)) {
      if (message_active_) finalize_message(callback, ctx);
      return;
    }
    if (message_active_) finalize_message(callback, ctx);
    // A corrected address word is only believed on a link that is otherwise
    // healthy: this lock has produced clean codewords and at most one of the
    // previous eight was not clean. BCH(31,21) with a 10-bit syndrome
    // "corrects" about a quarter of all random words (parity included), so on
    // a noisy stretch a corrected address is more likely noise than a page.
    // After a missed batch sync the stream is unproven again: a new page needs two clean words first.
    const bool on_probation = sync_miss_run_ > 0 && valid_since_miss_ < 2;
    if ((status != 0 && (lock_valid_words_ < 2 || recent_unclean > 1)) || on_probation) {
      ++stats_.addresses_dropped;
      return;
    }
    const uint32_t address18 = (data20 >> 2) & 0x3FFFFu;
    const uint8_t function = static_cast<uint8_t>(data20 & 0x3u);
    const uint8_t frame_number = static_cast<uint8_t>((codeword_index_in_batch_ / 2) & 0x7u);
    message_active_ = true;
    message_capcode_ = (address18 << 3) | frame_number;
    message_function_ = function;
    message_type_ = function == 3 ? MessageType::alpha : MessageType::numeric;
    message_codeword_count_ = 0;
    message_corrected_bits_ = static_cast<uint16_t>(status == 1 ? error_bits : 0);
    message_uncorrectable_words_ = 0;
    message_truncated_ = false;
    message_incomplete_ = false;
    message_raw_count_ = 0;
    message_lost_run_ = 0;
  } else {
    if (!message_active_) return;
    message_lost_run_ = 0;
    ++message_codeword_count_;
    if (status == 1)
      message_corrected_bits_ =
          static_cast<uint16_t>(message_corrected_bits_ + error_bits);
    append_raw_word(data20);
  }
}

bool Decoder::clock_symbol(Channel& ch, float signed_sample, float* soft) {
  if (ch.sample_counter < ch.samples_per_symbol / 2)
    ch.head_sum += signed_sample;
  else
    ch.tail_sum += signed_sample;
  ch.symbol_accum += signed_sample;
  ++ch.symbol_accum_count;
  if (++ch.sample_counter < ch.samples_per_symbol) return false;
  ch.sample_counter = 0;
  *soft = ch.symbol_accum / static_cast<float>(ch.symbol_accum_count);
  ch.symbol_accum = 0.0f;
  ch.symbol_accum_count = 0;
  track_symbol_timing(ch, *soft);
  return true;
}

void Decoder::track_symbol_timing(Channel& ch, float soft) {
  constexpr float kLoopGain = 0.15f;
  if ((soft >= 0.0f) != (ch.last_soft >= 0.0f)) {
    const float amplitude = 0.5f * (std::fabs(soft) + std::fabs(ch.last_soft));
    // The window centred on the boundary just passed: second half of the previous symbol, first half of this one.
    const float middle = (ch.last_tail_sum + ch.head_sum) / static_cast<float>(ch.samples_per_symbol);
    float error = amplitude > 1e-6f ? middle / amplitude : 0.0f;   // +1: half a symbol late
    if (soft < 0.0f) error = -error;
    error = std::max(-1.0f, std::min(1.0f, error));
    ch.timing_residue += kLoopGain * error * 0.5f * static_cast<float>(ch.samples_per_symbol);
    const int step = static_cast<int>(ch.timing_residue);
    ch.timing_residue -= static_cast<float>(step);
    ch.sample_counter = static_cast<int16_t>(ch.sample_counter + step);   // late: the next symbol ends sooner
  }
  ch.last_soft = soft;
  ch.last_tail_sum = ch.tail_sum;
  ch.head_sum = 0.0f;
  ch.tail_sum = 0.0f;
}

void Decoder::flush_search() {
  held_channel_ = -1;
  held_samples_left_ = 0;
  take_held_ = false;
  for (size_t i = 0; i < kChannelCount; ++i) {
    Channel& ch = channels_[i];
    const Channel keep = ch;
    ch = Channel{};
    ch.samples_per_symbol = keep.samples_per_symbol;
    ch.negate = keep.negate;
    ch.path = keep.path;
  }
}

bool Decoder::search_channels(float wide, float narrow, size_t* winner) {
  if (reacquire_samples_left_ > 0 && --reacquire_samples_left_ == 0) reacquire_channel_ = -1;
  for (size_t i = 0; i < kChannelCount; ++i) {
    Channel& ch = channels_[i];
    if (ch.samples_per_symbol == 0) continue;
    if (ch.path == 0 && wide_blocked_) continue;
    const float sample = ch.path ? narrow : wide;
    const float signed_sample = ch.negate ? -sample : sample;
    float soft = 0.0f;
    if (!clock_symbol(ch, signed_sample, &soft)) continue;
    const bool bit = soft >= 0.0f;
    if (ch.has_last_bit) {
      // Confidence decays rather than resets on a single non-alternating
      // pair: the 32-bit sync word itself is not a pure 0101... pattern
      // (e.g. 0x7CD215D8 has runs of up to 5 identical bits), so a hard
      // reset here would zero the gate out mid-word, before the 32-bit
      // correlation below ever gets a chance to fire.
      if (bit != ch.last_bit) {
        if (ch.transition_run < 255) ++ch.transition_run;
      } else if (ch.transition_run > 0) {
        --ch.transition_run;
      }
    }
    ch.last_bit = bit;
    ch.has_last_bit = true;
    ch.bit_shift = (ch.bit_shift << 1) | (bit ? 1u : 0u);
    // Require some preamble alternation before trusting a sync-word
    // correlation, to keep random noise from producing a spurious lock
    // (this repo's own false-positive-control discipline, see phasing.md).
    const bool gate_open = ch.transition_run >= 6 ||
                           (static_cast<int>(i) == reacquire_channel_ && reacquire_samples_left_ > 0);
    if (gate_open) {
      const uint32_t diff = ch.bit_shift ^ kSyncWord;
      if (bit_count(diff) <= 2) {
        if (ch.path == 0) {
          if (held_channel_ < 0) {
            held_channel_ = static_cast<int>(i);
            // The filter delays the other path by about 9 samples; wait that plus a quarter symbol, less than a symbol.
            held_samples_left_ = std::min<int>(ch.samples_per_symbol - 2, 8 + ch.samples_per_symbol / 4);
          }
          continue;
        }
        held_channel_ = -1;
        *winner = i;
        return true;
      }
    }
  }
  if (wide_blocked_) held_channel_ = -1;   // the neighbour took over while the match was held
  if (held_channel_ >= 0 && --held_samples_left_ <= 0) {
    *winner = static_cast<size_t>(held_channel_);
    held_channel_ = -1;
    take_held_ = true;
    return true;
  }
  return false;
}

bool Decoder::slice_active_channel(float wide, float narrow, bool* bit) {
  Channel& ch = channels_[static_cast<size_t>(active_channel_)];
  const float sample = ch.path ? narrow : wide;
  const float signed_sample = ch.negate ? -sample : sample;
  float soft = 0.0f;
  if (!clock_symbol(ch, signed_sample, &soft)) return false;
  *bit = soft >= 0.0f;
  // Track mark/space discriminator-cluster means for the FSK deviation
  // estimate exposed on the SIGNAL dashboard.
  constexpr float kTrackGain = 0.02f;
  if (*bit)
    mark_mean_ += kTrackGain * (soft - mark_mean_);
  else
    space_mean_ += kTrackGain * (soft - space_mean_);
  stats_.fsk_deviation_hz =
      (mark_mean_ - space_mean_) * (static_cast<float>(kInternalSampleRateHz) * 0.5f / kPi);
  record_soft_sample(soft, false);
  return true;
}

void Decoder::process_discriminator_sample(float sample, MessageCallback callback,
                                            void* context) {
  process_dual_discriminator(sample, sample, callback, context);
}

void Decoder::process_dual_discriminator(float wide, float narrow, MessageCallback callback,
                                         void* context) {
  process_dual_discriminator_impl(wide, narrow, narrow, callback, context);
}

void Decoder::process_dual_discriminator_impl(float wide, float narrow_pocsag, float narrow_flex,
                                              MessageCallback callback, void* context) {
  if (active_channel_ < 0) {
    if (configured_baud_ == Baud::auto_detect) {
      if (!flex_.locked()) {
        ermes_.process_sample(narrow_flex, &stats_, callback, context);
        if (ermes_.locked()) return;
      }
      flex_.process_sample(narrow_flex, &stats_, callback, context);
      if (flex_.locked()) return;
    }
    sample_idle(narrow_pocsag);
    size_t winner = 0;
    if (search_channels(wide, narrow_pocsag, &winner)) {
      flex_.reset();
      ermes_.reset();
      stats_.is_flex = false;
      stats_.is_ermes = false;
      active_channel_ = static_cast<int>(winner);
      Channel& ch = channels_[winner];
      ch.bit_shift = 0;
      if (!take_held_) {   // a held match is already part way through the first bit after its sync word
        ch.sample_counter = 0;
        ch.symbol_accum = 0.0f;
        ch.symbol_accum_count = 0;
        ch.head_sum = 0.0f;
        ch.tail_sum = 0.0f;
      }
      take_held_ = false;
      ch.transition_run = 0;
      ch.has_last_bit = false;
      codeword_index_in_batch_ = 0;
      codeword_accum_ = 0;
      codeword_bit_count_ = 0;
      lock_valid_words_ = 0;
      recent_unclean_ = 0;
      recent_lost_ = 0;
      message_lost_run_ = 0;
      sync_miss_run_ = 0;
      valid_since_miss_ = 0;
      reacquire_channel_ = -1;
      reacquire_samples_left_ = 0;
      stats_.lock = LockState::locked;
      stats_.detected_baud = static_cast<uint16_t>(kInternalSampleRateHz / ch.samples_per_symbol);
      stats_.inverted = !ch.negate;
      stats_.narrow_filter = ch.path == 1;
      ++stats_.batches_synced;
    } else {
      stats_.lock = LockState::searching;
    }
    return;
  }

  bool bit = false;
  if (!slice_active_channel(wide, narrow_pocsag, &bit)) return;
  codeword_accum_ = (codeword_accum_ << 1) | (bit ? 1u : 0u);
  if (++codeword_bit_count_ < 32) return;
  codeword_bit_count_ = 0;
  const uint32_t codeword = codeword_accum_;
  codeword_accum_ = 0;

  if (codeword_index_in_batch_ >= kBatchCodewords) {
    if (bit_count(codeword ^ kSyncWord) <= 2) {
      ++stats_.batches_synced;
      codeword_index_in_batch_ = 0;
      sync_miss_run_ = 0;
    } else if (++sync_miss_run_ < 2) {
      valid_since_miss_ = 0;
      // One damaged sync word does not end a transmission: the symbol clock
      // is still good, so read the next batch on the same timing. Lock is
      // dropped only after two in a row.
      ++stats_.sync_misses;
      codeword_index_in_batch_ = 0;
    } else {
      ++stats_.sync_misses;
      ++stats_.sync_losses;
      stats_.lock = LockState::lost;
      if (message_active_) {
        message_incomplete_ = true;   // the rest of the message was never received
        finalize_message(callback, context);
      }
      reacquire_channel_ = active_channel_;
      reacquire_samples_left_ = 3u * kInternalSampleRateHz;
      active_channel_ = -1;
      flush_search();
    }
    return;
  }

  on_codeword(codeword, callback, context);
  ++codeword_index_in_batch_;
}

void Decoder::reset_ddc() {
  ddc_phase_ = 0;
  ddc_last_offset_hz_ = 0;
  ddc_last_rate_sps_ = 0;
  ddc_cic_i1_ = ddc_cic_i2_ = 0;
  ddc_cic_q1_ = ddc_cic_q2_ = 0;
  ddc_cic_d1_i_ = ddc_cic_d2_i_ = 0;
  ddc_cic_d1_q_ = ddc_cic_d2_q_ = 0;
  ddc_cic_phase_ = 0;
}

void Decoder::process_iq_192k(float s2_i, float s2_q, MessageCallback callback, void* context) {
  // Channel filter history at 192 kS/s (doubled buffer: no wrap in the dot product).
  fir_hist_i_[fir_pos_] = fir_hist_i_[fir_pos_ + kFirTaps] = s2_i;
  fir_hist_q_[fir_pos_] = fir_hist_q_[fir_pos_ + kFirTaps] = s2_q;
  const size_t newest = fir_pos_;
  fir_pos_ = fir_pos_ + 1 == kFirTaps ? 0 : fir_pos_ + 1;
  if (!discriminator_primed_) {
    discriminator_prev_i_ = s2_i;
    discriminator_prev_q_ = s2_q;
    discriminator_primed_ = true;
    return;
  }
  const float cross = discriminator_prev_i_ * s2_q - discriminator_prev_q_ * s2_i;
  const float dot = discriminator_prev_i_ * s2_i + discriminator_prev_q_ * s2_q;
  discriminator_prev_i_ = s2_i;
  discriminator_prev_q_ = s2_q;
  // Discriminate at 192 kS/s before the final decimation: a displaced
  // FSK tone near +/-19.2 kHz must not wrap at the old 38.4 kS/s rate.
  cic_stage2_.integrator_i += atan2f(cross, dot) * (5.0f / kPi);
  if (++cic_stage2_.phase < 5) return;
  cic_stage2_.phase = 0;
  const float sample = cic_stage2_.integrator_i * 0.2f;
  cic_stage2_.integrator_i = 0.0f;
  const float centre_rate = stats_.lock == LockState::locked ? 0.0001f : 0.001f;
  discriminator_center_ += centre_rate * (sample - discriminator_center_);
  stats_.frequency_offset_hz = discriminator_center_ * (kInternalSampleRateHz * 0.5f);
  // The channel-filtered path: one FIR output per 38.4 kS/s instant, then the
  // discriminator on consecutive outputs (a tone within +/-19.2 kHz cannot wrap).
  float filtered_i = 0.0f, filtered_q = 0.0f;
  for (size_t k = 0; k < kFirTaps; ++k) {
    filtered_i += fir_taps_[k] * fir_hist_i_[newest + kFirTaps - k];
    filtered_q += fir_taps_[k] * fir_hist_q_[newest + kFirTaps - k];
  }
  float narrow = 0.0f;
  if (narrow_primed_) {
    const float ncross = narrow_prev_i_ * filtered_q - narrow_prev_q_ * filtered_i;
    const float ndot = narrow_prev_i_ * filtered_i + narrow_prev_q_ * filtered_q;
    narrow = atan2f(ncross, ndot) * (1.0f / kPi);
  }
  narrow_prev_i_ = filtered_i;
  narrow_prev_q_ = filtered_q;
  narrow_primed_ = true;
  if (!flex_.locked()) {
    narrow_center_ += centre_rate * (narrow - narrow_center_);
  }
  {
    constexpr float kAlpha = 1.0f / 2048.0f;   // about 53 ms
    power_total_ += kAlpha * (s2_i * s2_i + s2_q * s2_q - power_total_);
    power_in_channel_ += kAlpha * (filtered_i * filtered_i + filtered_q * filtered_q - power_in_channel_);
    if (power_samples_ < 100000u) ++power_samples_;
    if (power_total_ > 2e-5f) stats_.in_channel_ratio = power_in_channel_ / power_total_;
    // Noise alone gives about 0.11 and a signal on the channel more; below 0.08
    // a stronger signal outside the channel is dominating the wide path.
    wide_blocked_ = power_samples_ > 4096u && power_total_ > 2e-5f &&
                    power_in_channel_ < 0.08f * power_total_;
  }
  process_dual_discriminator_impl(sample - discriminator_center_, narrow - narrow_center_, narrow,
                                  callback, context);
}

void Decoder::process_cu8_ddc(const uint8_t* iq, size_t bytes, uint32_t sample_rate_sps,
                              int32_t offset_hz, MessageCallback callback, void* context) {
  if (!iq || bytes < 2) return;
  if (sample_rate_sps == kInputSampleRateHz && offset_hz == 0) {
    process_cu8(iq, bytes, callback, context);
    return;
  }
  if (sample_rate_sps == 0 || (sample_rate_sps % 192000u) != 0) return;
  const uint32_t ratio = sample_rate_sps / 192000u;
  if (ratio < 5u || ratio > 16u) return;
  if (offset_hz != ddc_last_offset_hz_ || sample_rate_sps != ddc_last_rate_sps_) {
    reset_ddc();
    ddc_last_offset_hz_ = offset_hz;
    ddc_last_rate_sps_ = sample_rate_sps;
  }
  const uint32_t step = static_cast<uint32_t>(static_cast<int64_t>(std::llround(
      static_cast<double>(-offset_hz) * 4294967296.0 / static_cast<double>(sample_rate_sps))));
  const float scale = 1.0f / (static_cast<float>(ratio * ratio) * 16384.0f);
  bytes &= ~static_cast<size_t>(1);
  for (size_t i = 0; i < bytes; i += 2) {
    const int32_t xi = ddc_u8_lut_[iq[i]];
    const int32_t xq = ddc_u8_lut_[iq[i + 1]];
    const uint32_t idx = (ddc_phase_ >> 22) & 1023u;
    ddc_phase_ += step;
    const int32_t sn = ddc_sin_lut_[idx];
    const int32_t cs = ddc_sin_lut_[(idx + 256u) & 1023u];
    const int32_t mi = (xi * cs - xq * sn) >> 8;
    const int32_t mq = (xi * sn + xq * cs) >> 8;
    ddc_cic_i1_ += static_cast<uint32_t>(mi);
    ddc_cic_i2_ += ddc_cic_i1_;
    ddc_cic_q1_ += static_cast<uint32_t>(mq);
    ddc_cic_q2_ += ddc_cic_q1_;
    if (++ddc_cic_phase_ < ratio) continue;
    ddc_cic_phase_ = 0;
    const uint32_t c1i = ddc_cic_i2_ - ddc_cic_d1_i_;
    ddc_cic_d1_i_ = ddc_cic_i2_;
    const int32_t c2i = static_cast<int32_t>(c1i - ddc_cic_d2_i_);
    ddc_cic_d2_i_ = c1i;
    const uint32_t c1q = ddc_cic_q2_ - ddc_cic_d1_q_;
    ddc_cic_d1_q_ = ddc_cic_q2_;
    const int32_t c2q = static_cast<int32_t>(c1q - ddc_cic_d2_q_);
    ddc_cic_d2_q_ = c1q;
    process_iq_192k(static_cast<float>(c2i) * scale, static_cast<float>(c2q) * scale,
                    callback, context);
  }
}

void Decoder::process_cu8(const uint8_t* iq, size_t bytes, MessageCallback callback,
                          void* context) {
  if (!iq) return;
  bytes &= ~static_cast<size_t>(1);
  for (size_t i = 0; i < bytes; i += 2) {
    const float fi = (static_cast<float>(iq[i]) - 127.5f) * (1.0f / 128.0f);
    const float fq = (static_cast<float>(iq[i + 1]) - 127.5f) * (1.0f / 128.0f);

    // One-pole DC blocker: y[n] = x[n] - x[n-1] + R*y[n-1]. The corner is about 15 Hz: a wide notch (the former 0.995 is
    // about 770 Hz) removes one FSK tone entirely when the carrier is off by the deviation, 4.5 kHz.
    constexpr float kDcR = 0.9999f;
    const float y_i = fi - dc_prev_i_ + kDcR * dc_prev_y_i_;
    const float y_q = fq - dc_prev_q_ + kDcR * dc_prev_y_q_;
    dc_prev_i_ = fi;
    dc_prev_q_ = fq;
    dc_prev_y_i_ = y_i;
    dc_prev_y_q_ = y_q;

    // Bounded sums implement the same boxcar without software double
    // arithmetic at 960 kS/s or unbounded integrator precision loss.
    cic_stage1_.integrator_i += y_i;
    cic_stage1_.integrator_q += y_q;
    if (++cic_stage1_.phase < 5) continue;
    cic_stage1_.phase = 0;
    const float s2_i = cic_stage1_.integrator_i * 0.2f;
    const float s2_q = cic_stage1_.integrator_q * 0.2f;
    cic_stage1_.integrator_i = 0.0f;
    cic_stage1_.integrator_q = 0.0f;
    process_iq_192k(s2_i, s2_q, callback, context);
  }
}

namespace {

// Encodes a synthetic POCSAG batch (sync word + codewords) as a discriminator
// sample stream at the given baud, feeding self_check() below without any
// third-party decoder source.
struct TestVectorBuilder {
  float* out;
  size_t capacity;
  size_t count = 0;
  uint16_t samples_per_symbol;
  bool inverted;

  void push_bit(bool bit) {
    const float level = (bit ? -1.0f : 1.0f) * (inverted ? -1.0f : 1.0f) * 0.8f;
    for (uint16_t i = 0; i < samples_per_symbol && count < capacity; ++i) out[count++] = level;
  }
  void push_word(uint32_t word) {
    for (int i = 31; i >= 0; --i) push_bit(((word >> i) & 1u) != 0);
  }
  void push_preamble(int bits) {
    bool bit = true;
    for (int i = 0; i < bits; ++i) {
      push_bit(bit);
      bit = !bit;
    }
  }
};

}  // namespace

bool Decoder::self_check() {
  // BCH(31,21) round-trip: 0/1/2-bit errors correct, 3-bit is rejected.
  {
    const uint32_t info = (0u << 20) | (0x1234u << 2) | 0x1u;  // address, function 1
    const uint32_t bch31 = bch_encode(info);
    uint32_t corrected = 0;
    int errors = 0;
    if (decode_bch31(bch31, &corrected, &errors) != 0 || corrected != bch31) return false;
    if (decode_bch31(bch31 ^ 0x1u, &corrected, &errors) != 1 || corrected != bch31 || errors != 1)
      return false;
    if (decode_bch31(bch31 ^ 0x5u, &corrected, &errors) != 1 || corrected != bch31 || errors != 2)
      return false;
    if (decode_bch31(bch31 ^ 0x15u, &corrected, &errors) != 2) return false;  // 3-bit: rejected
  }

  // Full-chain replay: encode a synthetic batch (one alphanumeric page,
  // capcode 1234567, text "TEST") at 1200 baud, normal polarity, and confirm
  // the decoder reconstructs it exactly from discriminator samples alone.
  {
    // Frame number (low 3 bits of the capcode) must leave enough remaining
    // batch slots for the message's codewords to fit without spanning a
    // batch boundary -- this vector deliberately uses frame 0 for that
    // reason; multi-batch continuation is a separate, not-yet-covered case.
    constexpr uint32_t kCapcode = 1234560u;
    constexpr uint16_t kFrameNumber = kCapcode & 0x7u;
    const uint32_t address18 = kCapcode >> 3;
    const uint32_t address_info = (0u << 20) | (address18 << 2) | 0x3u;  // function 3 = alpha
    const uint32_t address_word = pocsag_encode_codeword(address_info);

    // "TEST" as 7-bit ASCII, LSB-first per character (bit-reversed), packed
    // MSB-first into 20-bit codewords -- the exact inverse of
    // Decoder::append_alpha_payload, so this is a genuine round-trip check.
    const char text[] = "TEST";
    uint64_t bitstream = 0;
    int bitstream_len = 0;
    for (char c : text) {
      if (c == '\0') break;
      const uint8_t reversed = reverse_bits(static_cast<uint8_t>(c) & 0x7Fu, 7);
      bitstream = (bitstream << 7) | reversed;
      bitstream_len += 7;
    }
    while (bitstream_len % 20 != 0) {
      bitstream <<= 1;
      ++bitstream_len;
    }
    uint32_t message_words[4];
    int message_word_count = bitstream_len / 20;
    for (int w = 0; w < message_word_count; ++w) {
      const int shift = bitstream_len - 20 * (w + 1);
      const uint32_t data20 = static_cast<uint32_t>((bitstream >> shift) & 0xFFFFFu);
      const uint32_t info = (1u << 20) | data20;
      message_words[w] = pocsag_encode_codeword(info);
    }

    // 64 preamble bits + 2 sync words + 16 codewords, all at 32
    // samples/symbol (1200 baud) = (64 + 32*18) * 32 = 20480 samples.
    // Heap-allocated (not `static`): a `static` buffer here would reserve
    // this permanently in BSS for the life of the program merely to run a
    // one-time boot self-check, which is what overflowed this firmware's
    // already-tight RAM budget the first time this was written that way.
    std::unique_ptr<float[]> samples(new (std::nothrow) float[21000]);
    if (!samples) return false;
    TestVectorBuilder builder{samples.get(), 21000, 0, 32 /* 1200 baud */, false};
    builder.push_preamble(64);
    builder.push_word(kSyncWord);
    for (uint16_t slot = 0; slot < kBatchCodewords; ++slot) {
      if (slot == kFrameNumber * 2) {
        builder.push_word(address_word);
      } else if (slot > kFrameNumber * 2 &&
                 slot <= kFrameNumber * 2 + message_word_count) {
        builder.push_word(message_words[slot - kFrameNumber * 2 - 1]);
      } else {
        builder.push_word(kIdleWord);
      }
    }
    builder.push_word(kSyncWord);  // following batch's sync, to force finalize

    std::unique_ptr<Decoder> decoder(new (std::nothrow) Decoder());
    if (!decoder) return false;
    decoder->configure(Baud::auto_detect, Polarity::auto_detect);
    struct Captured {
      bool got = false;
      Message msg{};
    } captured;
    for (size_t i = 0; i < builder.count; ++i) {
      decoder->process_discriminator_sample(
          samples[i],
          [](const Message& m, void* ctx) {
            auto* c = static_cast<Captured*>(ctx);
            c->got = true;
            c->msg = m;
          },
          &captured);
    }
    if (!captured.got) return false;
    if (captured.msg.capcode != kCapcode) return false;
    if (captured.msg.type != MessageType::alpha) return false;
    if (captured.msg.baud != 1200) return false;
    if (std::strncmp(captured.msg.text, "TEST", 4) != 0) return false;
    if (decoder->stats().codewords_uncorrectable != 0) return false;
  }

  // Numeric round-trip and inverted-polarity detection, single check.
  {
    constexpr uint32_t kCapcode = 42u;
    constexpr uint16_t kFrameNumber = kCapcode & 0x7u;
    const uint32_t address18 = kCapcode >> 3;
    const uint32_t address_info = (0u << 20) | (address18 << 2) | 0x0u;  // numeric
    const uint32_t address_word = pocsag_encode_codeword(address_info);

    // Digits "123-U" packed as 5 reversed nibbles into one 20-bit codeword.
    const char digits[5] = {'1', '2', '3', '-', 'U'};
    uint32_t data20 = 0;
    for (int i = 0; i < 5; ++i) {
      const uint8_t nibble = numeric_char_to_nibble(digits[i]);
      const uint8_t reversed = reverse_bits(nibble, 4);
      data20 = (data20 << 4) | reversed;
    }
    const uint32_t message_word = pocsag_encode_codeword((1u << 20) | data20);

    // (64 + 32*18) * 16 = 10240 samples at 2400 baud.
    std::unique_ptr<float[]> samples(new (std::nothrow) float[11000]);
    if (!samples) return false;
    TestVectorBuilder builder{samples.get(), 11000, 0, 16 /* 2400 baud */, true /* inverted */};
    builder.push_preamble(64);
    builder.push_word(kSyncWord);
    for (uint16_t slot = 0; slot < kBatchCodewords; ++slot) {
      if (slot == kFrameNumber * 2)
        builder.push_word(address_word);
      else if (slot == kFrameNumber * 2 + 1)
        builder.push_word(message_word);
      else
        builder.push_word(kIdleWord);
    }
    builder.push_word(kSyncWord);

    std::unique_ptr<Decoder> decoder(new (std::nothrow) Decoder());
    if (!decoder) return false;
    decoder->configure(Baud::auto_detect, Polarity::auto_detect);
    struct Captured {
      bool got = false;
      Message msg{};
    } captured;
    for (size_t i = 0; i < builder.count; ++i) {
      decoder->process_discriminator_sample(
          samples[i],
          [](const Message& m, void* ctx) {
            auto* c = static_cast<Captured*>(ctx);
            c->got = true;
            c->msg = m;
          },
          &captured);
    }
    if (!captured.got) return false;
    if (captured.msg.capcode != kCapcode) return false;
    if (captured.msg.type != MessageType::numeric) return false;
    if (captured.msg.baud != 2400) return false;
    if (!captured.msg.inverted) return false;
    if (std::strncmp(captured.msg.text, "123-U", 5) != 0) return false;
  }

  // Phase-offset round-trip: a real transmitter's bit clock has no fixed
  // relationship to when this decoder started sampling, unlike the vectors
  // above, which are implicitly phase-aligned from sample 0. Prepending
  // exactly half a symbol period before the preamble starts forces every
  // subsequent integration window to straddle two different bits by 50/50
  // -- the worst case, where a fixed-phase integrate-and-dump slicer never
  // recovers a clean alternating bitstream and sync-word correlation never
  // fires (this reproduces the real on-air failure this decoder had before
  // the decoder tracked symbol timing). A working timing-recovery loop must
  // converge off the preamble's transitions despite that and still decode.
  {
    constexpr uint32_t kCapcode = 1234560u;
    constexpr uint16_t kFrameNumber = kCapcode & 0x7u;
    const uint32_t address18 = kCapcode >> 3;
    const uint32_t address_info = (0u << 20) | (address18 << 2) | 0x3u;  // alpha
    const uint32_t address_word = pocsag_encode_codeword(address_info);
    const char text[] = "TEST";
    uint64_t bitstream = 0;
    int bitstream_len = 0;
    for (char c : text) {
      if (c == '\0') break;
      const uint8_t reversed = reverse_bits(static_cast<uint8_t>(c) & 0x7Fu, 7);
      bitstream = (bitstream << 7) | reversed;
      bitstream_len += 7;
    }
    while (bitstream_len % 20 != 0) {
      bitstream <<= 1;
      ++bitstream_len;
    }
    uint32_t message_words[4];
    const int message_word_count = bitstream_len / 20;
    for (int w = 0; w < message_word_count; ++w) {
      const int shift = bitstream_len - 20 * (w + 1);
      const uint32_t data20 = static_cast<uint32_t>((bitstream >> shift) & 0xFFFFFu);
      message_words[w] = pocsag_encode_codeword((1u << 20) | data20);
    }

    constexpr uint16_t kSamplesPerSymbol = 32;  // 1200 baud
    std::unique_ptr<float[]> samples(new (std::nothrow) float[21100]);
    if (!samples) return false;
    TestVectorBuilder builder{samples.get(), 21100, 0, kSamplesPerSymbol, false};
    // Exactly half a symbol period of raw samples (NOT push_bit(), which
    // pushes a full symbol period per call and would add a whole number of
    // bits -- zero net phase shift). This is what actually forces every
    // later integration window to straddle two different bits 50/50.
    for (int i = 0; i < kSamplesPerSymbol / 2; ++i) samples[builder.count++] = 0.8f;
    builder.push_preamble(64);
    builder.push_word(kSyncWord);
    for (uint16_t slot = 0; slot < kBatchCodewords; ++slot) {
      if (slot == kFrameNumber * 2) {
        builder.push_word(address_word);
      } else if (slot > kFrameNumber * 2 &&
                 slot <= kFrameNumber * 2 + message_word_count) {
        builder.push_word(message_words[slot - kFrameNumber * 2 - 1]);
      } else {
        builder.push_word(kIdleWord);
      }
    }
    builder.push_word(kSyncWord);

    std::unique_ptr<Decoder> decoder(new (std::nothrow) Decoder());
    if (!decoder) return false;
    decoder->configure(Baud::auto_detect, Polarity::auto_detect);
    struct Captured {
      bool got = false;
      Message msg{};
    } captured;
    for (size_t i = 0; i < builder.count; ++i) {
      decoder->process_discriminator_sample(
          samples[i],
          [](const Message& m, void* ctx) {
            auto* c = static_cast<Captured*>(ctx);
            c->got = true;
            c->msg = m;
          },
          &captured);
    }
    if (!captured.got) return false;
    if (captured.msg.capcode != kCapcode) return false;
    if (std::strncmp(captured.msg.text, "TEST", 4) != 0) return false;
  }

  return true;
}

}  // namespace orcsdr::pocsag
