#pragma once

// P25 Phase II layer above the slot framer: descrambling, Reed-Solomon, checksums, the associated control channel messages,
// encryption sync and voice frame extraction. Written for OrcSDR from a behaviour specification; no third-party decoder
// source or tables are used. Receive only; nothing here decrypts.
//
// "P" is the 320-bit burst that follows the 40 signalling bits of a slot, so P bit j is bit j % 2 of dibit 20 + j / 2.

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "p25p2_demod.hpp"

namespace orcsdr::p25p2 {

constexpr size_t kBurstBits = 320;
constexpr size_t kSuperframeSlots = 12;

inline uint8_t burst_bit(const Slot& slot, size_t j) {
  return static_cast<uint8_t>((slot.dibits[20 + j / 2] >> (j % 2 == 0 ? 1 : 0)) & 1u);
}
inline uint8_t burst_soft(const Slot& slot, size_t j) {
  return j % 2 == 0 ? slot.soft_high[20 + j / 2] : slot.soft_low[20 + j / 2];
}

// The scrambling sequence of one superframe, set by the system's identity.
class Scrambler {
 public:
  // False (and unusable) for the all-zero identity, whose behaviour is not established.
  bool set(uint32_t wacn, uint16_t system_id, uint16_t nac) {
    ready_ = false;
    const uint64_t seed = (static_cast<uint64_t>(wacn & 0xFFFFFu) << 24) | (static_cast<uint64_t>(system_id & 0xFFFu) << 12) |
                          static_cast<uint64_t>(nac & 0xFFFu);
    if (seed == 0) return false;
    std::memset(bits_, 0, sizeof(bits_));
    for (size_t n = 0; n < 44; ++n) put(n, static_cast<uint8_t>((seed >> (43 - n)) & 1u));
    for (size_t n = 44; n < kLength; ++n) {
      const size_t m = n - 44;
      put(n, static_cast<uint8_t>(get(m) ^ get(m + 10) ^ get(m + 24) ^ get(m + 29) ^ get(m + 35) ^ get(m + 40)));
    }
    ready_ = true;
    return true;
  }
  bool ready() const { return ready_; }
  // Mask bit for P bit j of the slot at superframe position `position` (0..11).
  uint8_t mask(size_t position, size_t j) const { return get(360 * position + 20 + j); }

 private:
  static constexpr size_t kLength = 360 * kSuperframeSlots;
  void put(size_t n, uint8_t v) { bits_[n / 8] = static_cast<uint8_t>(bits_[n / 8] | (v << (n % 8))); }
  uint8_t get(size_t n) const { return static_cast<uint8_t>((bits_[n / 8] >> (n % 8)) & 1u); }
  uint8_t bits_[kLength / 8] = {};
  bool ready_ = false;
};

// Reed-Solomon (63,35) over GF(64), x^6 + x + 1, generator roots a^1..a^28, first symbol of the array highest degree.
class ReedSolomon {
 public:
  static constexpr int kN = 63, kParity = 28;

  ReedSolomon() {
    uint8_t value = 1;
    for (int i = 0; i < kN; ++i) {
      exp_[i] = exp_[i + kN] = value;
      log_[value] = static_cast<uint8_t>(i);
      value = static_cast<uint8_t>(value << 1);
      if (value & 0x40u) value = static_cast<uint8_t>(value ^ 0x43u);
    }
    log_[0] = 0;
  }

