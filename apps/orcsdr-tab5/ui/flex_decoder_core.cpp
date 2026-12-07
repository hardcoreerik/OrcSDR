#include "flex_decoder_core.hpp"
#include "pocsag_decoder_core.hpp"
#include "pager_app_layer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <new>

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

namespace orcsdr::flex {
namespace {

constexpr uint16_t kBchPoly = 0x369u;

int popcount32(uint32_t v) {
  int c = 0;
  while (v) {
    v &= (v - 1u);
    ++c;
  }
  return c;
}

int popcount64(uint64_t v) {
  int c = 0;
  while (v) {
    v &= (v - 1ULL);
    ++c;
  }
  return c;
}

inline bool bit_get(const uint8_t* buf, size_t idx) {
  return ((buf[idx >> 3] >> (idx & 7u)) & 1u) != 0;
}

inline void bit_set(uint8_t* buf, size_t idx, bool v) {
  const uint8_t mask = static_cast<uint8_t>(1u << (idx & 7u));
  if (v) buf[idx >> 3] |= mask;
  else buf[idx >> 3] &= static_cast<uint8_t>(~mask);
}

bool bits_equal(const uint8_t* d1, const uint8_t* l1, size_t off1,
                const uint8_t* d2, const uint8_t* l2, size_t off2, size_t n_bits) {
  for (size_t i = 0; i < n_bits; ++i) {
    const bool lost1 = bit_get(l1, off1 + i);
    const bool lost2 = bit_get(l2, off2 + i);
    if (lost1 != lost2) return false;
    if (!lost1 && bit_get(d1, off1 + i) != bit_get(d2, off2 + i)) return false;
  }
  return true;
}

// ARIB STD-43A Section 3.10.1.2 termination fill removal.
size_t terminate_flex_binary_bits(const uint8_t* bits, const uint8_t* lost,
                                  size_t n_bits, uint8_t blocking, bool is_last,
                                  bool* out_fill_invalid) {
  if (out_fill_invalid) *out_fill_invalid = false;
  if (n_bits == 0 || blocking == 0) return n_bits;
  if (n_bits >= 21u) {
    for (size_t i = n_bits - 21u; i < n_bits; ++i) {
      if (bit_get(lost, i)) return n_bits;
    }
  }
  if (!is_last) {
    return n_bits - (n_bits % blocking);
  }
  if (n_bits >= 42u && ((n_bits - 21u) % blocking) == 0 && (n_bits - 21u) >= blocking) {
    const bool v = bit_get(bits, n_bits - 21u);
    bool uniform = true;
    for (size_t i = n_bits - 20u; i < n_bits; ++i) {
      if (bit_get(bits, i) != v) {
        uniform = false;
        break;
      }
    }
    if (uniform) {
      bool inverse = true;
      for (size_t i = 1u; i <= blocking; ++i) {
        const size_t idx = n_bits - 21u - i;
        if (bit_get(lost, idx) || bit_get(bits, idx) == v) {
          inverse = false;
          break;
        }
      }
      if (inverse) return n_bits - 21u;
    }
  }
  const size_t word_base = (n_bits >= 21u) ? (n_bits - 21u) : 0u;
  const bool top = bit_get(bits, n_bits - 1u);
  size_t run = 0;
  while (run < (n_bits - word_base) && bit_get(bits, n_bits - 1u - run) == top) {
    ++run;
  }
  if (run == (n_bits - word_base)) {
    return n_bits - (n_bits % blocking);
  }
  if (run >= blocking) {
    if (((n_bits - run) % blocking) == 0) return n_bits - run;
    if (out_fill_invalid) *out_fill_invalid = true;
    return n_bits;
  }
  return n_bits - (n_bits % blocking);
}

// ARIB STD-43A Section 3.10.1.2 8-bit signature: 1's complement of bytewise LSB-first sum.
uint8_t flex_binary_signature(const uint8_t* bits, size_t n_bits) {
  uint32_t sum = 0;
  uint8_t acc = 0;
  for (size_t i = 0; i < n_bits; ++i) {
    if (bit_get(bits, i)) acc |= static_cast<uint8_t>(1u << (i & 7u));
    if ((i & 7u) == 7u) {
      sum += acc;
      acc = 0;
    }
  }
  if ((n_bits & 7u) != 0) sum += acc;
  return static_cast<uint8_t>((~sum) & 0xFFu);
}

// Canonical MSB-nibble-first hex serialization of an LSB-first FLEX binary bit stream.
void serialize_canonical_hex(const uint8_t* bits, const uint8_t* lost, size_t n_bits,
                             char* out, size_t out_cap, size_t* out_len, bool* out_trunc) {
  static constexpr char kHex[17] = "0123456789ABCDEF";
  size_t hi = 0;
  bool trunc = false;
  auto emit = [&](char ch) {
    if (hi + 1u < out_cap) out[hi++] = ch;
    else trunc = true;
  };
  const size_t full_bytes = n_bits / 8u;
  for (size_t k = 0; k < full_bytes; ++k) {
    const size_t base = k * 8u;
    uint8_t lo = 0, hi_n = 0;
    bool lo_lost = false, hi_lost = false;
    for (size_t b = 0; b < 4u; ++b) {
      if (bit_get(lost, base + b)) lo_lost = true;
      else if (bit_get(bits, base + b)) lo |= static_cast<uint8_t>(1u << b);
      if (bit_get(lost, base + 4u + b)) hi_lost = true;
      else if (bit_get(bits, base + 4u + b)) hi_n |= static_cast<uint8_t>(1u << b);
    }
    emit(hi_lost ? '?' : kHex[hi_n]);
    emit(lo_lost ? '?' : kHex[lo]);
  }
  const size_t rem = n_bits % 8u;
  if (rem > 0) {
    const size_t base = full_bytes * 8u;
    uint8_t lo = 0;
    bool lo_lost = false;
    const size_t lo_bits = std::min<size_t>(rem, 4u);
    for (size_t b = 0; b < lo_bits; ++b) {
      if (bit_get(lost, base + b)) lo_lost = true;
      else if (bit_get(bits, base + b)) lo |= static_cast<uint8_t>(1u << b);
    }
    if (rem > 4u) {
      uint8_t hi_n = 0;
      bool hi_lost = false;
      for (size_t b = 4u; b < rem; ++b) {
        if (bit_get(lost, base + b)) hi_lost = true;
        else if (bit_get(bits, base + b)) hi_n |= static_cast<uint8_t>(1u << (b - 4u));
      }
      emit(hi_lost ? '?' : kHex[hi_n]);
    }
    emit(lo_lost ? '?' : kHex[lo]);
  }
  if (out_cap > 0) out[hi] = '\0';
  if (out_len) *out_len = hi;
  if (out_trunc) *out_trunc = trunc;
}

uint32_t rev32(uint32_t v) {
  uint32_t r = 0;
  for (int i = 0; i < 32; ++i) {
    r = (r << 1) | (v & 1u);
    v >>= 1;
  }
  return r;
}

uint16_t bch_remainder(uint32_t value31) {
  uint32_t reg = 0;
  for (int i = 30; i >= 0; --i) {
    reg = (reg << 1) | ((value31 >> i) & 1u);
    if (reg & 0x400u) reg ^= (0x400u | kBchPoly);
  }
  return static_cast<uint16_t>(reg & 0x3FFu);
}

struct FlexBchTable {
  std::array<int32_t, 1024> pattern{};
  std::array<uint8_t, 1024> weight{};
  FlexBchTable() {
    pattern.fill(-1);
    weight.fill(255);
    pattern[0] = 0;
    weight[0] = 0;
    for (int i = 0; i < 31; ++i) {
      const uint32_t e = 1u << i;
      const uint16_t s = bch_remainder(e);
      if (pattern[s] < 0) {
        pattern[s] = static_cast<int32_t>(e);
        weight[s] = 1;
      }
    }
    for (int i = 0; i < 31; ++i) {
      for (int j = i + 1; j < 31; ++j) {
        const uint32_t e = (1u << i) | (1u << j);
        const uint16_t s = bch_remainder(e);
        if (pattern[s] < 0) {
          pattern[s] = static_cast<int32_t>(e);
          weight[s] = 2;
        }
      }
    }
  }
};

const FlexBchTable* bch_table() {
#if defined(ESP_PLATFORM)
  // PSRAM-allocated on target so the 5 KB syndrome table does not reserve
  // internal-DRAM BSS at link time (same guard as pocsag_decoder_core.cpp).
  static FlexBchTable* table = nullptr;
  if (!table) {
    void* mem = heap_caps_malloc(sizeof(FlexBchTable), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!mem) mem = heap_caps_malloc(sizeof(FlexBchTable), MALLOC_CAP_8BIT);
    if (mem) table = new (mem) FlexBchTable();
  }
  return table;
#else
  static const FlexBchTable table;
  return &table;
#endif
}

struct SyncMode {
  uint16_t code;
  uint16_t baud;
  uint8_t levels;
  uint8_t phases;
  uint16_t sps;
};

constexpr SyncMode kSyncModes[4] = {
    {0x870Cu, 1600, 2, 1, 24},  // 1600 bps, 2-FSK, 1 phase (1600 sps)
    {0xB068u, 3200, 4, 2, 24},  // 3200 bps, 4-FSK, 2 phases (1600 sps)
    {0x7B18u, 3200, 2, 2, 12},  // 3200 bps, 2-FSK, 2 phases (3200 sps)
    {0xDEA0u, 6400, 4, 4, 12},  // 6400 bps, 4-FSK, 4 phases (3200 sps)
};

bool valid_4bit_checksum(uint32_t data21) {
  const uint32_t sum = (((data21 >> 4) & 0xFu) + ((data21 >> 8) & 0xFu) +
                        ((data21 >> 12) & 0xFu) + ((data21 >> 16) & 0xFu) +
                        ((data21 >> 20) & 0x1u)) & 0xFu;
  return ((~sum) & 0xFu) == (data21 & 0xFu);
}

constexpr char kFlexNumericChars[17] = "0123456789.U -][";

size_t trim_spaces_inplace(char* buf, size_t len) {
  size_t lead = 0;
  while (lead < len && buf[lead] == ' ') ++lead;
  size_t end = len;
  while (end > lead && buf[end - 1] == ' ') --end;
  const size_t out_len = end - lead;
  if (lead > 0 && out_len > 0) std::memmove(buf, buf + lead, out_len);
  buf[out_len] = '\0';
  return out_len;
}

}  // namespace

uint32_t FlexDecoder::encode_codeword(uint32_t data21) {
  // MSB-first 31-bit BCH word with data in bits 30..10 (rev of LSB-first data21).
  uint32_t msb31 = 0;
  for (int i = 0; i < 21; ++i) {
    if ((data21 >> i) & 1u) msb31 |= (1u << (30 - i));
  }
  msb31 |= bch_remainder(msb31);
  // Put MSB-first 31-bit word into bits 31..1, even parity in bit 0, then reverse to LSB-first.
  uint32_t msb32 = msb31 << 1;
  if (popcount32(msb32) & 1) msb32 |= 1u;
  return rev32(msb32);
}

int FlexDecoder::correct_codeword(uint32_t word32, uint32_t* out_data21) {
  const uint32_t msb32 = rev32(word32);
  uint32_t v31 = (msb32 >> 1) & 0x7FFFFFFFu;
  const uint16_t syn = bch_remainder(v31);
  const FlexBchTable* tbl = bch_table();
  if (!tbl) return -1;
  const int32_t err = tbl->pattern[syn];
  if (err < 0) return -1;
  v31 ^= static_cast<uint32_t>(err);
  int errs = tbl->weight[syn];
  // Check overall even parity against bit 0 (the LSB of msb32); a 1-bit parity-only error
  // only flips the parity bit if syndrome == 0.
  const uint32_t full = (v31 << 1) | (msb32 & 1u);
  if (popcount32(full) & 1) {
    if (errs == 0) errs = 1;
    else if (errs == 2) return -1;  // 3+ bit error
    else ++errs;
  }
  if (out_data21) *out_data21 = rev32(v31 << 1) & 0x1FFFFFu;
  return errs;
}

int FlexDecoder::correct_codeword_soft(uint32_t word32, const uint8_t conf[32],
                                       uint32_t* out_data21) {
  const int hard_errs = correct_codeword(word32, out_data21);
  if (hard_errs >= 0 || !conf) return hard_errs;

  // Chase-2: locate the 4 lowest-confidence bit positions in the 32-bit codeword.
  uint8_t weak[4] = {0, 1, 2, 3};
  for (int i = 0; i < 4; ++i) {
    uint8_t idx = static_cast<uint8_t>(i);
    uint8_t best_c = 255;
    for (int j = 0; j < 32; ++j) {
      bool used = false;
      for (int k = 0; k < i; ++k) {
        if (weak[k] == static_cast<uint8_t>(j)) { used = true; break; }
      }
      if (!used && conf[j] < best_c) {
        best_c = conf[j];
        idx = static_cast<uint8_t>(j);
      }
    }
    weak[i] = idx;
  }

  int best_cost = 1000000;
  uint32_t best_data = 0;
  int best_errs = -1;

  // 1-bit forced flips on weak[0..3]
  for (int a = 0; a < 4; ++a) {
    if (conf[weak[a]] >= 120u) continue;
    uint32_t cand = 0;
    const int e = correct_codeword(word32 ^ (1u << weak[a]), &cand);
    if (e >= 0 && 1 + e <= 3) {
      const int cost = static_cast<int>(conf[weak[a]]) + e * 128;
      if (cost < best_cost) {
        best_cost = cost;
        best_data = cand;
        best_errs = 1 + e;
      }
    }
  }

  // 2-bit forced flips on pairs of weak[0..3]
  for (int a = 0; a < 4; ++a) {
    if (conf[weak[a]] >= 100u) continue;
    for (int b = a + 1; b < 4; ++b) {
      if (conf[weak[b]] >= 100u) continue;
      uint32_t cand = 0;
      const int e = correct_codeword(word32 ^ (1u << weak[a]) ^ (1u << weak[b]), &cand);
      if (e >= 0 && 2 + e <= 3) {
        const int cost = static_cast<int>(conf[weak[a]]) + static_cast<int>(conf[weak[b]]) + e * 128;
        if (cost < best_cost) {
          best_cost = cost;
          best_data = cand;
          best_errs = 2 + e;
        }
      }
    }
  }

  if (best_errs >= 0 && out_data21) *out_data21 = best_data;
  return best_errs;
}

FlexDecoder::FlexDecoder() { reset(); }

void FlexDecoder::enter_search() {
  state_ = State::search_sync1;
  baud_ = 0;
  levels_ = 2;
  num_phases_ = 1;
  sps_ = 24;
  inverted_ = false;
  sync_shift_ = 0;
  soft_hist_pos_ = 0;
  std::memset(soft_hist_, 0, sizeof(soft_hist_));
  sym_count_ = 0;
  block_idx_ = 0;
  block_bit_ = 0;
  has_fiw_ = false;
}

void FlexDecoder::reset() {
  enter_search();
  sample_counter_ = 0;
  symbol_accum_ = 0.0f;
  symbol_accum_count_ = 0;
  head_sum_ = 0.0f;
  tail_sum_ = 0.0f;
  last_tail_sum_ = 0.0f;
  last_soft_ = 0.0f;
  timing_residue_ = 0.0f;
  dc_center_ = 0.0f;
  sync_dc_ = 0.0f;
  outer_env_ = 0.1f;
  for (auto& slot : frag_slots_) slot = FragSlot{};
  for (auto& grp : groups_) grp = GroupSlot{};
  for (auto& link : header_links_) link = HeaderLink{};
  last_link_frame_ = 0xFFFFu;
  has_active_frag_.store(false, std::memory_order_release);
}

void FlexDecoder::refresh_active_frag_flag() {
  bool any = false;
  for (const auto& slot : frag_slots_) {
    if (slot.active) {
      any = true;
      break;
    }
  }
  has_active_frag_.store(any, std::memory_order_release);
}

bool FlexDecoder::step_timing(float signed_sample, uint16_t sps, float* out_soft) {
  const float s_in = (state_ == State::search_sync1) ? signed_sample : (signed_sample - dc_center_);
  const int16_t half = static_cast<int16_t>(sps / 2);
  const int16_t edge_skip = static_cast<int16_t>(sps / 8);
  if (sample_counter_ >= edge_skip && sample_counter_ < static_cast<int16_t>(sps) - edge_skip) {
    symbol_accum_ += s_in;
    ++symbol_accum_count_;
  }
  if (sample_counter_ < half) head_sum_ += s_in;
  else tail_sum_ += s_in;

  if (++sample_counter_ < static_cast<int16_t>(sps)) return false;

  const float soft = symbol_accum_ / static_cast<float>(std::max<uint16_t>(1, symbol_accum_count_));
  *out_soft = soft;

  // Only track timing on clear sign transitions (and symmetric crossings in 4-FSK).
  const float ref = (state_ == State::search_sync1) ? sync_dc_ : 0.0f;
  const float soft_c = soft - ref;
  const float last_c = last_soft_ - ref;
  const bool sign_cross = (last_c != 0.0f) && ((soft_c > 0.0f) != (last_c > 0.0f));
  const bool sym_ok = (state_ != State::read_blocks || levels_ != 4) ||
                      (std::fabs(std::fabs(soft_c) - std::fabs(last_c)) < outer_env_ * 0.45f);
  if (sign_cross && sym_ok) {
    const float edge = (head_sum_ - ref * static_cast<float>(half)) +
                       (last_tail_sum_ - ref * static_cast<float>(sps - half));
    const float sign = (soft_c > 0.0f) ? 1.0f : -1.0f;
    const float norm = std::max(0.02f, std::fabs(soft_c)) * static_cast<float>(sps);
    const float gain = (state_ == State::read_blocks && levels_ == 4) ? 0.5f : 1.5f;
    const float step = std::clamp((edge * sign) / norm, -1.0f, 1.0f) * gain;
    timing_residue_ += step;
    const int adjust = static_cast<int>(std::lround(timing_residue_));
    timing_residue_ -= static_cast<float>(adjust);
    sample_counter_ = static_cast<int16_t>(std::clamp(adjust, -2, 2));
  } else {
    sample_counter_ = 0;
  }

  last_tail_sum_ = tail_sum_;
  last_soft_ = soft;
  head_sum_ = 0.0f;
  tail_sum_ = 0.0f;
  symbol_accum_ = 0.0f;
  symbol_accum_count_ = 0;
  return true;
}

void FlexDecoder::record_soft(pocsag::Stats* stats, float norm_sample, bool idle) {
  if (!stats) return;
  const size_t w = stats->soft_symbol_write;
  stats->soft_symbols[w] = std::clamp(norm_sample, -1.5f, 1.5f);
  if (idle) stats->soft_idle_mask |= (1ULL << w);
  else stats->soft_idle_mask &= ~(1ULL << w);
  stats->soft_symbol_write = (w + 1u) % pocsag::Stats::kSoftSymbolCapacity;
  if (stats->soft_symbol_count < pocsag::Stats::kSoftSymbolCapacity) ++stats->soft_symbol_count;
  ++stats->soft_samples_total;
}

void FlexDecoder::record_fec(pocsag::Stats* stats, uint8_t outcome) {
  if (!stats) return;
  stats->fec_history[stats->fec_history_write] = outcome;
  stats->fec_history_write = (stats->fec_history_write + 1u) % pocsag::Stats::kFecHistoryCapacity;
  if (stats->fec_history_count < pocsag::Stats::kFecHistoryCapacity) ++stats->fec_history_count;
}

void FlexDecoder::on_sync1_symbol(float soft) {
  soft_hist_[soft_hist_pos_] = soft;
  soft_hist_pos_ = static_cast<uint8_t>((soft_hist_pos_ + 1u) & 63u);

  sync_dc_ += 0.04f * (soft - sync_dc_);
  const uint8_t bit = (soft >= sync_dc_) ? 1u : 0u;
  sync_shift_ = (sync_shift_ << 1) | bit;

  // Match 64-bit Sync1 core: ~A1(16b) | 0x5939(16b, ~A2) | 0x5555(16b, B) | A1(16b)
  for (const auto& mode : kSyncModes) {
    const uint64_t expected = (static_cast<uint64_t>(mode.code ^ 0xFFFFu) << 48) |
                              (0x59395555ULL << 16) |
                              static_cast<uint64_t>(mode.code);
    const int d_norm = popcount64(sync_shift_ ^ expected);
    const int d_inv = popcount64(sync_shift_ ^ (~expected));
    if (d_norm <= 3 || d_inv <= 3) {
      inverted_ = (d_inv < d_norm);
      baud_ = mode.baud;
      levels_ = mode.levels;
      num_phases_ = mode.phases;
      sps_ = mode.sps;

      float sum = 0.0f;
      for (float v : soft_hist_) sum += v;
      dc_center_ = sum * (1.0f / 64.0f);
      float env = 0.0f;
      for (float v : soft_hist_) env += std::fabs(v - dc_center_);
      outer_env_ = std::max(0.02f, env * (1.0f / 64.0f));

      state_ = State::skip_sync1_tail;
      sym_count_ = 0;
      word_accum_ = 0;
      return;
    }
  }
}

void FlexDecoder::push_phase_bit(uint8_t phase, uint8_t bit, uint8_t conf) {
  if (phase >= 4 || block_bit_ >= 256) return;
  const uint8_t w = static_cast<uint8_t>(block_bit_ & 7u);
  const uint8_t b = static_cast<uint8_t>(block_bit_ >> 3);
  if (bit) block_words_[phase][w] |= (1u << b);
  block_conf_[phase][w][b] = conf;
}

void FlexDecoder::finish_block(pocsag::Stats* stats) {
  for (uint8_t p = 0; p < num_phases_; ++p) {
    for (uint8_t w = 0; w < 8; ++w) {
      const uint16_t slot = static_cast<uint16_t>(block_idx_) * 8u + w;
      uint32_t data21 = 0;
      const int errs = correct_codeword_soft(block_words_[p][w], block_conf_[p][w], &data21);
      phases_[p][slot] = data21;
      phase_word_valid_[p][slot] = (errs >= 0);
      phase_word_errs_[p][slot] = static_cast<uint8_t>(errs >= 0 ? errs : 0);
      if (stats) {
        ++stats->codewords_total;
        if (errs == 0) {
          ++stats->codewords_valid;
          record_fec(stats, 0);
        } else if (errs > 0) {
          ++stats->codewords_corrected;
          stats->corrected_bit_count += static_cast<uint32_t>(errs);
          record_fec(stats, 1);
        } else {
          ++stats->codewords_uncorrectable;
          record_fec(stats, 2);
        }
      }
    }
  }
  std::memset(block_words_, 0, sizeof(block_words_));
  std::memset(block_conf_, 0, sizeof(block_conf_));
}

void FlexDecoder::decode_phase(uint8_t phase, pocsag::Stats* stats,
                               pocsag::MessageCallback callback, void* context) {
  if (!phase_word_valid_[phase][0]) return;
  const uint32_t biw = phases_[phase][0];
  if (!valid_4bit_checksum(biw)) return;

  const uint8_t addr_start = static_cast<uint8_t>(((biw >> 8) & 0x3u) + 1u);
  const uint8_t vec_start = static_cast<uint8_t>((biw >> 10) & 0x3Fu);

  // Parse BIW2/3/4 system words (SSID1, Date, Time) even on idle frames.
  if (stats) {
    for (uint8_t bw = 1; bw < addr_start && bw < 88; ++bw) {
      if (!phase_word_valid_[phase][bw]) continue;
      const uint32_t bword = phases_[phase][bw];
      const uint8_t btype = static_cast<uint8_t>((bword >> 4) & 0x7u);
      if (btype == 0) {
        stats->flex_has_ssid = true;
        stats->flex_lid = static_cast<uint16_t>((bword >> 7) & 0x1FFu);
        stats->flex_cov = static_cast<uint8_t>((bword >> 16) & 0x1Fu);
      } else if (btype == 1) {
        uint16_t year = static_cast<uint16_t>(((bword >> 7) & 0x1Fu) + 1994u);
        if (year < 2020u) year = static_cast<uint16_t>(year + 32u);
        const uint8_t day = static_cast<uint8_t>((bword >> 12) & 0x1Fu);
        const uint8_t mon = static_cast<uint8_t>((bword >> 17) & 0xFu);
        if (mon >= 1 && mon <= 12 && day >= 1 && day <= 31) {
          stats->flex_has_date = true;
          stats->flex_year = year;
          stats->flex_month = mon;
          stats->flex_day = day;
        }
      } else if (btype == 2) {
        const uint8_t hour = static_cast<uint8_t>((bword >> 7) & 0x1Fu);
        const uint8_t min = static_cast<uint8_t>((bword >> 12) & 0x3Fu);
        const uint8_t sec_idx = static_cast<uint8_t>((bword >> 18) & 0x7u);
        if (hour <= 23 && min <= 59 && sec_idx <= 7) {
          stats->flex_has_time = true;
          stats->flex_hour = hour;
          stats->flex_min = min;
          stats->flex_sec = static_cast<uint8_t>((sec_idx * 15u) / 2u);
        }
      }
    }
  }

  if (addr_start >= vec_start || vec_start >= 88) return;

  for (uint8_t i = addr_start; i < vec_start; ++i) {
    if (!phase_word_valid_[phase][i]) continue;
    const uint32_t aw = phases_[phase][i];
    if (aw == 0x000000u || aw == 0x1FFFFFu) continue;

    const uint8_t addr_slot = i;
    bool is_long = false;
    uint32_t capcode = 0;
    if ((aw >= 0x008001u && aw <= 0x1E0000u) || (aw >= 0x1F0001u && aw <= 0x1F7FFEu)) {
      capcode = aw - 0x008000u;
    } else if ((aw >= 0x000001u && aw <= 0x008000u) || (aw >= 0x1F7FFFu && aw <= 0x1FFFFEu)) {
      // Long address: always consume the second address word so aw2 is never
      // misparsed as a separate address on the next iteration.
      is_long = true;
      ++i;
      if (addr_slot + 1u >= vec_start || !phase_word_valid_[phase][addr_slot + 1u]) continue;
      const uint32_t aw2 = phases_[phase][addr_slot + 1u];
      uint64_t long_cc = 0;
      if (aw >= 0x000001u && aw <= 0x008000u && aw2 >= 0x1F7FFFu && aw2 <= 0x1FFFFEu) {
        long_cc = static_cast<uint64_t>(aw) +
                  (2097151ULL - static_cast<uint64_t>(aw2)) * 32768ULL + 2068480ULL;
      } else if (aw >= 0x000001u && aw <= 0x008000u && aw2 >= 0x1E0001u && aw2 <= 0x1F0000u) {
        long_cc = static_cast<uint64_t>(aw) +
                  (static_cast<uint64_t>(aw2) - 1933312ULL) * 32768ULL + 2068480ULL;
      } else if (aw >= 0x1F7FFFu && aw <= 0x1FFFFEu && aw2 >= 0x1E0001u && aw2 <= 0x1F0000u) {
        long_cc = static_cast<uint64_t>(aw - 2064383u) +
                  (static_cast<uint64_t>(aw2) - 1867776ULL) * 32768ULL + 2068479ULL;
      } else {
        continue;
      }
      if (long_cc > 4297068542ULL) continue;
      capcode = static_cast<uint32_t>(std::min<uint64_t>(long_cc, 0xFFFFFFFFULL));
    } else {
      continue;
    }

    const uint8_t vec_idx = static_cast<uint8_t>(vec_start + (addr_slot - addr_start));
    if (vec_idx >= 88 || !phase_word_valid_[phase][vec_idx]) continue;
    const uint32_t vw = phases_[phase][vec_idx];
    if (!valid_4bit_checksum(vw)) continue;

    const uint8_t vtype = static_cast<uint8_t>((vw >> 4) & 0x7u);
    const uint8_t mw_start = static_cast<uint8_t>((vw >> 7) & 0x7Fu);
    const uint8_t mw_len = static_cast<uint8_t>((vw >> 14) & 0x7Fu);

    pocsag::Message msg{};
    msg.capcode = capcode;
    msg.baud = baud_;
    msg.inverted = inverted_;
    msg.is_flex = true;

    if (vtype == 1) {
      // Short Instruction (ARIB STD-43A Section 3.9.3): temporary group enrollment.
      const uint8_t instr_type = static_cast<uint8_t>((vw >> 7) & 0x7u);
      const uint8_t target_frame = static_cast<uint8_t>((vw >> 10) & 0x7Fu);
      const uint8_t group_slot = static_cast<uint8_t>((vw >> 17) & 0xFu);
      if (instr_type == 0 && group_slot < kFlexGroupSlots) {
        GroupSlot& grp = groups_[group_slot];
        if (grp.count > 0 && (grp.target_frame != target_frame || grp.age_frames > 4)) {
          grp.count = 0;
        }
        bool exists = false;
        for (uint8_t m = 0; m < grp.count; ++m) {
          if (grp.members[m] == capcode) {
            exists = true;
            break;
          }
        }
        if (!exists && grp.count < kFlexGroupMaxMembers) {
          grp.members[grp.count++] = capcode;
        }
        grp.target_frame = target_frame;
        grp.age_frames = 0;
      }
      continue;
    }

    if (vtype == 2) {
      // Tone-only
      msg.type = pocsag::MessageType::tone_only;
      msg.vector_type = pager_app::VectorType::flex_tone;
      dispatch_message(msg, true, stats, callback, context);
      continue;
    }

    if (vtype == 0 || vtype == 5) {
      // Secure (vtype == 0) and Alphanumeric (vtype == 5, Section 3.10.1.3):
      // Short addr: header at mw_start, body at mw_start+1 .. + (mw_len-1).
      // Long addr: header at vec_idx+1 (Vy), body at mw_start .. + (mw_len-1).
      const bool is_secure = (vtype == 0);
      const pager_app::VectorType alpha_vec =
          is_secure ? pager_app::VectorType::flex_secure : pager_app::VectorType::flex_alpha;
      const uint8_t hdr_idx = is_long ? static_cast<uint8_t>(vec_idx + 1u) : mw_start;
      const uint8_t body_start = is_long ? mw_start : static_cast<uint8_t>(mw_start + 1u);
      const uint8_t body_len = (mw_len >= 1u) ? static_cast<uint8_t>(mw_len - 1u) : 0u;
      if (hdr_idx >= 88 || !phase_word_valid_[phase][hdr_idx] || body_len == 0 || body_start >= 88) {
        continue;
      }
      const uint8_t end = static_cast<uint8_t>(std::min<int>(88, body_start + body_len));
      char frag_text[pocsag::kMaxMessageChars]{};
      size_t frag_len = 0;
      uint16_t corr_bits = phase_word_errs_[phase][hdr_idx];
      uint16_t bad_words = 0;
      const uint32_t hdr = phases_[phase][hdr_idx];
      const uint8_t cont = static_cast<uint8_t>((hdr >> 10) & 0x1u);
      const uint8_t frag = static_cast<uint8_t>((hdr >> 11) & 0x3u);
      const uint8_t msg_n = static_cast<uint8_t>((hdr >> 13) & 0x3Fu);

      // Verify 10-bit fragment K checksum across header (K zeroed) + body words.
      uint32_t k_sum = 0;
      bool k_bch_ok = true;
      {
        const uint32_t dw = hdr & ~0x3FFu;
        k_sum += (dw & 0xFFu) + ((dw >> 8) & 0xFFu) + ((dw >> 16) & 0x1Fu);
      }
      for (uint8_t wi = body_start; wi < end; ++wi) {
        if (!phase_word_valid_[phase][wi]) {
          k_bch_ok = false;
          continue;
        }
        const uint32_t dw = phases_[phase][wi];
        k_sum += (dw & 0xFFu) + ((dw >> 8) & 0xFFu) + ((dw >> 16) & 0x1Fu);
      }
      if (k_bch_ok && (((~k_sum) & 0x3FFu) != (hdr & 0x3FFu))) {
        ++bad_words;
      }

      uint32_t sig_sum = 0;
      uint8_t rx_sig = 0;
      bool done = false;
      bool frag_trunc = false;
      for (uint8_t wi = body_start; wi < end; ++wi) {
        if (!phase_word_valid_[phase][wi]) {
          ++bad_words;
          if (!done && frag_len + 1 < pocsag::kMaxMessageChars) frag_text[frag_len++] = '?';
          continue;
        }
        corr_bits += phase_word_errs_[phase][wi];
        const uint32_t w = phases_[phase][wi];
        // On the initial fragment (frag == 3), bits 0..6 of first body word carry
        // the 7-bit message signature S; bits 7..20 carry the first two 7-bit chars.
        const bool is_sig_word = (wi == body_start && frag == 3u);
        if (is_sig_word) rx_sig = static_cast<uint8_t>(w & 0x7Fu);
        const int c_start = is_sig_word ? 1 : 0;
        for (int c = c_start; c < 3; ++c) {
          const uint8_t ch = static_cast<uint8_t>((w >> (c * 7)) & 0x7Fu);
          if (ch != 0x03u) sig_sum += ch;
          if (done) continue;
          if (ch == 0x03u || ch == 0x04u || ch == 0x00u) {
            done = true;
            continue;
          }
          if (ch >= 0x20u && ch <= 0x7Eu) {
            if (frag_len + 1 < pocsag::kMaxMessageChars) {
              frag_text[frag_len++] = static_cast<char>(ch);
            } else {
              frag_trunc = true;
            }
          } else if (ch == '\r' || ch == '\n' || ch == '\t') {
            if (frag_len == 0 || frag_text[frag_len - 1] != ' ') {
              if (frag_len + 1 < pocsag::kMaxMessageChars) {
                frag_text[frag_len++] = ' ';
              } else {
                frag_trunc = true;
              }
            }
          }
        }
      }
      frag_text[frag_len] = '\0';

      if (frag == 3u && cont == 0u) {
        // Complete single-fragment message.
        frag_len = trim_spaces_inplace(frag_text, frag_len);
        if (frag_len == 0 && bad_words > 0) continue;
        if (bad_words == 0 && (((~sig_sum) & 0x7Fu) != rx_sig)) ++bad_words;
        // Only a clean replacement evicts a stale partial slot for (capcode, msg_n).
        for (auto& s : frag_slots_) {
          if (bad_words == 0 && s.active && !s.is_hex && s.capcode == capcode && s.msg_n == msg_n) {
            s.active = false;
          }
        }
        std::memcpy(msg.text, frag_text, frag_len + 1);
        msg.text_length = static_cast<uint16_t>(frag_len);
        msg.type = pocsag::MessageType::alpha;
        msg.vector_type = alpha_vec;
        msg.truncated = frag_trunc;
        msg.incomplete = false;
        msg.corrected_bits = corr_bits;
        msg.uncorrectable_words = bad_words;
        dispatch_message(msg, true, stats, callback, context);
      } else if (frag == 3u && cont == 1u) {
        // Initial fragment of a multi-part message: buffer for continuation.
        FragSlot* target = nullptr;
        for (auto& s : frag_slots_) {
          if (s.active && !s.is_hex && s.capcode == capcode && s.msg_n == msg_n) {
            target = &s;
            break;
          }
        }
        if (target && frag_len == target->frag3_len &&
            std::memcmp(target->text, frag_text, frag_len) == 0) {
          ++target->dup_count;
          target->age_frames = 0;
          continue;
        }
        if (!target) {
          for (auto& s : frag_slots_) {
            if (!s.active) {
              target = &s;
              break;
            }
          }
        }
        if (!target) {
          target = &frag_slots_[0];
          for (auto& s : frag_slots_) {
            if (s.age_frames > target->age_frames) target = &s;
          }
          if (target->active) emit_frag_slot(*target, true, stats, callback, context);
        }
        new (target) FragSlot();
        target->active = true;
        target->is_hex = false;
        target->is_secure = is_secure;
        target->last_frag = 3u;
        target->frag3_len = static_cast<uint16_t>(frag_len);
        target->last_frag_off = 0;
        target->last_frag_len = static_cast<uint16_t>(frag_len);
        target->capcode = capcode;
        target->msg_n = msg_n;
        target->expected_f = 0;
        target->age_frames = 0;
        target->rx_sig = rx_sig;
        target->sig_sum = sig_sum;
        target->baud = baud_;
        target->inverted = inverted_;
        target->corr_bits = corr_bits;
        target->bad_words = bad_words;
        target->truncated = frag_trunc;
        std::memcpy(target->text, frag_text, frag_len + 1);
        target->text_len = static_cast<uint16_t>(frag_len);
      } else {
        // Continuation fragment (frag == 0, 1, or 2).
        FragSlot* target = nullptr;
        for (auto& s : frag_slots_) {
          if (s.active && !s.is_hex && s.capcode == capcode && s.msg_n == msg_n) {
            target = &s;
            break;
          }
        }
        if (target) {
          if ((frag == target->last_frag && frag_len == target->last_frag_len &&
               target->last_frag_off + frag_len <= target->text_len &&
               std::memcmp(target->text + target->last_frag_off, frag_text, frag_len) == 0) ||
              (target->has_ooo && frag == target->ooo_frag && frag_len == target->ooo_len &&
               std::memcmp(target->ooo_text, frag_text, frag_len) == 0)) {
            ++target->dup_count;
            target->age_frames = 0;
            continue;
          }
          auto append_str = [&](const char* str, size_t n) {
            for (size_t k = 0; k < n; ++k) {
              if (static_cast<size_t>(target->text_len) + 1u < kFragTextCap) {
                target->text[target->text_len++] = str[k];
              } else {
                target->truncated = true;
              }
            }
            target->text[target->text_len] = '\0';
          };
          auto apply_frag = [&](uint8_t f, const char* txt, size_t flen, uint32_t f_sig,
                                uint16_t f_corr, uint16_t f_bad, bool f_trunc) {
            const uint16_t prev_len = target->text_len;
            append_str(txt, flen);
            target->sig_sum += f_sig;
            target->corr_bits = static_cast<uint16_t>(target->corr_bits + f_corr);
            target->bad_words = static_cast<uint16_t>(target->bad_words + f_bad);
            target->truncated = target->truncated || f_trunc;
            target->age_frames = 0;
            target->last_frag = f;
            target->last_frag_off = prev_len;
            target->last_frag_len = static_cast<uint16_t>(target->text_len - prev_len);
            target->expected_f = static_cast<uint8_t>((f + 1u) % 3u);
          };

          bool finalize = false;
          if (frag == target->expected_f) {
            apply_frag(frag, frag_text, frag_len, sig_sum, corr_bits, bad_words, frag_trunc);
            finalize = (cont == 0u);
            if (!finalize && target->has_ooo && target->ooo_frag == target->expected_f) {
              apply_frag(target->ooo_frag, target->ooo_text, target->ooo_len,
                         target->ooo_sig_sum, target->ooo_corr_bits, target->ooo_bad_words,
                         target->ooo_trunc);
              finalize = (target->ooo_cont == 0u);
              target->has_ooo = false;
            }
          } else if (!target->has_ooo &&
                     frag == static_cast<uint8_t>((target->expected_f + 1u) % 3u)) {
            target->has_ooo = true;
            target->ooo_frag = frag;
            target->ooo_cont = cont;
            target->ooo_len = static_cast<uint16_t>(std::min<size_t>(frag_len, kFragTextCap - 1u));
            std::memcpy(target->ooo_text, frag_text, target->ooo_len);
            target->ooo_text[target->ooo_len] = '\0';
            target->ooo_sig_sum = sig_sum;
            target->ooo_corr_bits = corr_bits;
            target->ooo_bad_words = bad_words;
            target->ooo_trunc = frag_trunc || (frag_len >= kFragTextCap);
            target->age_frames = 0;
          } else {
            // Unrecoverable gap: never splice " ... " into payload text.
            target->frag_gap = true;
            if (target->has_ooo) {
              apply_frag(target->ooo_frag, target->ooo_text, target->ooo_len,
                         target->ooo_sig_sum, target->ooo_corr_bits, target->ooo_bad_words,
                         target->ooo_trunc);
              target->has_ooo = false;
            }
            apply_frag(frag, frag_text, frag_len, sig_sum, corr_bits, bad_words, frag_trunc);
            finalize = (cont == 0u);
          }

          if (finalize) {
            if (target->bad_words == 0 && !target->frag_gap &&
                (((~target->sig_sum) & 0x7Fu) != target->rx_sig)) {
              ++target->bad_words;
            }
            emit_frag_slot(*target, false, stats, callback, context);
          }
        } else {
          // Orphan continuation (missed initial fragment).
          frag_len = trim_spaces_inplace(frag_text, frag_len);
          if (frag_len == 0) continue;
          std::memcpy(msg.text, frag_text, frag_len + 1);
          msg.text_length = static_cast<uint16_t>(frag_len);
          msg.type = pocsag::MessageType::alpha;
          msg.vector_type = alpha_vec;
          msg.truncated = frag_trunc;
          msg.incomplete = true;
          msg.frag_gap = true;
          msg.corrected_bits = corr_bits;
          msg.uncorrectable_words = bad_words;
          dispatch_message(msg, true, stats, callback, context);
        }
      }
    } else if (vtype == 3 || vtype == 4 || vtype == 7) {
      // Numeric (Section 3.9.5 / 3.10.1.1): 3-bit length field in bits 14..16 (1..8 codewords).
      const uint8_t num_len = static_cast<uint8_t>(((vw >> 14) & 0x7u) + 1u);
      const uint8_t body0_idx = is_long ? static_cast<uint8_t>(vec_idx + 1u) : mw_start;
      const uint8_t rem_start = is_long ? mw_start : static_cast<uint8_t>(mw_start + 1u);
      const uint8_t rem_count = static_cast<uint8_t>(num_len - 1u);
      if (body0_idx >= 88) continue;
      if (rem_count > 0 && static_cast<int>(rem_start) + rem_count > 88) continue;

      size_t out_len = 0;
      uint16_t corr_bits = 0;
      uint16_t bad_words = 0;

      // Verify 6-bit numeric K checksum: K5K4 in body0 bits 0..1, K3..K0 in vw bits 17..20.
      uint32_t k_sum = 0;
      bool k_bch_ok = phase_word_valid_[phase][body0_idx];
      if (k_bch_ok) {
        const uint32_t dw = phases_[phase][body0_idx] & ~0x3u;
        k_sum += (dw & 0xFFu) + ((dw >> 8) & 0xFFu) + ((dw >> 16) & 0x1Fu);
      }
      for (uint8_t r = 0; r < rem_count; ++r) {
        const uint8_t wi = static_cast<uint8_t>(rem_start + r);
        if (!phase_word_valid_[phase][wi]) {
          k_bch_ok = false;
          continue;
        }
        const uint32_t dw = phases_[phase][wi];
        k_sum += (dw & 0xFFu) + ((dw >> 8) & 0xFFu) + ((dw >> 16) & 0x1Fu);
      }
      if (k_bch_ok) {
        k_sum &= 0xFFu;
        const uint32_t expected_k = (~((k_sum & 0x3Fu) + (k_sum >> 6))) & 0x3Fu;
        const uint32_t rx_k =
            ((phases_[phase][body0_idx] & 0x3u) << 4) | ((vw >> 17) & 0xFu);
        if (rx_k != expected_k) ++bad_words;
      }

      uint8_t digit = 0;
      int bit_countdown = (vtype == 7) ? (4 + 10) : (4 + 2);
      for (uint8_t step = 0; step < num_len; ++step) {
        const uint8_t wi = (step == 0) ? body0_idx : static_cast<uint8_t>(rem_start + step - 1u);
        const bool w_ok = phase_word_valid_[phase][wi];
        if (w_ok) {
          corr_bits += phase_word_errs_[phase][wi];
        } else {
          ++bad_words;
        }
        uint32_t w = w_ok ? phases_[phase][wi] : 0u;
        for (int k = 0; k < 21; ++k) {
          digit = static_cast<uint8_t>((digit >> 1) & 0x0Fu);
          if (w & 1u) digit ^= 0x08u;
          w >>= 1;
          if (--bit_countdown == 0) {
            const char ch = w_ok ? kFlexNumericChars[digit] : '?';
            if (!(ch == ' ' && out_len == 0)) {
              if (out_len + 1 < pocsag::kMaxMessageChars) msg.text[out_len++] = ch;
            }
            bit_countdown = 4;
          }
        }
      }
      while (out_len > 0 && msg.text[out_len - 1] == ' ') --out_len;
      msg.text[out_len] = '\0';
      msg.text_length = static_cast<uint16_t>(out_len);
      msg.type = pocsag::MessageType::numeric;
      msg.vector_type = (vtype == 4)
                            ? pager_app::VectorType::flex_special_numeric
                            : ((vtype == 7) ? pager_app::VectorType::flex_numbered_numeric
                                            : pager_app::VectorType::flex_numeric);
      msg.corrected_bits = corr_bits;
      msg.uncorrectable_words = bad_words;
      dispatch_message(msg, true, stats, callback, context);
    } else if (vtype == 6) {
      // HEX / Binary (ARIB STD-43A Section 3.10.1.2).
      const uint8_t hdr_idx = is_long ? static_cast<uint8_t>(vec_idx + 1u) : mw_start;
      const uint8_t body_start = is_long ? mw_start : static_cast<uint8_t>(mw_start + 1u);
      const uint8_t body_len = (mw_len >= 1u) ? static_cast<uint8_t>(mw_len - 1u) : 0u;
      if (hdr_idx >= 88 || !phase_word_valid_[phase][hdr_idx] || body_len == 0 || body_start >= 88) {
        continue;
      }
      const uint8_t end = static_cast<uint8_t>(std::min<int>(88, body_start + body_len));
      const uint32_t hdr = phases_[phase][hdr_idx];
      const uint8_t cont = static_cast<uint8_t>((hdr >> 12) & 0x1u);
      const uint8_t frag = static_cast<uint8_t>((hdr >> 13) & 0x3u);
      const uint8_t msg_n = static_cast<uint8_t>((hdr >> 15) & 0x3Fu);
      msg.flex_binary_header.first = hdr;
      msg.flex_binary_header.last = hdr;
      uint16_t corr_bits = phase_word_errs_[phase][hdr_idx];
      uint16_t bad_words = 0;

      // Verify 12-bit K checksum across header (K bits 0..11 zeroed) + all body words.
      uint32_t k_sum = 0;
      bool k_bch_ok = (body_start + body_len <= 88);
      {
        const uint32_t dw = hdr & ~0xFFFu;
        k_sum += (dw & 0xFFu) + ((dw >> 8) & 0xFFu) + ((dw >> 16) & 0x1Fu);
      }
      for (uint8_t wi = body_start; wi < end; ++wi) {
        if (!phase_word_valid_[phase][wi]) {
          k_bch_ok = false;
          continue;
        }
        const uint32_t dw = phases_[phase][wi];
        k_sum += (dw & 0xFFu) + ((dw >> 8) & 0xFFu) + ((dw >> 16) & 0x1Fu);
      }
      if (k_bch_ok) {
        const bool valid = ((~k_sum) & 0xFFFu) == (hdr & 0xFFFu);
        msg.flex_binary_header.fragment_checksum = valid ? Integrity::passed : Integrity::failed;
        if (!valid) ++bad_words;
      } else if (body_start + body_len > 88) {
        ++bad_words;
      }

      uint8_t rx_sig = 0;
      uint8_t blocking = 0;
      bool has_sig = false;
      uint8_t data_start = body_start;
      if (frag == 3u) {
        if (phase_word_valid_[phase][body_start]) {
          const uint32_t hdr2 = phases_[phase][body_start];
          msg.flex_binary_header.second = hdr2;
          const uint8_t raw_b = static_cast<uint8_t>((hdr2 >> 4) & 0xFu);
          blocking = (raw_b == 0u) ? 16u : raw_b;
          rx_sig = static_cast<uint8_t>((hdr2 >> 13) & 0xFFu);
          has_sig = true;
          corr_bits += phase_word_errs_[phase][body_start];
        } else {
          ++bad_words;
        }
        ++data_start;
      } else {
        for (const auto& s : frag_slots_) {
          if (s.active && s.is_hex && s.capcode == capcode && s.msg_n == msg_n && s.has_sig) {
            blocking = s.hex_blocking;
            break;
          }
        }
      }
      if (frag == 3u && cont == 0u ? (data_start > end) : (data_start >= end)) continue;

      uint8_t frag_data[kFragTextCap / 2]{};
      uint8_t frag_lost[kFragTextCap / 2]{};
      size_t raw_bits = 0;
      bool frag_trunc = false;
      for (uint8_t wi = data_start; wi < end; ++wi) {
        const bool w_ok = phase_word_valid_[phase][wi];
        if (w_ok) {
          corr_bits += phase_word_errs_[phase][wi];
        } else {
          ++bad_words;
        }
        const uint32_t dw = w_ok ? phases_[phase][wi] : 0u;
        for (int b = 0; b < 21; ++b) {
          if (raw_bits < kMaxBinBits) {
            if (!w_ok) bit_set(frag_lost, raw_bits, true);
            else if ((dw >> b) & 1u) bit_set(frag_data, raw_bits, true);
            ++raw_bits;
          } else {
            frag_trunc = true;
          }
        }
      }

      bool fill_invalid = false;
      const size_t frag_bits = terminate_flex_binary_bits(
          frag_data, frag_lost, raw_bits, blocking, cont == 0u, &fill_invalid);
      if (fill_invalid) ++bad_words;

      if (frag == 3u && cont == 0u) {
        if (bad_words == 0 && has_sig && !frag_trunc) {
          const bool valid = flex_binary_signature(frag_data, frag_bits) == rx_sig;
          msg.flex_binary_header.message_signature = valid ? Integrity::passed : Integrity::failed;
          if (!valid) ++bad_words;
        }
        // Only a clean replacement evicts an open assembly.
        for (auto& s : frag_slots_) {
          if (bad_words == 0 && s.active && s.is_hex && s.capcode == capcode && s.msg_n == msg_n) {
            s.active = false;
          }
        }
        size_t hi = 0;
        bool hex_trunc = false;
        serialize_canonical_hex(frag_data, frag_lost, frag_bits,
                                msg.text, sizeof(msg.text), &hi, &hex_trunc);
        msg.text_length = static_cast<uint16_t>(hi);
        msg.payload_bit_len = static_cast<uint16_t>(frag_bits);
        msg.binary_blocking = blocking;
        msg.type = pocsag::MessageType::raw;
        msg.vector_type = pager_app::VectorType::flex_binary;
        msg.truncated = frag_trunc || hex_trunc;
        msg.incomplete = false;
        msg.corrected_bits = corr_bits;
        msg.uncorrectable_words = bad_words;
        dispatch_message(msg, true, stats, callback, context);
      } else if (frag == 3u && cont == 1u) {
        FragSlot* target = nullptr;
        for (auto& s : frag_slots_) {
          if (s.active && s.is_hex && s.capcode == capcode && s.msg_n == msg_n) {
            target = &s;
            break;
          }
        }
        // A copy that fails K never replaces a clean initial fragment.
        if (target && target->first_frag_checksum == Integrity::passed &&
            (msg.flex_binary_header.fragment_checksum != Integrity::passed ||
             (target->header.first == hdr &&
              target->header.second == msg.flex_binary_header.second &&
              frag_bits == target->frag3_bits &&
              bits_equal(target->bin.data, target->bin.lost, 0, frag_data, frag_lost, 0, frag_bits)))) {
          ++target->dup_count;
          target->age_frames = 0;
          continue;
        }
        if (!target) {
          for (auto& s : frag_slots_) {
            if (!s.active) { target = &s; break; }
          }
        }
        if (!target) {
          target = &frag_slots_[0];
          for (auto& s : frag_slots_) {
            if (s.age_frames > target->age_frames) target = &s;
          }
          if (target->active) emit_frag_slot(*target, true, stats, callback, context);
        }
        if (target->active) emit_frag_slot(*target, true, stats, callback, context);
        new (target) FragSlot();
        target->header = msg.flex_binary_header;
        target->first_frag_checksum = msg.flex_binary_header.fragment_checksum;
        target->active = true;
        target->is_hex = true;
        target->has_sig = has_sig;
        target->hex_blocking = blocking;
        target->rx_sig = rx_sig;
        target->last_frag = 3u;
        target->frag3_bits = static_cast<uint16_t>(frag_bits);
        target->last_frag_bit_off = 0;
        target->last_frag_bits = static_cast<uint16_t>(frag_bits);
        target->capcode = capcode;
        target->msg_n = msg_n;
        target->expected_f = 0;
        target->age_frames = 0;
        target->baud = baud_;
        target->inverted = inverted_;
        target->corr_bits = corr_bits;
        target->bad_words = bad_words;
        target->truncated = frag_trunc;
        for (size_t i = 0; i < frag_bits; ++i) {
          if (bit_get(frag_lost, i)) bit_set(target->bin.lost, i, true);
          else if (bit_get(frag_data, i)) bit_set(target->bin.data, i, true);
        }
        target->bin_bits = static_cast<uint16_t>(frag_bits);
      } else {
        FragSlot* target = nullptr;
        for (auto& s : frag_slots_) {
          if (s.active && s.is_hex && s.capcode == capcode && s.msg_n == msg_n) {
            target = &s;
            break;
          }
        }
        if (target) {
          // A retransmission that fails K is dropped, whatever its payload says.
          const bool k_ok = msg.flex_binary_header.fragment_checksum == Integrity::passed;
          if ((!k_ok && (frag == target->last_frag || (target->has_ooo && frag == target->ooo_frag))) ||
              // K (bits 0..11) is left out: a clean copy of a fragment first received with a bad K is the same fragment.
              (((hdr ^ target->header.last) & ~0xFFFu) == 0u && frag == target->last_frag &&
               frag_bits == target->last_frag_bits &&
               target->last_frag_bit_off + frag_bits <= target->bin_bits &&
               bits_equal(target->bin.data, target->bin.lost, target->last_frag_bit_off,
                          frag_data, frag_lost, 0, frag_bits))) {
            ++target->dup_count;
            target->age_frames = 0;
            continue;
          }
          if (target->has_ooo && frag == target->ooo_frag) {
            if (hdr == target->ooo_header &&
                frag_bits == target->ooo_bits &&
                bits_equal(target->ooo_bin.data, target->ooo_bin.lost, 0,
                           frag_data, frag_lost, 0, frag_bits) &&
                target->ooo_checksum == Integrity::passed) {
              ++target->dup_count;
              target->age_frames = 0;
              continue;
            }
            if (target->ooo_checksum != Integrity::passed && k_ok) {
              ++target->dup_count;
              target->ooo_header = hdr;
              target->ooo_cont = cont;
              target->ooo_bits = static_cast<uint16_t>(frag_bits);
              target->ooo_checksum = msg.flex_binary_header.fragment_checksum;
              std::memset(target->ooo_bin.data, 0, sizeof(target->ooo_bin.data));
              std::memset(target->ooo_bin.lost, 0, sizeof(target->ooo_bin.lost));
              for (size_t i = 0; i < frag_bits; ++i) {
                if (bit_get(frag_lost, i)) bit_set(target->ooo_bin.lost, i, true);
                else if (bit_get(frag_data, i)) bit_set(target->ooo_bin.data, i, true);
              }
              target->ooo_corr_bits = corr_bits;
              target->ooo_bad_words = bad_words;
              target->ooo_trunc = frag_trunc;
              target->age_frames = 0;
              continue;
            }
          }
          auto append_bits = [&](const uint8_t* src_d, const uint8_t* src_l, size_t n) {
            for (size_t k = 0; k < n; ++k) {
              if (target->bin_bits < kMaxBinBits) {
                const size_t dst_i = target->bin_bits++;
                bit_set(target->bin.lost, dst_i, bit_get(src_l, k));
                bit_set(target->bin.data, dst_i, bit_get(src_d, k));
              } else {
                target->truncated = true;
              }
            }
          };
          auto apply_bin_frag = [&](uint8_t f, const uint8_t* src_d, const uint8_t* src_l, size_t n,
                                    uint16_t f_corr, uint16_t f_bad, bool f_trunc, uint32_t f_header,
                                    Integrity f_chk) {
            target->header.last = f_header;
            target->header.fragment_checksum = combine_integrity(target->header.fragment_checksum, f_chk);
            const uint16_t prev_bits = target->bin_bits;
            append_bits(src_d, src_l, n);
            target->corr_bits = static_cast<uint16_t>(target->corr_bits + f_corr);
            target->bad_words = static_cast<uint16_t>(target->bad_words + f_bad);
            target->truncated = target->truncated || f_trunc;
            target->age_frames = 0;
            target->last_frag = f;
            target->last_frag_bit_off = prev_bits;
            target->last_frag_bits = static_cast<uint16_t>(target->bin_bits - prev_bits);
            target->expected_f = static_cast<uint8_t>((f + 1u) % 3u);
          };

          bool finalize = false;
          if (frag == target->expected_f) {
            apply_bin_frag(frag, frag_data, frag_lost, frag_bits, corr_bits, bad_words, frag_trunc, hdr,
                           msg.flex_binary_header.fragment_checksum);
            if (cont == 0u) {
              finalize = true;
            } else if (target->has_ooo && target->ooo_frag == target->expected_f) {
              apply_bin_frag(target->ooo_frag, target->ooo_bin.data, target->ooo_bin.lost,
                             target->ooo_bits, target->ooo_corr_bits, target->ooo_bad_words,
                             target->ooo_trunc, target->ooo_header, target->ooo_checksum);
              target->has_ooo = false;
              if (target->ooo_cont == 0u) finalize = true;
            }
          } else if (!target->has_ooo && frag == static_cast<uint8_t>((target->expected_f + 1u) % 3u)) {
            target->has_ooo = true;
            target->ooo_header = hdr;
            target->ooo_frag = frag;
            target->ooo_cont = cont;
            target->ooo_bits = static_cast<uint16_t>(frag_bits);
            target->ooo_checksum = msg.flex_binary_header.fragment_checksum;
            std::memset(target->ooo_bin.data, 0, sizeof(target->ooo_bin.data));
            std::memset(target->ooo_bin.lost, 0, sizeof(target->ooo_bin.lost));
            for (size_t i = 0; i < frag_bits; ++i) {
              if (bit_get(frag_lost, i)) bit_set(target->ooo_bin.lost, i, true);
              else if (bit_get(frag_data, i)) bit_set(target->ooo_bin.data, i, true);
            }
            target->ooo_corr_bits = corr_bits;
            target->ooo_bad_words = bad_words;
            target->ooo_trunc = frag_trunc;
            target->age_frames = 0;
          } else {
            target->frag_gap = true;
            apply_bin_frag(frag, frag_data, frag_lost, frag_bits, corr_bits, bad_words, frag_trunc, hdr,
                           msg.flex_binary_header.fragment_checksum);
            if (cont == 0u) finalize = true;
          }
          if (finalize) emit_frag_slot(*target, false, stats, callback, context);
        } else {
          size_t hi = 0;
          bool hex_trunc = false;
          serialize_canonical_hex(frag_data, frag_lost, frag_bits,
                                  msg.text, sizeof(msg.text), &hi, &hex_trunc);
          msg.text_length = static_cast<uint16_t>(hi);
          msg.payload_bit_len = static_cast<uint16_t>(frag_bits);
          msg.binary_blocking = blocking;
          msg.type = pocsag::MessageType::raw;
          msg.vector_type = pager_app::VectorType::flex_binary;
          msg.truncated = frag_trunc || hex_trunc;
          msg.incomplete = true;
          msg.frag_gap = true;
          msg.corrected_bits = corr_bits;
          msg.uncorrectable_words = bad_words;
          dispatch_message(msg, true, stats, callback, context);
        }
      }
    }
  }
}

// FLEX G1.9 PCD5013 section 8.7.8.4: H=1 precedes H=0 data with
// the same message number. Require independently valid, complete messages.
// Ambiguous duplicate headers poison that key until consumed or expired.
void FlexDecoder::associate_binary(pocsag::Message& msg) {
  auto& h = msg.flex_binary_header;
  if (!h.has_first() || msg.vector_type != pager_app::VectorType::flex_binary) return;
  // Group messages may fan out to different recipients on different frames.
  if (msg.capcode >= kFlexGroupCapcodeMin && msg.capcode <= kFlexGroupCapcodeMax) return;
  HeaderLink* match = nullptr;
  HeaderLink* free = nullptr;
  for (auto& link : header_links_) {
    if (link.remaining && link.address == msg.capcode && link.number == h.number()) match = &link;
    if (!link.remaining && !free) free = &link;
  }
  const bool valid = h.has_second() && !msg.incomplete && !msg.frag_gap && !msg.truncated &&
      msg.uncorrectable_words == 0 && h.fragment_checksum == Integrity::passed &&
      h.message_signature == Integrity::passed;
  if (!valid) {
    if (match) match->token = 0;
    return;
  }
  if (h.header_message()) {
    if (match) {
      match->token = 0;
      return;
    }
    if (!free) return;  // bounded capacity: do not evict a possible partner.
    if (++next_link_ == 0) ++next_link_;
    *free = HeaderLink{msg.capcode, next_link_, h.number(), kFragTimeoutFrames};
    h.association = next_link_;
  } else if (match) {
    if (h.blocking() == 1) h.association = match->token;
    *match = HeaderLink{};
  }
}

uint16_t FlexDecoder::age_header_links() {
  // FIW cycle 0..14 and frame 0..127: expire even across missed frames.
  // Repeated FIW values age at least one frame; invalid cycles clear state.
  if (cycle_ >= 15u) {
    for (auto& link : header_links_) link = HeaderLink{};
    last_link_frame_ = 0xFFFFu;
    return kFragTimeoutFrames;
  }
  const uint16_t now = static_cast<uint16_t>(cycle_ * 128u + frame_);
  const uint16_t delta = (last_link_frame_ == 0xFFFFu)
                             ? 1u
                             : static_cast<uint16_t>((now + 1920u - last_link_frame_) % 1920u);
  const uint16_t elapsed = delta ? delta : 1u;
  for (auto& link : header_links_) {
    if (elapsed >= link.remaining) link = HeaderLink{};
    else link.remaining = static_cast<uint8_t>(link.remaining - elapsed);
  }
  last_link_frame_ = now;
  return elapsed;
}

void FlexDecoder::dispatch_message(const pocsag::Message& msg_in, bool clear_group, pocsag::Stats* stats,
                                   pocsag::MessageCallback callback, void* context) {
  pocsag::Message msg = msg_in;
  associate_binary(msg);
  msg.app = pager_app::classify_and_decode(
      msg.vector_type, msg.text, msg.text_length, msg.incomplete, msg.frag_gap,
      msg.truncated, nullptr, 0, msg.payload_bit_len);
  if (msg.vector_type == pager_app::VectorType::flex_binary && msg.uncorrectable_words) {
    msg.app.error = pager_app::DecodeError::malformed_payload;
    msg.app.format = pager_app::PayloadFormat::malformed;
  }
  msg.encrypted = (msg.app.security == pager_app::SecurityClass::secure_vector ||
                   msg.app.security == pager_app::SecurityClass::encrypted_documented);
  msg.decrypted = false;

  auto bump_stats = [&](const pocsag::Message& m) {
    if (!stats) return;
    ++stats->messages_decoded;
    if (m.type == pocsag::MessageType::alpha) ++stats->messages_alpha;
    else if (m.type == pocsag::MessageType::numeric) ++stats->messages_numeric;
    else if (m.type == pocsag::MessageType::tone_only) ++stats->messages_tone_only;
  };
  if (msg.capcode >= kFlexGroupCapcodeMin && msg.capcode <= kFlexGroupCapcodeMax) {
    const size_t gslot = static_cast<size_t>(msg.capcode - kFlexGroupCapcodeMin);
    GroupSlot& grp = groups_[gslot];
    if (grp.count > 0) {
      for (uint8_t m = 0; m < grp.count; ++m) {
        pocsag::Message copy = msg;
        copy.capcode = grp.members[m];
        bump_stats(copy);
        if (callback) callback(copy, context);
      }
      if (clear_group) grp.count = 0;
      return;
    }
  }
  bump_stats(msg);
  if (callback) callback(msg, context);
}

void FlexDecoder::emit_frag_slot(FragSlot& slot, bool incomplete, pocsag::Stats* stats,
                                 pocsag::MessageCallback callback, void* context) {
  static_assert(kFragTextCap == pocsag::kMaxMessageChars, "frag buffer size mismatch");
  if (!slot.active) return;
  if (slot.has_ooo) {
    slot.frag_gap = true;
    if (slot.is_hex) {
      slot.header.last = slot.ooo_header;
      slot.header.fragment_checksum = combine_integrity(slot.header.fragment_checksum, slot.ooo_checksum);
      for (uint16_t k = 0; k < slot.ooo_bits; ++k) {
        if (slot.bin_bits < kMaxBinBits) {
          const size_t dst_i = slot.bin_bits++;
          bit_set(slot.bin.lost, dst_i, bit_get(slot.ooo_bin.lost, k));
          bit_set(slot.bin.data, dst_i, bit_get(slot.ooo_bin.data, k));
        } else {
          slot.truncated = true;
        }
      }
    } else {
      for (uint16_t k = 0; k < slot.ooo_len; ++k) {
        if (static_cast<size_t>(slot.text_len) + 1u < kFragTextCap) {
          slot.text[slot.text_len++] = slot.ooo_text[k];
        } else {
          slot.truncated = true;
        }
      }
      slot.text[slot.text_len] = '\0';
    }
    slot.corr_bits = static_cast<uint16_t>(slot.corr_bits + slot.ooo_corr_bits);
    slot.bad_words = static_cast<uint16_t>(slot.bad_words + slot.ooo_bad_words);
    slot.truncated = slot.truncated || slot.ooo_trunc;
    slot.has_ooo = false;
  }
  const bool is_hex = slot.is_hex;
  const bool is_secure = slot.is_secure;
  const bool frag_gap = slot.frag_gap || incomplete;
  const uint8_t dup_count = slot.dup_count;
  slot.active = false;
  pocsag::Message msg{};
  msg.capcode = slot.capcode;
  msg.baud = slot.baud;
  msg.inverted = slot.inverted;
  msg.is_flex = true;
  msg.type = is_hex ? pocsag::MessageType::raw : pocsag::MessageType::alpha;
  msg.vector_type = is_hex ? pager_app::VectorType::flex_binary
                           : (is_secure ? pager_app::VectorType::flex_secure
                                        : pager_app::VectorType::flex_alpha);
  msg.truncated = slot.truncated;
  msg.incomplete = incomplete;
  msg.frag_gap = frag_gap;
  msg.duplicate_frags = dup_count;
  msg.corrected_bits = slot.corr_bits;
  if (is_hex) {
    if (!incomplete && !frag_gap && slot.bad_words == 0 && slot.has_sig && !slot.truncated) {
      const bool valid = flex_binary_signature(slot.bin.data, slot.bin_bits) == slot.rx_sig;
      slot.header.message_signature = valid ? Integrity::passed : Integrity::failed;
      if (!valid) ++slot.bad_words;
    }
    size_t len = 0;
    bool hex_trunc = false;
    serialize_canonical_hex(slot.bin.data, slot.bin.lost, slot.bin_bits,
                            msg.text, sizeof(msg.text), &len, &hex_trunc);
    if (len == 0 && slot.bad_words > 0) return;
    msg.text_length = static_cast<uint16_t>(len);
    msg.payload_bit_len = slot.bin_bits;
    msg.binary_blocking = slot.hex_blocking;
    msg.flex_binary_header = slot.header;
    msg.truncated = slot.truncated || hex_trunc;
    msg.uncorrectable_words = slot.bad_words;
  } else {
    const size_t len = trim_spaces_inplace(slot.text, slot.text_len);
    if (len == 0 && slot.bad_words > 0) return;
    msg.uncorrectable_words = slot.bad_words;
    std::memcpy(msg.text, slot.text, len + 1);
    msg.text_length = static_cast<uint16_t>(len);
  }
  dispatch_message(msg, true, stats, callback, context);
}

void FlexDecoder::decode_frame(pocsag::Stats* stats, pocsag::MessageCallback callback, void* context) {
  (void)age_header_links();
  for (uint8_t p = 0; p < num_phases_; ++p) {
    decode_phase(p, stats, callback, context);
  }
  for (auto& slot : frag_slots_) {
    if (!slot.active) continue;
    if (++slot.age_frames >= kFragTimeoutFrames) {
      emit_frag_slot(slot, true, stats, callback, context);
    }
  }
  for (auto& grp : groups_) {
    if (grp.count > 0 && ++grp.age_frames >= 128) grp.count = 0;
  }
  refresh_active_frag_flag();
}

void FlexDecoder::on_payload_symbol(float soft, pocsag::Stats* stats,
                                    pocsag::MessageCallback callback, void* context) {
  // Note: step_timing() already subtracted dc_center_ for all payload states.
  const float pol = inverted_ ? -1.0f : 1.0f;
  const float centered = soft * pol;
  const float norm = centered / std::max(0.02f, outer_env_);

  if (state_ == State::skip_sync1_tail) {
    // 16 bits of A2 (0xA6C6) at 1600 bps before FIW.
    if (++sym_count_ >= 16) {
      state_ = State::read_fiw;
      sym_count_ = 0;
      word_accum_ = 0;
    }
    return;
  }

  if (state_ == State::read_fiw) {
    const uint8_t bit = (centered >= 0.0f) ? 1u : 0u;
    if (bit) word_accum_ |= (1u << sym_count_);
    if (++sym_count_ >= 32) {
      uint32_t fiw21 = 0;
      const int errs = correct_codeword(word_accum_, &fiw21);
      if (errs < 0 || !valid_4bit_checksum(fiw21)) {
        if (stats) ++stats->sync_losses;
        enter_search();
        return;
      }
      has_fiw_ = true;
      cycle_ = static_cast<uint8_t>((fiw21 >> 4) & 0xFu);
      frame_ = static_cast<uint8_t>((fiw21 >> 8) & 0x7Fu);
      if (stats) {
        stats->lock = pocsag::LockState::locked;
        stats->is_flex = true;
        stats->detected_baud = baud_;
        stats->inverted = inverted_;
        stats->narrow_filter = true;
        stats->fsk_deviation_hz = outer_env_ * (38400.0f * 0.5f);
        ++stats->batches_synced;
      }
      state_ = State::sync2_idle;
      sym_count_ = 0;
      if (sps_ == 12) {
        last_tail_sum_ = 0.0f;
        timing_residue_ = 0.0f;
      }
      sync2_dc_sum_ = 0.0f;
      sync2_env_sum_ = 0.0f;
      sync2_dc_count_ = 0;
    }
    return;
  }

  if (state_ == State::sync2_idle) {
    // 25 ms Sync2: 40 symbols @ 1600 sps, 80 symbols @ 3200 sps.
    const uint16_t sync2_syms = (sps_ == 24) ? 40u : 80u;
    sync2_dc_sum_ += (soft + dc_center_);
    sync2_env_sum_ += std::fabs(soft);
    ++sync2_dc_count_;
    if (++sym_count_ >= sync2_syms) {
      if (sync2_dc_count_ > 0) {
        dc_center_ = sync2_dc_sum_ / static_cast<float>(sync2_dc_count_);
        outer_env_ = std::max(0.02f, sync2_env_sum_ / static_cast<float>(sync2_dc_count_));
        if (stats) {
          stats->fsk_deviation_hz = outer_env_ * (38400.0f * 0.5f);
        }
      }
      state_ = State::read_blocks;
      sym_count_ = 0;
      block_idx_ = 0;
      block_bit_ = 0;
      std::memset(block_words_, 0, sizeof(block_words_));
      std::memset(block_conf_, 0, sizeof(block_conf_));
      std::memset(phases_, 0, sizeof(phases_));
      std::memset(phase_word_valid_, 0, sizeof(phase_word_valid_));
      std::memset(phase_word_errs_, 0, sizeof(phase_word_errs_));
    }
    return;
  }

  if (state_ == State::read_blocks) {
    record_soft(stats, norm * 0.785f, false);
    const float env_safe = std::max(0.02f, outer_env_);
    auto quant_conf = [&](float margin_norm) -> uint8_t {
      const int v = static_cast<int>(std::clamp(margin_norm, 0.0f, 1.5f) * 170.0f);
      return static_cast<uint8_t>(std::clamp(v, 0, 255));
    };
    if (levels_ == 2) {
      const uint8_t bit = (centered >= 0.0f) ? 1u : 0u;
      const uint8_t conf = quant_conf(std::fabs(centered) / env_safe);
      const float expected_level = bit ? outer_env_ : -outer_env_;
      const float err = std::clamp(centered - expected_level, -0.25f * env_safe, 0.25f * env_safe);
      dc_center_ += 0.002f * pol * err;
      const float mag = std::fabs(centered);
      if (mag > outer_env_ * 0.60f && mag < outer_env_ * 1.40f) {
        outer_env_ += 0.002f * (mag - outer_env_);
      }
      if (num_phases_ == 1) {
        push_phase_bit(0, bit, conf);
        ++block_bit_;
      } else {
        // 3200/2-FSK: alternating Phase 0, Phase 1
        const uint8_t p = static_cast<uint8_t>(sym_count_ & 1u);
        push_phase_bit(p, bit, conf);
        if (p == 1) ++block_bit_;
        ++sym_count_;
      }
    } else {
      // 4-FSK Gray-coded symbol levels: -3 -> 00, -1 -> 01, +1 -> 11, +3 -> 10.
      const float mag = std::fabs(centered);
      if (mag > outer_env_ * 0.80f && mag < outer_env_ * 1.35f) {
        outer_env_ += 0.003f * (mag - outer_env_);
      }
      const float thr = outer_env_ * 0.6667f;
      const uint8_t msb = (centered >= 0.0f) ? 1u : 0u;
      const uint8_t lsb = (centered >= -thr && centered < thr) ? 1u : 0u;
      const float level_mag = lsb ? (outer_env_ * 0.3333f) : outer_env_;
      const float expected_level = msb ? level_mag : -level_mag;
      const float err = std::clamp(centered - expected_level, -0.25f * env_safe, 0.25f * env_safe);
      dc_center_ += 0.002f * pol * err;
      const uint8_t conf_msb = quant_conf(mag / env_safe);
      const uint8_t conf_lsb = quant_conf(std::fabs(mag - thr) / env_safe);
      if (num_phases_ == 2) {
        push_phase_bit(0, msb, conf_msb);
        push_phase_bit(1, lsb, conf_lsb);
        ++block_bit_;
      } else {
        const uint8_t base_p = static_cast<uint8_t>((sym_count_ & 1u) * 2u);
        push_phase_bit(base_p, msb, conf_msb);
        push_phase_bit(static_cast<uint8_t>(base_p + 1u), lsb, conf_lsb);
        if (base_p == 2u) ++block_bit_;
        ++sym_count_;
      }
    }

    if (block_bit_ >= 256) {
      finish_block(stats);
      block_bit_ = 0;
      sym_count_ = 0;
      ++block_idx_;
      if (block_idx_ >= 11) {
        decode_frame(stats, callback, context);
        enter_search();
      }
    }
  }
}

void FlexDecoder::process_sample(float sample, pocsag::Stats* stats,
                                 pocsag::MessageCallback callback, void* context) {
  float soft = 0.0f;
  const uint16_t active_sps = (state_ == State::search_sync1 ||
                               state_ == State::skip_sync1_tail ||
                               state_ == State::read_fiw)
                                  ? 24u
                                  : sps_;
  if (!step_timing(sample, active_sps, &soft)) return;

  if (state_ == State::search_sync1) {
    on_sync1_symbol(soft);
  } else {
    on_payload_symbol(soft, stats, callback, context);
  }
}

}  // namespace orcsdr::flex
