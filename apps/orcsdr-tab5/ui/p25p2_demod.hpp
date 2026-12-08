#pragma once

// P25 Phase II outbound receive: H-DQPSK symbol demodulator (6000 symbols/s from the 48 kS/s channel stream) and time-slot
// framer. Written for OrcSDR and tuned on our own recordings; no third-party decoder source is used.
//
// Demodulator: coarse frequency correction from the lag-1 autocorrelation, root-raised-cosine matched filter, symbol timing
// from the 6 kHz line in the envelope, fine frequency correction from the fourth power of the symbol steps, and a phase
// reference built from the previous symbols and their decisions rather than from the last symbol alone.
//
// Framer: a slot is 180 dibits (30 ms): 20 of inter-slot signalling, which in some slots is the 40-bit sync word, then 160
// of burst. One sync word places the slot grid; the grid then carries the slots that have no sync word.

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace orcsdr::p25p2 {

constexpr size_t kSamplesPerSymbol = 8;  // 48000 / 6000
constexpr size_t kSlotDibits = 180;
constexpr uint64_t kSync = 0x575D57F7FFULL;
constexpr uint64_t kSyncInverted = kSync ^ 0xAAAAAAAAAAULL;  // spectrum inversion flips the first bit of every dibit
constexpr uint8_t kSyncMaxErrors = 4;        // to place a grid
constexpr uint8_t kSyncMaxErrorsOnGrid = 8;  // to confirm one where a sync word belongs

struct Symbol {
  uint8_t dibit = 0;
  uint8_t soft_high = 0;  // confidence of each bit, 0 (a guess) to 255, for later error correction
  uint8_t soft_low = 0;
};

class Demod {
 public:
  Demod() { build_filter(); reset(); }

  void reset() {
    samples_ = 0;
    prev_i_ = prev_q_ = r1_i_ = r1_q_ = 0.0f;
    osc_i_ = 1.0f; osc_q_ = 0.0f; step_i_ = 1.0f; step_q_ = 0.0f;
    for (float& v : line_i_) v = 0.0f;
    for (float& v : line_q_) v = 0.0f;
    head_ = 0;
    y_i_ = y_q_ = 0.0f;
    timing_i_ = timing_q_ = 0.0f;
    countdown_ = static_cast<float>(kSamplesPerSymbol);
    have_symbol_ = false;
    last_i_ = last_q_ = ref_i_ = ref_q_ = 0.0f;
    fine_i_ = -1.0f; fine_q_ = 0.0f;
    symbols_ = 0;
  }

  // Test hook: puts the start-up counters near their wrap.
  void set_counters(uint32_t samples, uint32_t symbols) { samples_ = samples; symbols_ = symbols; }

  // One channel sample in; true when `out` holds the next symbol.
  bool push(float i, float q, Symbol* out) {
    // The counters only shape the start-up averaging; a wrap must not restart it (nor divide by zero). The value keeps the
    // sample phase modulo 8.
    if (++samples_ == 0) samples_ = 1u << 20;
    // Coarse frequency: the angle of the lag-1 autocorrelation is the centre of the spectrum.
    const float k_coarse = samples_ < 4800 ? 1.0f / static_cast<float>(samples_) : 1.0f / 4800.0f;
    r1_i_ += k_coarse * (i * prev_i_ + q * prev_q_ - r1_i_);
    r1_q_ += k_coarse * (q * prev_i_ - i * prev_q_ - r1_q_);
    prev_i_ = i; prev_q_ = q;
    if ((samples_ & 63u) == 16u) {
      const float length = std::sqrt(r1_i_ * r1_i_ + r1_q_ * r1_q_);
      if (length > 1e-12f) { step_i_ = r1_i_ / length; step_q_ = -r1_q_ / length; }
      const float norm = std::sqrt(osc_i_ * osc_i_ + osc_q_ * osc_q_);
      if (norm > 1e-6f) { osc_i_ /= norm; osc_q_ /= norm; }
    }
    const float mixed_i = i * osc_i_ - q * osc_q_;
    const float mixed_q = i * osc_q_ + q * osc_i_;
    const float next_i = osc_i_ * step_i_ - osc_q_ * step_q_;
    osc_q_ = osc_i_ * step_q_ + osc_q_ * step_i_;
    osc_i_ = next_i;

    // Matched filter (the delay line is stored twice so the sum never wraps).
    line_i_[head_] = line_i_[head_ + kTaps] = mixed_i;
    line_q_[head_] = line_q_[head_ + kTaps] = mixed_q;
    head_ = head_ + 1 == kTaps ? 0 : head_ + 1;
    float sum_i = 0.0f, sum_q = 0.0f;
    for (size_t t = 0; t < kTaps; ++t) { sum_i += taps_[t] * line_i_[head_ + t]; sum_q += taps_[t] * line_q_[head_ + t]; }
    const float old_i = y_i_, old_q = y_q_;
    y_i_ = sum_i; y_q_ = sum_q;

    // Timing: the phase of the symbol-rate line in the power says where in the 8 samples the eye is widest.
    static constexpr float kCos[8] = {1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f};
    const unsigned n = static_cast<unsigned>(samples_ & 7u);
    const float power = y_i_ * y_i_ + y_q_ * y_q_;
    const float k_time = samples_ < 2880 ? 1.0f / static_cast<float>(samples_) : 1.0f / 2880.0f;
    timing_i_ += k_time * (power * kCos[n] - timing_i_);
    timing_q_ += k_time * (-power * kCos[(n + 6u) & 7u] - timing_q_);

    countdown_ -= 1.0f;
    if (countdown_ > 0.0f) return false;
    // The symbol instant lies between the previous sample and this one (countdown_ is in (-1, 0]).
    const float at_i = y_i_ + (y_i_ - old_i) * countdown_;
    const float at_q = y_q_ + (y_q_ - old_q) * countdown_;
    const float tau = -std::atan2(timing_q_, timing_i_) * (static_cast<float>(kSamplesPerSymbol) / kTwoPi);
    float error = tau - (static_cast<float>(n) + countdown_);
    error -= static_cast<float>(kSamplesPerSymbol) * std::floor(error / static_cast<float>(kSamplesPerSymbol) + 0.5f);
    const float gain = symbols_ < 64 ? 0.5f : 0.1f;
    countdown_ += static_cast<float>(kSamplesPerSymbol) + gain * error;
    return decide(at_i, at_q, out);
  }

 private:
  static constexpr size_t kTaps = 6 * kSamplesPerSymbol + 1;
  static constexpr float kPi = 3.14159265358979323846f;
  static constexpr float kTwoPi = 2.0f * kPi;

  void build_filter() {
    // Root-raised cosine, roll-off 1.0, three symbols either side.
    float sum = 0.0f;
    for (size_t t = 0; t < kTaps; ++t) {
      const float v = (static_cast<float>(t) - static_cast<float>(kTaps / 2)) / static_cast<float>(kSamplesPerSymbol);
      float h;
      if (std::fabs(v) < 1e-4f) h = 4.0f / kPi;
      else if (std::fabs(std::fabs(v) - 0.25f) < 1e-4f) h = 1.0f;  // the limit of the expression below at |v| = 1/4
      else h = 4.0f * v * std::cos(kTwoPi * v) / (kPi * v * (1.0f - 16.0f * v * v));
      taps_[t] = h;
      sum += h;
    }
    for (float& h : taps_) h /= sum;
  }

  bool decide(float i, float q, Symbol* out) {
    if (++symbols_ == 0) symbols_ = 1u << 20;
    if (!have_symbol_) {
      have_symbol_ = true;
      last_i_ = ref_i_ = i; last_q_ = ref_q_ = q;
      return false;
    }
    // Fine frequency: every correct symbol step is an odd multiple of 45 degrees, so its fourth power is -1 when on frequency.
    float step_i = i * last_i_ + q * last_q_, step_q = q * last_i_ - i * last_q_;
    last_i_ = i; last_q_ = q;
    const float step_length = std::sqrt(step_i * step_i + step_q * step_q);
    if (step_length > 1e-12f) {
      step_i /= step_length; step_q /= step_length;
      const float a = step_i * step_i - step_q * step_q, b = 2.0f * step_i * step_q;
      const float k = symbols_ < 180 ? 1.0f / static_cast<float>(symbols_) : 1.0f / 180.0f;
      fine_i_ += k * (a * a - b * b - fine_i_);
      fine_q_ += k * (2.0f * a * b - fine_q_);
    }
    const float rotation = std::atan2(-fine_q_, -fine_i_) / 4.0f;
    const float rot_i = std::cos(rotation), rot_q = std::sin(rotation);

    // Symbol step against the running reference, with the residual rotation removed.
    float d_i = i * ref_i_ + q * ref_q_, d_q = q * ref_i_ - i * ref_q_;
    const float c_i = d_i * rot_i + d_q * rot_q, c_q = d_q * rot_i - d_i * rot_q;
    const bool negative_i = c_i < 0.0f, negative_q = c_q < 0.0f;
    out->dibit = static_cast<uint8_t>((negative_q ? 2u : 0u) | (negative_i ? 1u : 0u));
    const float length = std::sqrt(c_i * c_i + c_q * c_q);
    const float scale = length > 1e-12f ? 255.0f * 1.41421356f / length : 0.0f;
    const float high = std::fabs(c_q) * scale, low = std::fabs(c_i) * scale;
    out->soft_high = static_cast<uint8_t>(high > 255.0f ? 255.0f : high);
    out->soft_low = static_cast<uint8_t>(low > 255.0f ? 255.0f : low);

    // Reference for the next symbol: the old reference advanced by the decided step, blended with this symbol.
    const float move_i = (negative_i ? -0.70710678f : 0.70710678f), move_q = (negative_q ? -0.70710678f : 0.70710678f);
    const float turn_i = move_i * rot_i - move_q * rot_q, turn_q = move_i * rot_q + move_q * rot_i;
    const float advanced_i = ref_i_ * turn_i - ref_q_ * turn_q, advanced_q = ref_i_ * turn_q + ref_q_ * turn_i;
    constexpr float kNew = 0.5f;  // weight of the newest symbol; measured with tools/p25p2-bench.sh
    ref_i_ = (1.0f - kNew) * advanced_i + kNew * i;
    ref_q_ = (1.0f - kNew) * advanced_q + kNew * q;
    return true;
  }

  float taps_[kTaps];
  float line_i_[2 * kTaps], line_q_[2 * kTaps];
  size_t head_ = 0;
  uint32_t samples_ = 0, symbols_ = 0;
  float prev_i_ = 0, prev_q_ = 0, r1_i_ = 0, r1_q_ = 0;
  float osc_i_ = 1, osc_q_ = 0, step_i_ = 1, step_q_ = 0;
  float y_i_ = 0, y_q_ = 0, timing_i_ = 0, timing_q_ = 0;
  float countdown_ = 0;
  float last_i_ = 0, last_q_ = 0, ref_i_ = 0, ref_q_ = 0, fine_i_ = -1, fine_q_ = 0;
  bool have_symbol_ = false;
};

inline uint8_t duid_codeword_of(uint8_t duid) {
  uint8_t parity = 0;
  if ((duid & 1u) != 0) parity ^= 0x7u;
  if ((duid & 2u) != 0) parity ^= 0xEu;
  if ((duid & 4u) != 0) parity ^= 0xBu;
  if ((duid & 8u) != 0) parity ^= 0xDu;
  return static_cast<uint8_t>((duid << 4) | parity);
}

// Second try when more than one bit is wrong: the codeword that disagrees only with the least trusted bits, accepted
// when it beats every other codeword by a clear margin. `soft[0]` belongs to the codeword's high bit.
inline bool decode_duid_soft(uint8_t codeword, const uint8_t soft[8], uint8_t* duid) {
  constexpr int kMargin = 64;
  int best = 1 << 20, next = 1 << 20;
  uint8_t pick = 0;
  for (uint8_t candidate = 0; candidate < 16; ++candidate) {
    const uint8_t difference = static_cast<uint8_t>(codeword ^ duid_codeword_of(candidate));
    int cost = 0;
    for (int bit = 0; bit < 8; ++bit)
      if ((difference & (0x80u >> bit)) != 0) cost += soft[bit] + 1;
    if (cost < best) { next = best; best = cost; pick = candidate; }
    else if (cost < next) next = cost;
  }
  if (next - best < kMargin) return false;
  if (duid != nullptr) *duid = pick;
  return true;
}

// Extended Hamming (8,4) codeword of the data unit identifier; corrects one bit.
inline bool decode_duid(uint8_t codeword, uint8_t* duid, uint8_t* errors) {
  uint8_t best_duid = 0, best_errors = 9;
  for (uint8_t candidate = 0; candidate < 16; ++candidate) {
    uint8_t difference = static_cast<uint8_t>(codeword ^ duid_codeword_of(candidate));
    uint8_t distance = 0;
    while (difference != 0) { difference &= static_cast<uint8_t>(difference - 1u); ++distance; }
    if (distance < best_errors) { best_errors = distance; best_duid = candidate; }
  }
  if (duid != nullptr) *duid = best_duid;
  if (errors != nullptr) *errors = best_errors;
  return best_errors <= 1;
}

struct Slot {
  uint8_t dibits[kSlotDibits];       // [0..19] inter-slot signalling, [20..179] burst; polarity already corrected
  uint8_t soft_high[kSlotDibits];
  uint8_t soft_low[kSlotDibits];
  uint8_t duid_codeword = 0, duid = 0, duid_errors = 0;
  bool duid_valid = false;
  bool has_sync = false;             // this slot's signalling field is the sync word
  uint32_t start_symbol = 0;         // symbols since reset at the slot's first dibit; slots are 180 apart
  uint32_t generation = 0;           // counts grid placements; a change means earlier positions no longer apply
  uint8_t sync_age = 0;              // slots since the last sync word (0: this slot)
  bool corroborated = false;         // a second sync word has landed where this grid expects one
};

struct FramerStats {
  uint32_t sync_words = 0;
  uint32_t slots = 0;
  uint32_t voice = 0;    // 4V and 2V
  uint32_t control = 0;  // SACCH, FACCH and LCCH
  uint32_t unknown = 0;
  uint32_t truncated = 0;
  uint8_t best_sync_errors = 40;
  bool reverse_polarity = false;
};

class Framer {
 public:
  // Slots without a sync word that the grid carries before it is given up. Two of every four slots carry one, so this
  // rides over one missed pair.
  static constexpr uint32_t kGridLife = 6;

  void reset() {
    stats_ = {};
    history_ = 0;
    primed_ = 0;
    locked_ = false;
    size_ = 0;
    since_sync_ = 0;
    grid_syncs_ = 0;
    count_ = 0;
    ++generation_;  // survives a reset, so a consumer can tell the streams apart
    for (Symbol& s : recent_) s = {};
  }

  // One symbol in; true when slot() holds a complete new slot.
  bool push(const Symbol& symbol) {
    ++count_;
    recent_[count_ % 20] = symbol;
    history_ = ((history_ << 2) | symbol.dibit) & 0xFFFFFFFFFFULL;
    if (primed_ < 20) ++primed_;
    uint8_t errors = 40;
    bool inverted = false;
    if (primed_ == 20) {
      const uint8_t normal = count_bits(history_ ^ kSync), reverse = count_bits(history_ ^ kSyncInverted);
      inverted = reverse < normal;
      errors = inverted ? reverse : normal;
      if (errors < stats_.best_sync_errors) stats_.best_sync_errors = errors;
    }

    if (locked_ && size_ < kSlotDibits) store(size_++, symbol);

    // Where a sync word belongs on the grid, 20 dibits into the slot; or a perfect one elsewhere once the grid looks stale.
    const bool on_grid = locked_ && size_ == 20 && errors <= kSyncMaxErrorsOnGrid && inverted == stats_.reverse_polarity;
    const bool anchor = (!locked_ && errors <= kSyncMaxErrors) || (locked_ && size_ != 20 && errors == 0 && since_sync_ >= 4);
    if (anchor) {
      locked_ = true;
      stats_.reverse_polarity = inverted;
      const uint64_t word = inverted ? history_ ^ 0xAAAAAAAAAAULL : history_;
      for (size_t index = 0; index < 20; ++index) {
        slot_.dibits[19 - index] = static_cast<uint8_t>((word >> (index * 2)) & 3u);
        const Symbol& received = recent_[(count_ - index) % 20];
        slot_.soft_high[19 - index] = received.soft_high;
        slot_.soft_low[19 - index] = received.soft_low;
      }
      ++generation_;
      grid_syncs_ = 0;
      size_ = 20;
      slot_.start_symbol = count_ - 20;
    }
    if (anchor || on_grid) {
      ++stats_.sync_words;
      if (grid_syncs_ < 2) ++grid_syncs_;
      since_sync_ = 0;
      slot_.has_sync = true;
    }

    if (!locked_ || size_ < kSlotDibits) return false;
    finish_slot();
    size_ = 0;
    return true;
  }

  // The stream is ending: a started burst that never completed is counted.
  void finish() {
    if (locked_ && size_ >= 20) ++stats_.truncated;
    locked_ = false;
    size_ = 0;
  }

  const Slot& slot() const { return slot_; }
  const FramerStats& stats() const { return stats_; }
  bool locked() const { return locked_; }

 private:
  static uint8_t count_bits(uint64_t value) {
    uint8_t count = 0;
    while (value != 0) { value &= value - 1; ++count; }
    return count;
  }

  void store(size_t at, const Symbol& symbol) {
    if (at == 0) { slot_.has_sync = false; slot_.start_symbol = count_ - 1; }
    slot_.dibits[at] = static_cast<uint8_t>(stats_.reverse_polarity ? symbol.dibit ^ 2u : symbol.dibit);
    slot_.soft_high[at] = symbol.soft_high;
    slot_.soft_low[at] = symbol.soft_low;
  }

  void finish_slot() {
    slot_.duid_codeword = static_cast<uint8_t>((slot_.dibits[20] << 6) | (slot_.dibits[57] << 4) |
                                               (slot_.dibits[142] << 2) | slot_.dibits[179]);
    slot_.duid_valid = decode_duid(slot_.duid_codeword, &slot_.duid, &slot_.duid_errors);
    if (!slot_.duid_valid) {
      uint8_t soft[8];
      static constexpr uint8_t kAt[4] = {20, 57, 142, 179};
      for (int d = 0; d < 4; ++d) {
        soft[2 * d] = slot_.soft_high[kAt[d]];
        soft[2 * d + 1] = slot_.soft_low[kAt[d]];
      }
      slot_.duid_valid = decode_duid_soft(slot_.duid_codeword, soft, &slot_.duid);
    }
    const uint8_t type = slot_.duid;
    if (!slot_.duid_valid) ++stats_.unknown;
    else if (type == 0 || type == 6) ++stats_.voice;
    else if (type == 3 || type == 4 || type == 9 || type == 12 || type == 13 || type == 15) ++stats_.control;
    else ++stats_.unknown;
    ++stats_.slots;
    slot_.generation = generation_;
    slot_.sync_age = static_cast<uint8_t>(since_sync_);
    slot_.corroborated = grid_syncs_ >= 2;
    if (++since_sync_ > kGridLife) locked_ = false;
  }

  Slot slot_{};
  FramerStats stats_{};
  uint64_t history_ = 0;
  uint8_t primed_ = 0;
  bool locked_ = false;
  size_t size_ = 0;
  uint32_t since_sync_ = 0;
  uint32_t count_ = 0;
  uint32_t generation_ = 0;
  uint8_t grid_syncs_ = 0;
  Symbol recent_[20] = {};
};

struct Receiver {
  Demod demod;
  Framer framer;
  uint32_t symbols = 0;

  void reset() { demod.reset(); framer.reset(); symbols = 0; }
  bool push_symbol(const Symbol& symbol) { ++symbols; return framer.push(symbol); }
  bool push(float i, float q) {
    Symbol symbol;
    return demod.push(i, q, &symbol) && push_symbol(symbol);
  }
};

}  // namespace orcsdr::p25p2