  // Corrects word[0..62] in place. `erasures` are indexes into word whose value is unknown. Returns the number of symbols
  // changed outside the erasures, or -1 when the word cannot be corrected.
  int decode(uint8_t* word, const uint8_t* erasures, int erasure_count) const {
    if (erasure_count < 0 || erasure_count > kParity) return -1;
    uint8_t syndrome[kParity + 1];
    if (!syndromes(word, syndrome)) return 0;

    uint8_t lambda[kParity + 1] = {1}, b[kParity + 1], t[kParity + 1];
    for (int e = 0; e < erasure_count; ++e) {
      const uint8_t x = exp_[kN - 1 - erasures[e]];
      for (int i = e + 1; i > 0; --i) lambda[i] = static_cast<uint8_t>(lambda[i] ^ mul(lambda[i - 1], x));
    }
    std::memcpy(b, lambda, sizeof(b));
    int length = erasure_count;
    for (int r = erasure_count + 1; r <= kParity; ++r) {
      uint8_t discrepancy = 0;
      for (int i = 0; i < r; ++i) discrepancy = static_cast<uint8_t>(discrepancy ^ mul(lambda[i], syndrome[r - i]));
      if (discrepancy == 0) { shift(b); continue; }
      t[0] = lambda[0];
      for (int i = 0; i < kParity; ++i) t[i + 1] = static_cast<uint8_t>(lambda[i + 1] ^ mul(discrepancy, b[i]));
      if (2 * length <= r + erasure_count - 1) {
        length = r + erasure_count - length;
        for (int i = 0; i <= kParity; ++i) b[i] = div(lambda[i], discrepancy);
      } else {
        shift(b);
      }
      std::memcpy(lambda, t, sizeof(lambda));
    }

    int degree = 0;
    for (int i = 0; i <= kParity; ++i)
      if (lambda[i] != 0) degree = i;
    uint8_t omega[kParity] = {};
    for (int i = 0; i < kParity; ++i)
      for (int j = 0; j <= i; ++j) omega[i] = static_cast<uint8_t>(omega[i] ^ mul(syndrome[i + 1 - j], lambda[j]));

    uint8_t fixed[kN];
    std::memcpy(fixed, word, sizeof(fixed));
    int roots = 0, changed = 0;
    for (int power = 0; power < kN; ++power) {
      const int inverse = (kN - power) % kN;  // a^-power
      uint8_t value = 0;
      for (int i = 0; i <= degree; ++i)
        if (lambda[i] != 0) value = static_cast<uint8_t>(value ^ exp_[(log_[lambda[i]] + i * inverse) % kN]);
      if (value != 0) continue;
      ++roots;
      uint8_t numerator = 0, denominator = 0;
      for (int i = 0; i < kParity; ++i)
        if (omega[i] != 0) numerator = static_cast<uint8_t>(numerator ^ exp_[(log_[omega[i]] + i * inverse) % kN]);
      for (int i = 1; i <= degree; i += 2)
        if (lambda[i] != 0) denominator = static_cast<uint8_t>(denominator ^ exp_[(log_[lambda[i]] + (i - 1) * inverse) % kN]);
      if (denominator == 0) return -1;
      const int index = kN - 1 - power;
      const uint8_t magnitude = div(numerator, denominator);
      fixed[index] = static_cast<uint8_t>(fixed[index] ^ magnitude);
      bool erased = false;
      for (int e = 0; e < erasure_count; ++e) erased = erased || erasures[e] == index;
      if (!erased && magnitude != 0) ++changed;
    }
    if (roots != degree || syndromes(fixed, syndrome)) return -1;
    std::memcpy(word, fixed, sizeof(fixed));
    return changed;
  }

