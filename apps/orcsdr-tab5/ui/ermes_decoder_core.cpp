#include "ermes_decoder_core.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include "pocsag_decoder_core.hpp"

namespace orcsdr::ermes {
namespace {

constexpr uint32_t kGenerator = 0x1ACDu;  // x^12+x^11+x^9+x^7+x^6+x^3+x^2+1
constexpr double kSps = static_cast<double>(kSampleRateHz) / kSymbolRateHz;  // 12.288 samples per symbol
// One level step of the 4-level alphabet is 1562.5 Hz; the stream is normalised so 1.0 is 19.2 kHz.
constexpr float kLevelUnit = 1562.5f / 19200.0f;
constexpr float kSyncCorrelation = 0.85f;
constexpr float kTimingGain = 0.01f;  // samples of correction per unit of timing error

struct SyndromeTable {
  uint16_t pos[30];
  constexpr SyndromeTable() : pos() {
    uint32_t r = 1;
    for (int i = 0; i < 30; ++i) {
      pos[i] = static_cast<uint16_t>(r);
      r <<= 1;
      if (r & 0x1000u) r ^= kGenerator;
    }
  }
};
constexpr SyndromeTable kSyndromes{};

uint32_t syndrome(uint32_t w30) {
  uint32_t r = 0;
  for (int i = 29; i >= 0; --i) {
    r = (r << 1) | ((w30 >> i) & 1u);
    if (r & 0x1000u) r ^= kGenerator;
  }
  return r;
}

int popcount32(uint32_t v) {
  int n = 0;
  for (; v; v &= v - 1u) ++n;
  return n;
}

// Level of a dibit (Gray code along ascending frequency: 00 -3, 01 -1, 11 +1, 10 +3).
int dibit_level(unsigned d) {
  static const int8_t kLevel[4] = {-3, -1, 3, 1};  // index = dibit value 00,01,10,11
  return kLevel[d & 3u];
}

unsigned level_dibit(float level) {
  if (level < -2.0f) return 0u;  // 00
  if (level < 0.0f) return 1u;   // 01
  if (level < 2.0f) return 3u;   // 11
  return 2u;                     // 10
}

// Preamble (15 symbols) then synchronisation word SW1 (15 symbols), ETS 300 133-4 5.2.
const char* const kPattern =
    "001000100010001000100010001000"
    "100010100010000010100000101010";

struct Pattern {
  int8_t level[30];
  int offset[30];  // samples back from the newest symbol end to symbol j's end
  float mean = 0.0f;
  float variance = 0.0f;
  Pattern() {
    float sum = 0.0f;
    for (int j = 0; j < 30; ++j) {
      const unsigned d = static_cast<unsigned>(((kPattern[2 * j] - '0') << 1) | (kPattern[2 * j + 1] - '0'));
      level[j] = static_cast<int8_t>(dibit_level(d));
      sum += level[j];
      offset[j] = static_cast<int>(std::lround((29 - j) * kSps));
    }
    mean = sum / 30.0f;
    float v = 0.0f;
    for (int j = 0; j < 30; ++j) v += (level[j] - mean) * (level[j] - mean);
    variance = v / 30.0f;
  }
};
const Pattern& pattern() {
  static const Pattern p;
  return p;
}

// ETS 300 133-2 table B.3 (ERMES alphanumeric set, indicator 00000) as Latin-1 code points. Greek capitals and the
// DC1 position (used as the end-of-message character) have no Latin-1 form: 0 means "show ?".
const uint8_t kAlpha[128] = {
    64, 163, 36, 165, 232, 233, 249, 236, 242, 231, 10, 216, 248, 13, 197, 229,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 27, 198, 230, 223, 201,
    32, 33, 34, 35, 164, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
    48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63,
    161, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79,
    80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 196, 214, 209, 220, 167,
    191, 97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111,
    112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 228, 246, 241, 252, 224};
constexpr unsigned kEom = 0x11u;
const char kNumeric[17] = "0123456789/ U-.%";

bool append_char(char* out, uint16_t* len, uint8_t latin1) {
  if (latin1 < 0x80) {
    if (*len + 1u >= pocsag::kMaxMessageChars) return false;
    out[(*len)++] = static_cast<char>(latin1);
  } else {
    if (*len + 2u >= pocsag::kMaxMessageChars) return false;
    out[(*len)++] = static_cast<char>(0xC0 | (latin1 >> 6));
    out[(*len)++] = static_cast<char>(0x80 | (latin1 & 0x3F));
  }
  return true;
}

}  // namespace

uint32_t encode_codeword(uint32_t info18) {
  info18 &= 0x3FFFFu;
  return (info18 << 12) | syndrome(info18 << 12);
}

int correct_codeword(uint32_t w, uint32_t* corrected) {
  w &= 0x3FFFFFFFu;
  const uint32_t s = syndrome(w);
  if (s == 0) {
    *corrected = w;
    return 0;
  }
  for (int i = 0; i < 30; ++i) {
    if (kSyndromes.pos[i] == s) {
      *corrected = w ^ (1u << i);
      return 1;
    }
  }
  for (int i = 0; i < 30; ++i) {
    for (int j = i + 1; j < 30; ++j) {
      if ((kSyndromes.pos[i] ^ kSyndromes.pos[j]) == s) {
        *corrected = w ^ (1u << i) ^ (1u << j);
        return 2;
      }
    }
  }
  return -1;
}

void Decoder::reset() {
  // Rebuilt in place: assigning a temporary would put the whole decoder (about 3.3 KB) on the radio task's stack.
  this->~Decoder();
  new (this) Decoder();
}

// The carrier has gone, so the end of the page being collected is noise. Random noise passes BCH(30,18) about one
// word in nine, mostly via 1-2 bit corrections. Scan backward for the last 3-word clean anchor ending in an exact
// (0-error) codeword so earlier bursts that recovered and the final readable words before a lost delimiter are kept,
// while boundary noise words are trimmed away.
void Decoder::trim_faded_tail() {
  if (!collecting_) return;
  uint16_t keep = 0;
  for (int i = static_cast<int>(word_count_); i >= 3; --i) {
    if (!lost_words_[i - 3] && word_errors_[i - 3] <= 1 && !lost_words_[i - 2] && word_errors_[i - 2] <= 1 &&
        !lost_words_[i - 1] && word_errors_[i - 1] == 0) {
      keep = static_cast<uint16_t>(i);
      break;
    }
  }
  if (keep == 0) {
    while (keep < word_count_ && !lost_words_[keep] && word_errors_[keep] == 0) ++keep;
  }
  while (word_count_ > keep) {
    --word_count_;
    if (lost_words_[word_count_]) --message_uncorrectable_;
    message_corrected_ = static_cast<uint16_t>(message_corrected_ - word_errors_[word_count_]);
    tail_cut_ = true;
  }
}

// About one noise word in nine passes the code check, so waiting for a run of unreadable words can hold a dead channel
// (and keep POCSAG and FLEX out) for a second or more. Each unreadable word adds one and each readable word takes two
// away: noise reaches the limit within about 0.15 s, a signal that still delivers more than a third of its words never does.
bool Decoder::carrier_gone(bool word_lost) {
  lost_level_ = word_lost ? static_cast<uint8_t>(lost_level_ + 1u) : lost_level_ > 2u ? static_cast<uint8_t>(lost_level_ - 2u) : 0u;
  return lost_level_ >= 18;
}

void Decoder::record_fec(pocsag::Stats* stats, uint8_t outcome) {
  stats->fec_history[stats->fec_history_write] = outcome;
  stats->fec_history_write = (stats->fec_history_write + 1u) % pocsag::Stats::kFecHistoryCapacity;
  if (stats->fec_history_count < pocsag::Stats::kFecHistoryCapacity) ++stats->fec_history_count;
}

void Decoder::process_sample(float sample, pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx) {
  x_pos_ = static_cast<uint8_t>((x_pos_ + 1u) & 15u);
  x_[x_pos_] = sample;
  ++n_;
  // Boxcar over one symbol (12.288 samples): twelve whole samples and 0.288 of the one before.
  float sum = 0.0f;
  for (unsigned k = 0; k < 12; ++k) sum += x_[(x_pos_ - k) & 15u];
  sum += 0.288f * x_[(x_pos_ - 12u) & 15u];
  const float y = sum * static_cast<float>(1.0 / kSps);
  y_[n_ & (kRing - 1)] = y;

  if (n_ > 400) {
    const Pattern& p = pattern();
    float s1 = 0.0f, s2 = 0.0f, sl = 0.0f;
    for (int j = 0; j < 30; ++j) {
      const float v = y_[(n_ - static_cast<uint64_t>(p.offset[j])) & (kRing - 1)];
      s1 += v;
      s2 += v * v;
      sl += v * p.level[j];
    }
    const float mean = s1 / 30.0f;
    const float var = s2 / 30.0f - mean * mean;
    const float cov = sl / 30.0f - mean * p.mean;
    float corr = 0.0f;
    if (var > 1e-12f) corr = cov / std::sqrt(var * p.variance);
    const float gain = cov / p.variance;
    const float offset = mean - gain * p.mean;
    const float mag = std::fabs(gain);
    const bool ok = std::fabs(corr) >= kSyncCorrelation && mag > 0.5f * kLevelUnit && mag < 2.0f * kLevelUnit &&
                    n_ >= holdoff_until_;
    if (ok && std::fabs(corr) > best_corr_) {
      pending_ = true;
      best_corr_ = std::fabs(corr);
      best_n_ = n_;
      best_offset_ = offset;
      best_gain_ = gain;
    }
    if (pending_ && n_ - best_n_ >= 6) {
      pending_ = false;
      best_corr_ = 0.0f;
      if (in_batch_) end_batch(stats, cb, ctx);
      begin_batch(best_offset_, best_gain_);
      next_symbol_ = static_cast<double>(best_n_) + kSps;
      holdoff_until_ = n_ + static_cast<uint64_t>(100 * kSps);
    }
  }

  if (in_batch_ && static_cast<double>(n_) >= next_symbol_) {
    // Sampled up to half a sample late; a symbol is 12.3 samples long.
    next_symbol_ += kSps;
    on_symbol(y, stats, cb, ctx);
  }
  if (locked_ && n_ - last_sync_n_ > 2u * kSampleRateHz) drop_lock(stats, cb, ctx);
}

void Decoder::begin_batch(float offset, float gain) {
  in_batch_ = true;
  offset_ = offset;
  gain_ = gain;
  inverted_ = gain < 0.0f;
  cw_bits_ = 0;
  cw_bit_count_ = 0;
  q_ = 0;
  apt_seen_ = false;
  message_start_ = 0;
  si_ok_ = 0;
  block_bits_ = 0;
  std::memset(block_, 0, sizeof(block_));
  lost_level_ = 0;
  symbols_in_batch_ = 0;
  prev_level_ = 0.0f;
  prev_soft_ = 0.0f;
  collecting_ = false;
  word_count_ = 0;
  last_sync_n_ = n_;
}

// The batch is real: its system information was readable. Only now does it show in the shared statistics.
void Decoder::accept_batch(pocsag::Stats* stats) {
  stats->fsk_deviation_hz = std::fabs(gain_) * 3.0f * 19200.0f;
  stats->frequency_offset_hz = offset_ * 19200.0f;
  stats->detected_baud = static_cast<uint16_t>(kBitRate);
  stats->inverted = inverted_;
  stats->narrow_filter = true;  // fed from the channel-filtered discriminator
  stats->is_flex = false;
  stats->is_ermes = true;
  stats->lock = pocsag::LockState::locked;
  ++stats->batches_synced;
  locked_ = true;
  last_sync_n_ = n_;
}

void Decoder::drop_lock(pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx) {
  if (in_batch_) {
    trim_faded_tail();
    end_batch(stats, cb, ctx);
  }
  in_batch_ = false;
  locked_ = false;
  stats->is_ermes = false;
  stats->lock = pocsag::LockState::lost;
  ++stats->sync_losses;
}

void Decoder::on_symbol(float y, pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx) {
  const float level = (y - offset_) / gain_;
  const unsigned d = level_dibit(level);
  // Follow slow carrier drift: the decided level gives the residual.
  const float residual = y - (offset_ + gain_ * dibit_level(d));
  offset_ += 0.004f * residual;
  // The synchronisation pattern alternates between the outer levels every symbol, which the channel filter and
  // the symbol integrator attenuate more than they do ordinary data, so the gain measured there is low. Follow the
  // outer levels (they have the least intersymbol interference) while the batch is read.
  if (std::fabs(level) > 2.0f) {
    const float rate = symbols_in_batch_ < 80 ? 0.05f : 0.01f;
    gain_ *= 1.0f + rate * (std::fabs(level) / 3.0f - 1.0f);
  }
  ++symbols_in_batch_;
  // Symbol timing: the transmitter and receiver clocks differ by tens of ppm, which moves the sampling point across a
  // batch (0.74 s, 2310 symbols). Mueller-Muller error from this and the previous decision (in level units), applied
  // as a small correction to the next symbol instant.
  {
    const float a_now = static_cast<float>(dibit_level(d));
    const float l_now = (y - offset_) / gain_;
    const float e = l_now * prev_level_ - prev_soft_ * a_now;
    prev_level_ = a_now;
    prev_soft_ = l_now;
    if (symbols_in_batch_ > 2) {
      next_symbol_ += static_cast<double>(std::max(-0.3f, std::min(0.3f, kTimingGain * e)));
    }
  }
  if (locked_) {
    const size_t w = stats->soft_symbol_write;
    stats->soft_symbols[w] = std::max(-1.5f, std::min(1.5f, level / 3.0f));
    stats->soft_idle_mask &= ~(1ULL << w);
    stats->soft_symbol_write = (w + 1u) % pocsag::Stats::kSoftSymbolCapacity;
    if (stats->soft_symbol_count < pocsag::Stats::kSoftSymbolCapacity) ++stats->soft_symbol_count;
    ++stats->soft_samples_total;
  }
  on_bits(d, stats, cb, ctx);
}

void Decoder::on_bits(uint32_t two, pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx) {
  if (q_ >= message_start_ && apt_seen_) {
    // Message partition: bits arrive column by column of a 9 x 30 matrix (ETS 300 133-4 clause 7).
    for (int b = 1; b >= 0; --b) {
      const uint32_t bit = (two >> b) & 1u;
      const uint16_t row = static_cast<uint16_t>(block_bits_ % 9u);
      const uint16_t col = static_cast<uint16_t>(block_bits_ / 9u);
      block_[row] |= bit << (29u - col);
      if (++block_bits_ == 270u) on_block(stats, cb, ctx);
      if (!in_batch_) return;
    }
    return;
  }
  cw_bits_ = ((cw_bits_ << 2) | two) & 0x3FFFFFFFu;
  cw_bit_count_ = static_cast<uint8_t>(cw_bit_count_ + 2u);
  if (cw_bit_count_ == 30) {
    cw_bit_count_ = 0;
    on_codeword(cw_bits_, stats, cb, ctx);
  }
}

void Decoder::on_codeword(uint32_t raw, pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx) {
  const uint16_t q = q_++;
  const bool is_apt = popcount32(raw ^ kAddressPartitionTerminator) <= 3;
  if (q >= 3 && is_apt) {
    apt_seen_ = true;
    // The message partition starts on the first codeword index that is 8 modulo 9 after the terminator
    // (4 + I + J is a multiple of 9, counting the synchronisation word, ETS 300 133-4 table 1 note 1).
    message_start_ = static_cast<uint16_t>(q + 1u);
    while (message_start_ % 9u != 8u) ++message_start_;
    return;
  }
  if (apt_seen_) return;  // filler terminators before the first codeblock (handled by counting)
  if (q >= 3) {
    // Address partition words are not needed (the message header repeats the address), only whether they are readable:
    // without this, a signal that fades before the terminator would hold the channel until the two-second limit.
    uint32_t unused = 0;
    if (carrier_gone(correct_codeword(raw, &unused) < 0)) drop_lock(stats, cb, ctx);
    return;
  }
  uint32_t fixed = 0;
  const int errors = correct_codeword(raw, &fixed);
  {
    // The three system-information words decide whether this is a batch at all; they are counted in the shared
    // statistics only once it is accepted (below), so a false sync leaves no trace.
    si_errors_[q] = static_cast<int8_t>(errors);
    if (errors >= 0) ++si_ok_;
    si_words_[q] = errors >= 0 ? (fixed >> 12) : 0u;
    if (q == 2) {
      if (si_ok_ < 2) {
        // Not a real batch: forget it so POCSAG and FLEX are not held off.
        ++stats->sync_misses;
        in_batch_ = false;
        if (locked_) {
          locked_ = false;
          stats->is_ermes = false;
          stats->lock = pocsag::LockState::searching;
        }
        return;
      }
      for (int i = 0; i < 3; ++i) {
        ++stats->codewords_total;
        if (si_errors_[i] == 0) {
          ++stats->codewords_valid;
          record_fec(stats, 0);
        } else if (si_errors_[i] > 0) {
          ++stats->codewords_corrected;
          stats->corrected_bit_count += static_cast<uint32_t>(si_errors_[i]);
          record_fec(stats, 1);
        } else {
          ++stats->codewords_uncorrectable;
          record_fec(stats, 2);
        }
      }
      accept_batch(stats);
      if (si_ok_ == 3) {
        const uint64_t si = (static_cast<uint64_t>(si_words_[0]) << 18) | si_words_[1];  // 36 bits
        si_.valid = true;
        si_.country = static_cast<uint8_t>((si >> 29) & 0x7F);
        si_.operator_code = static_cast<uint8_t>((si >> 26) & 0x7);
        si_.paging_area = static_cast<uint8_t>((si >> 20) & 0x3F);
        si_.cycle = static_cast<uint8_t>((si >> 7) & 0x3F);
        si_.subsequence = static_cast<uint8_t>((si >> 4) & 0x7);
        si_.batch = static_cast<uint8_t>(si & 0xF);
      }
    }
  }
}

void Decoder::on_block(pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx) {
  uint32_t row[9];
  std::memcpy(row, block_, sizeof(row));
  std::memset(block_, 0, sizeof(block_));
  block_bits_ = 0;
  for (int i = 0; i < 9; ++i) {
    const uint32_t raw = row[i];
    if (popcount32(raw ^ kMessageDelimiter) <= 3) {
      end_message(false, stats, cb, ctx);
      lost_level_ = 0;
      continue;
    }
    if (popcount32(raw ^ kAddressPartitionTerminator) <= 3) continue;  // filler is not a message
    uint32_t fixed = 0;
    const int errors = correct_codeword(raw, &fixed);
    ++stats->codewords_total;
    if (errors == 0) {
      ++stats->codewords_valid;
      record_fec(stats, 0);
    } else if (errors > 0) {
      ++stats->codewords_corrected;
      stats->corrected_bit_count += static_cast<uint32_t>(errors);
      record_fec(stats, 1);
    } else {
      ++stats->codewords_uncorrectable;
      record_fec(stats, 2);
    }
    on_message_word(errors, fixed, raw, stats, cb, ctx);
    if (carrier_gone(errors < 0)) {
      drop_lock(stats, cb, ctx);
      return;
    }
  }
}

void Decoder::on_message_word(int errors, uint32_t fixed, uint32_t raw, pocsag::Stats*, pocsag::MessageCallback,
                              void*) {
  (void)raw;
  if (!collecting_) {
    collecting_ = true;
    word_count_ = 0;
    message_corrected_ = 0;
    message_uncorrectable_ = 0;
    message_truncated_ = false;
    tail_cut_ = false;
  }
  if (word_count_ >= kMaxMessageWords) {
    message_truncated_ = true;
    return;
  }
  words_[word_count_] = errors >= 0 ? (fixed >> 12) : 0u;
  lost_words_[word_count_] = errors < 0 ? 1u : 0u;
  word_errors_[word_count_] = errors > 0 ? static_cast<uint8_t>(errors) : 0u;
  if (errors > 0) message_corrected_ = static_cast<uint16_t>(message_corrected_ + errors);
  if (errors < 0) ++message_uncorrectable_;
  ++word_count_;
}

namespace {
// Bit `pos` (0 = first bit sent) of a stream of 18-bit words.
unsigned stream_bit(const uint32_t* words, uint16_t pos) {
  return (words[pos / 18u] >> (17u - pos % 18u)) & 1u;
}
bool stream_lost(const uint8_t* lost, uint16_t pos) { return lost[pos / 18u] != 0; }
uint32_t stream_bits(const uint32_t* words, uint16_t pos, unsigned n) {
  uint32_t v = 0;
  for (unsigned i = 0; i < n; ++i) v = (v << 1) | stream_bit(words, static_cast<uint16_t>(pos + i));
  return v;
}
}  // namespace

void Decoder::end_message(bool batch_ended, pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx) {
  if (!collecting_) return;
  collecting_ = false;
  const uint16_t count = word_count_;
  word_count_ = 0;
  if (count < 2 || lost_words_[0] || lost_words_[1]) {
    ++stats->addresses_dropped;  // no readable header: nobody to attribute the text to
    return;
  }
  const uint32_t h0 = words_[0];
  const uint32_t h1 = words_[1];
  pocsag::Message msg{};
  msg.is_ermes = true;
  msg.capcode = (h0 << 4) | (h1 >> 14);  // 22-bit local address: initial address then batch number
  const bool external = ((h1 >> 8) & 1u) != 0;
  const bool aii = ((h1 >> 7) & 1u) != 0;
  const uint32_t vif = h1 & 0x7Fu;
  unsigned category = 0;
  bool long_part = false;
  uint16_t pos = 36;
  if (external) pos = static_cast<uint16_t>(pos + 13);
  if (!aii) {
    category = (vif >> 4) & 3u;
  } else {
    const unsigned ait = (vif >> 4) & 7u;
    if (ait == 0 || ait == 1 || ait == 5 || ait == 6) {
      long_part = true;
      // The additional information field carries the category; without it the page cannot be read at all.
      const uint16_t need = static_cast<uint16_t>(18 + ((ait == 5 || ait == 6) ? 7 : 0));
      bool header_lost = pos + need > count * 18u;
      for (uint16_t w = pos / 18u; !header_lost && w <= (pos + need - 1u) / 18u; ++w) header_lost = lost_words_[w] != 0;
      if (header_lost) {
        ++stats->addresses_dropped;
        return;
      }
      category = stream_bits(words_, pos, 2);
      pos = static_cast<uint16_t>(pos + need);
    } else {
      return;  // remote programming, miscellaneous, temporary address pointers: not text for the user
    }
  }
  pos = static_cast<uint16_t>((pos + 17u) / 18u * 18u);  // the data starts on a codeword boundary
  msg.function = static_cast<uint8_t>(category);
  msg.baud = static_cast<uint16_t>(kBitRate);
  msg.inverted = inverted_;
  msg.corrected_bits = message_corrected_;
  msg.uncorrectable_words = message_uncorrectable_;
  msg.truncated = message_truncated_;
  msg.incomplete = long_part || batch_ended;
  const uint16_t total_bits = static_cast<uint16_t>(count * 18u);
  uint16_t len = 0;
  uint16_t alpha_bits = 0;
  uint16_t numeric_bits = 0;
  switch (category) {
    case 0:
      msg.type = pocsag::MessageType::tone_only;
      break;
    case 1: {
      msg.type = pocsag::MessageType::numeric;
      uint16_t digits = 0;
      uint16_t trailing_spaces = 0;
      bool full = false;
      for (; pos + 4u <= total_bits; pos = static_cast<uint16_t>(pos + 4)) {
        const bool gone = stream_lost(lost_words_, pos) || stream_lost(lost_words_, static_cast<uint16_t>(pos + 3));
        const char c = gone ? '?' : kNumeric[stream_bits(words_, pos, 4)];
        ++digits;
        if (c == ' ') ++trailing_spaces;
        else trailing_spaces = 0;
        if (!full && !append_char(msg.text, &len, static_cast<uint8_t>(c))) { msg.truncated = true; full = true; }
      }
      while (len && msg.text[len - 1] == ' ') --len;  // filler spaces
      numeric_bits = static_cast<uint16_t>((digits - trailing_spaces) * 4u);
      break;
    }
    case 2: {
      msg.type = pocsag::MessageType::alpha;
      bool ended = false;
      uint16_t codes = 0;
      bool full = false;  // text buffer full: stop appending, keep counting the codes received
      for (; pos + 7u <= total_bits; pos = static_cast<uint16_t>(pos + 7)) {
        ++codes;
        if (stream_lost(lost_words_, pos) || stream_lost(lost_words_, static_cast<uint16_t>(pos + 6))) {
          if (!full && !append_char(msg.text, &len, '?')) { msg.truncated = true; full = true; }
          continue;
        }
        const unsigned code = stream_bits(words_, pos, 7);
        if (code == kEom) { ended = true; --codes; break; }  // the end marker is not payload
        uint8_t ch = kAlpha[code];
        if (ch == 10 || ch == 13) ch = ' ';
        if (ch == 27) continue;
        if (ch == 0) ch = '?';
        if (!full && !append_char(msg.text, &len, ch)) { msg.truncated = true; full = true; }
      }
      // The end-of-message character settles it, even when the batch ran out before the closing delimiter.
      if (ended) {
        msg.incomplete = long_part;
        if (!tail_cut_) {
          const uint16_t after_eom = static_cast<uint16_t>((pos + 6u) / 18u + 1u);
          if (after_eom + 1u < count || (after_eom < count && !lost_words_[after_eom])) {
            ++stats->addresses_dropped;  // a following page merged behind an unreadable delimiter is not silently hidden
          }
        }
      } else if (!msg.truncated) {
        msg.incomplete = true;
      }
      alpha_bits = static_cast<uint16_t>(codes * 7u);  // received bits: one 7-bit code each
      break;
    }
    default: {
      msg.type = pocsag::MessageType::raw;  // transparent data: shown as hex up to the closing 1 bit
      // The closing 1 bit marks the end of the data. If the last word was lost the end is unknown: show what was
      // readable and say so, rather than treating a zero filled in for the lost word as data.
      int last = -1;
      for (uint16_t b = pos; b < total_bits; ++b) {
        if (!stream_lost(lost_words_, b) && stream_bit(words_, b)) last = b;
      }
      const bool end_unknown = tail_cut_ || lost_words_[count - 1];
      if (end_unknown) msg.incomplete = true;
      uint16_t bits = last > static_cast<int>(pos) ? static_cast<uint16_t>(last - pos) : 0;
      if (end_unknown) {
        // The closing 1 bit was never read, so a 1 before it is data, not the end: keep every bit up to the last
        // readable word (the unreadable part is not guessed at).
        const uint16_t known_end = static_cast<uint16_t>((tail_cut_ ? count : count - 1u) * 18u);
        bits = known_end > pos ? static_cast<uint16_t>(known_end - pos) : 0;
      }
      msg.payload_bit_len = bits;
      static const char kHex[] = "0123456789ABCDEF";
      for (uint16_t b = 0; b < bits; b = static_cast<uint16_t>(b + 4)) {
        unsigned v = 0;
        bool gone = false;
        for (unsigned k = 0; k < 4; ++k) {
          v <<= 1;
          if (b + k < bits) {
            const uint16_t at = static_cast<uint16_t>(pos + b + k);
            gone = gone || stream_lost(lost_words_, at);
            v |= stream_bit(words_, at);
          }
        }
        if (!append_char(msg.text, &len, static_cast<uint8_t>(gone ? '?' : kHex[v]))) { msg.truncated = true; break; }
      }
      break;
    }
  }
  msg.text[len] = '\0';
  msg.text_length = len;
  // Application metadata: readable text for numeric and alphanumeric pages, binary for transparent data.
  if (len > 0) {
    const bool block16 = msg.payload_bit_len >= 128 && msg.payload_bit_len % 128 == 0;
    msg.app.format = category == 3 ? (block16 ? pager_app::PayloadFormat::binary_block16
                                              : pager_app::PayloadFormat::binary_unaligned)
                                   : pager_app::PayloadFormat::readable_text;
    msg.app.aligned16 = category == 3 && block16;
    msg.app.decoded_bytes = category == 3 ? static_cast<uint16_t>((msg.payload_bit_len + 7u) / 8u) : len;
    // payload_bits = bits received for the page: 4 per numeric digit, 7 per alphanumeric code, exact for transparent.
    msg.app.payload_bits = category == 3 ? msg.payload_bit_len
                         : category == 1 ? numeric_bits : alpha_bits;
  }
  ++stats->messages_decoded;
  if (msg.type == pocsag::MessageType::alpha) ++stats->messages_alpha;
  if (msg.type == pocsag::MessageType::numeric) ++stats->messages_numeric;
  if (msg.type == pocsag::MessageType::tone_only) ++stats->messages_tone_only;
  if (msg.truncated) ++stats->messages_truncated;
  if (msg.incomplete) ++stats->messages_incomplete;
  if (cb) cb(msg, ctx);
}

void Decoder::end_batch(pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx) {
  end_message(true, stats, cb, ctx);
  in_batch_ = false;
}

}  // namespace orcsdr::ermes