 private:
  uint8_t mul(uint8_t a, uint8_t b) const { return a == 0 || b == 0 ? 0 : exp_[log_[a] + log_[b]]; }
  uint8_t div(uint8_t a, uint8_t b) const { return a == 0 ? 0 : exp_[log_[a] + kN - log_[b]]; }
  static void shift(uint8_t* p) {
    for (int i = kParity; i > 0; --i) p[i] = p[i - 1];
    p[0] = 0;
  }
  bool syndromes(const uint8_t* word, uint8_t* out) const {
    bool any = false;
    out[0] = 0;
    for (int j = 1; j <= kParity; ++j) {
      uint8_t s = 0;
      for (int i = 0; i < kN; ++i) s = static_cast<uint8_t>((s == 0 ? 0 : exp_[log_[s] + j]) ^ word[i]);
      out[j] = s;
      any = any || s != 0;
    }
    return any;
  }
  uint8_t exp_[2 * kN] = {};
  uint8_t log_[64] = {};
};

// Zero-start division of `count` data bits (one per byte) followed by `width` zeros, remainder inverted.
inline uint16_t mac_crc(const uint8_t* bits, size_t count, unsigned width) {
  const uint32_t divisor = width == 12 ? 0x1897u : 0x11021u;
  uint32_t remainder = 0;
  for (size_t i = 0; i < count + width; ++i) {
    remainder = (remainder << 1) | (i < count ? bits[i] : 0u);
    if (remainder & (1u << width)) remainder ^= divisor;
  }
  return static_cast<uint16_t>(~remainder & ((1u << width) - 1u));
}

enum class AcchKind : uint8_t { none, facch, sacch, lcch };

struct AcchType {
  AcchKind kind = AcchKind::none;
  bool scrambled = false;
};
inline AcchType acch_type(uint8_t duid) {
  switch (duid) {
    case 3: return {AcchKind::sacch, true};
    case 9: return {AcchKind::facch, true};
    case 12: return {AcchKind::sacch, false};
    case 13: return {AcchKind::lcch, false};
    case 15: return {AcchKind::facch, false};
    default: return {};
  }
}

struct MacPdu {
  uint8_t bytes[23] = {};   // corrected MAC data, high bit first (the LCCH's last byte is half used)
  uint16_t bits = 0;        // 144, 168 or 164
  int corrected = 0;        // received symbols repaired
  int erased = 0;           // received symbols given up as erasures to get there
  bool valid = false;
};

namespace detail {
inline size_t field(const uint8_t* bits, size_t at, size_t width) {
  size_t value = 0;
  for (size_t i = 0; i < width; ++i) value = (value << 1) | bits[at + i];
  return value;
}
}  // namespace detail

// Decodes the control message of a FACCH, SACCH or LCCH burst. `position` is the slot's superframe position and only
// matters for scrambled bursts. When plain correction fails the least confident symbols are given up as erasures, keeping
// at least eight parity symbols to catch a wrong answer; the checksum must pass either way.
inline MacPdu decode_acch(const Slot& slot, AcchKind kind, bool scrambled, const Scrambler& scrambler, size_t position,
                          const ReedSolomon& rs, bool soft_retries = true) {
  MacPdu out;
  if (kind == AcchKind::none || (scrambled && !scrambler.ready())) return out;
  static constexpr uint16_t kFacch[][2] = {{2, 74}, {76, 138}, {180, 244}, {246, 318}};
  static constexpr uint16_t kSacch[][2] = {{2, 74}, {76, 244}, {246, 318}};
  const bool facch = kind == AcchKind::facch;
  const auto* ranges = facch ? kFacch : kSacch;
  const size_t range_count = facch ? 4 : 3;
  const int first = facch ? 9 : 5, received = facch ? 45 : 52;

  uint8_t word[ReedSolomon::kN] = {};
  uint8_t confidence[52] = {};
  size_t bit = 0;
  uint8_t symbol = 0, weakest = 255;
  for (size_t r = 0; r < range_count; ++r) {
    for (size_t j = ranges[r][0]; j < ranges[r][1]; ++j) {
      const uint8_t value = static_cast<uint8_t>(burst_bit(slot, j) ^ (scrambled ? scrambler.mask(position, j) : 0));
      symbol = static_cast<uint8_t>((symbol << 1) | value);
      if (burst_soft(slot, j) < weakest) weakest = burst_soft(slot, j);
      if (++bit % 6 == 0) {
        word[first + bit / 6 - 1] = symbol;
        confidence[bit / 6 - 1] = weakest;
        symbol = 0;
        weakest = 255;
      }
    }
  }

  // Received symbols in order of confidence, least first.
  uint8_t order[52];
  for (int i = 0; i < received; ++i) {
    int at = i;
    while (at > 0 && confidence[order[at - 1]] > confidence[i]) { order[at] = order[at - 1]; --at; }
    order[at] = static_cast<uint8_t>(i);
  }

  const int punctured = ReedSolomon::kN - first - received;
  const size_t info_symbols = facch ? 26 : 30;
  const size_t data_bits = facch ? 144 : kind == AcchKind::lcch ? 164 : 168;
  const unsigned crc_bits = kind == AcchKind::lcch ? 16 : 12;
  const int erasure_limit = soft_retries ? ReedSolomon::kParity - 8 : punctured;
  for (int extra = 0; punctured + extra <= erasure_limit; extra += 2) {
    uint8_t trial[ReedSolomon::kN], erasures[ReedSolomon::kParity];
    std::memcpy(trial, word, sizeof(trial));
    int count = 0;
    for (int i = ReedSolomon::kN - punctured; i < ReedSolomon::kN; ++i) erasures[count++] = static_cast<uint8_t>(i);
    for (int i = 0; i < extra; ++i) erasures[count++] = static_cast<uint8_t>(first + order[i]);
    const int changed = rs.decode(trial, erasures, count);
    if (changed < 0) continue;
    bool pad_clean = true;
    for (int i = 0; i < first; ++i) pad_clean = pad_clean && trial[i] == 0;
    if (!pad_clean) continue;
    uint8_t bits[180];
    for (size_t i = 0; i < info_symbols * 6; ++i) bits[i] = static_cast<uint8_t>((trial[first + i / 6] >> (5 - i % 6)) & 1u);
    if (mac_crc(bits, data_bits, crc_bits) != detail::field(bits, data_bits, crc_bits)) continue;
    for (size_t i = 0; i < data_bits; ++i) out.bytes[i / 8] = static_cast<uint8_t>(out.bytes[i / 8] | (bits[i] << (7 - i % 8)));
    out.bits = static_cast<uint16_t>(data_bits);
    out.corrected = changed;
    out.erased = extra;
    out.valid = true;
    return out;
  }
  return out;
}

enum class MacType : uint8_t { signal = 0, ptt = 1, end_ptt = 2, idle = 3, active = 4, hangtime = 6, reserved = 7 };
constexpr uint8_t kAlgClear = 0x80;

struct MacMessage {
  MacType type = MacType::reserved;
  uint8_t offset = 0;
  bool has_group = false;       // talkgroup (and source) are present
  uint16_t talkgroup = 0;
  uint32_t source = 0;
  bool has_algorithm = false;   // PTT carries the algorithm
  uint8_t algorithm = 0;
  uint16_t key_id = 0;
  bool service_encrypted = false;  // the group user message's privacy bit
};

inline MacMessage parse_mac(const MacPdu& pdu) {
  MacMessage m;
  if (!pdu.valid) return m;
  const uint8_t* b = pdu.bytes;
  const uint8_t type = static_cast<uint8_t>(b[0] >> 5);
  m.type = type == 5 || type == 7 ? MacType::reserved : static_cast<MacType>(type);
  m.offset = static_cast<uint8_t>((b[0] >> 2) & 7u);
  auto u16 = [b](size_t at) { return static_cast<uint16_t>((b[at] << 8) | b[at + 1]); };
  auto u24 = [b](size_t at) { return (static_cast<uint32_t>(b[at]) << 16) | (static_cast<uint32_t>(b[at + 1]) << 8) | b[at + 2]; };
  if (m.type == MacType::ptt || m.type == MacType::end_ptt) {
    m.has_group = true;
    m.source = u24(13);
    m.talkgroup = u16(16);
    if (m.type == MacType::ptt) {
      m.has_algorithm = true;
      m.algorithm = b[10];
      m.key_id = u16(11);
    }
    return m;
  }
  // Structure-bearing messages: only the first structure is read, and only the two group voice user forms.
  if (m.type == MacType::signal || m.type == MacType::active || m.type == MacType::hangtime || m.type == MacType::idle) {
    if (b[1] == 0x01 || b[1] == 0x21) {
      m.has_group = true;
      m.service_encrypted = (b[2] & 0x40u) != 0;
      m.talkgroup = u16(3);
      m.source = u24(5);
    }
  }
  return m;
}

// One 20 ms voice frame: the 72 descrambled bits packed high bit first, in the order the vocoder adapter takes.
inline void voice_frame(const Slot& slot, const Scrambler& scrambler, size_t position, size_t index, uint8_t out[9]) {
  static constexpr uint16_t kStart[4] = {2, 76, 172, 246};
  std::memset(out, 0, 9);
  for (size_t i = 0; i < 72; ++i) {
    const size_t j = kStart[index & 3u] + i;
    const uint8_t value = static_cast<uint8_t>(burst_bit(slot, j) ^ scrambler.mask(position, j));
    out[i / 8] = static_cast<uint8_t>(out[i / 8] | (value << (7 - i % 8)));
  }
}

struct EncryptionSync {
  bool valid = false;
  uint8_t algorithm = 0;
  uint16_t key_id = 0;
  int corrected = 0;
};

// Collects the encryption sync of one logical channel: four 4V bursts carry 24 bits each, the 2V that follows carries the
// parity. A burst out of order drops the group.
class EssCollector {
 public:
  void reset() { count_ = 0; }
  void add_4v(const Slot& slot, const Scrambler& scrambler, size_t position) {
    if (count_ >= 4) count_ = 0;
    for (size_t i = 0; i < 24; ++i) {
      const size_t j = 148 + i;
      data_[count_ * 24 + i] = static_cast<uint8_t>(burst_bit(slot, j) ^ scrambler.mask(position, j));
    }
    ++count_;
  }
  // The 2V closes the group.
  EncryptionSync add_2v(const Slot& slot, const Scrambler& scrambler, size_t position, const ReedSolomon& rs) {
    EncryptionSync result;
    const bool complete = count_ == 4;
    count_ = 0;
    if (!complete) return result;
    uint8_t word[ReedSolomon::kN] = {};
    for (int s = 0; s < 16; ++s) word[19 + s] = static_cast<uint8_t>(detail::field(data_, s * 6, 6));
    uint8_t confidence[ReedSolomon::kParity], order[ReedSolomon::kParity];
    size_t bit = 0;
    uint8_t symbol = 0, weakest = 255;
    for (size_t j = 148; j < 318; ++j) {
      if (j == 244 || j == 245) continue;
      symbol = static_cast<uint8_t>((symbol << 1) | (burst_bit(slot, j) ^ scrambler.mask(position, j)));
      if (burst_soft(slot, j) < weakest) weakest = burst_soft(slot, j);
      if (++bit % 6 == 0) {
        word[35 + bit / 6 - 1] = symbol;
        confidence[bit / 6 - 1] = weakest;
        symbol = 0;
        weakest = 255;
      }
    }
    for (int i = 0; i < ReedSolomon::kParity; ++i) {
      int at = i;
      while (at > 0 && confidence[order[at - 1]] > confidence[i]) { order[at] = order[at - 1]; --at; }
      order[at] = static_cast<uint8_t>(i);
    }
    // There is no checksum here, so few of the parity symbols are given up as erasures; the 19 leading symbols that were
    // never sent must also come out zero.
    constexpr int kEraseLimit = 12;
    int changed = -1;
    for (int extra = 0; extra <= kEraseLimit && changed < 0; extra += 4) {
      uint8_t trial[ReedSolomon::kN], erasures[kEraseLimit];
      std::memcpy(trial, word, sizeof(trial));
      for (int i = 0; i < extra; ++i) erasures[i] = static_cast<uint8_t>(35 + order[i]);
      const int repaired = rs.decode(trial, erasures, extra);
      bool clean = repaired >= 0;
      for (int i = 0; i < 19; ++i) clean = clean && trial[i] == 0;
      if (!clean) continue;
      std::memcpy(word, trial, sizeof(word));
      changed = repaired;
    }
    if (changed < 0) return result;
    uint8_t bits[96];
    for (size_t i = 0; i < 96; ++i) bits[i] = static_cast<uint8_t>((word[19 + i / 6] >> (5 - i % 6)) & 1u);
    result.valid = true;
    result.algorithm = static_cast<uint8_t>(detail::field(bits, 0, 8));
    result.key_id = static_cast<uint16_t>(detail::field(bits, 8, 16));
    result.corrected = changed;
    return result;
  }

 private:
  uint8_t data_[96] = {};
  size_t count_ = 0;
};

}  // namespace orcsdr::p25p2
