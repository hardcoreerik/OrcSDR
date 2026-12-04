#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "p25_phase2_payload.hpp"

namespace orcsdr::p25phase2::call {

struct Binding {
  // Monotonic receiver tuning/lock generation, nonzero. It must change on
  // retune and new lock; do not feed stale bursts back across generations.
  uint64_t epoch = 0;
  payload::ScramblerIdentity system{};
  uint32_t source = 0;
  uint16_t group = 0;
  uint8_t logical_channel = 0xff;
};

struct BurstContext {
  uint64_t epoch = 0;
  uint64_t ordinal = 0;  // continuous physical burst count, not a ring index
  uint8_t position = 0xff;  // trusted chronological position [0, 11]
  uint8_t logical_channel = 0xff;  // decoded outbound logical channel, not parity
  uint8_t duid = 0xff;  // independently verified DUID information nibble
};

enum class State : uint8_t {
  idle, awaiting_ess, verified_clear_cycle, ended, mismatched, not_clear,
  control_invalid, sequence_invalid, ess_invalid, discontinuity
};

struct Observation {
  State state = State::idle;
  // Only populated at successful cycle completion; exactly these historical
  // voice bursts, not any subsequent frame, were in the verified cycle.
  std::array<uint64_t, 5> voice_ordinals{};
  bool started = false; // A fresh matched PTT fences old queued PCM.
};

namespace detail {
constexpr uint8_t kClearAlgid = 0x80;

constexpr uint8_t lch_for(uint8_t position) {
  // TIA-102.BBAC-A §3.1.1: logical channels exchange the final two positions.
  return (position & 1u) ^ (position >= 10 ? 1u : 0u);
}

inline bool exact_duid(const payload::DibitBurst& burst, uint8_t duid) {
  if (duid > 15 || !payload::detail::valid_dibits(burst)) return false;
  // BBAC-A Table 12. This gate rejects even a corrected DUID rather than
  // risk misclassifying an interleaved control burst as ordinary voice.
  constexpr std::array<uint8_t, 4> basis{0x17, 0x2e, 0x4b, 0x8d};
  uint8_t expected = 0;
  for (std::size_t i = 0; i < basis.size(); ++i) {
    if ((duid >> i) & 1u) expected ^= basis[i];
  }
  const auto received = static_cast<uint8_t>((burst[20] << 6u) | (burst[57] << 4u) |
                                             (burst[142] << 2u) | burst[179]);
  return received == expected;
}

template <std::size_t Data, std::size_t Count>
inline bool verify_rs(const std::array<uint8_t, Count>& symbols) {
  static_assert(Count >= Data && Count <= Data + 28, "bad RS shape");
  // BBAC-A §5.6/Annex D: shortened leading zero hexbits can be skipped;
  // unused trailing parity is punctured. Exact match only; no correction.
  std::array<uint8_t, Data + 28> rem{};
  for (std::size_t i = 0; i < Data; ++i) rem[i] = symbols[i];
  for (std::size_t i = 0; i < Data; ++i) {
    if (!rem[i]) continue;
    for (std::size_t j = 1; j < payload::detail::kRsGenerator.size(); ++j) {
      rem[i + j] ^= payload::detail::gf64_mul(rem[i], payload::detail::kRsGenerator[j]);
    }
  }
  for (std::size_t i = Data; i < Count; ++i) if (rem[i] != symbols[i]) return false;
  return true;
}

template <std::size_t Size>
inline void append(std::array<uint8_t, Size>& dst, std::size_t& n, uint8_t dibit) {
  dst[n / 3] = static_cast<uint8_t>((dst[n / 3] << 2u) | dibit);
  ++n;
}

inline uint16_t crc12_prefix(const uint8_t* bytes, std::size_t count) {
  uint16_t crc = 0;
  for (std::size_t i = 0; i < count; ++i) {
    for (int b = 7; b >= 0; --b) {
      const bool feedback = (((crc >> 11u) ^ (bytes[i] >> b)) & 1u) != 0;
      crc = static_cast<uint16_t>((crc << 1u) & 0xfffu);
      if (feedback) crc ^= 0x897u;
    }
  }
  return crc ^ 0xfffu;
}

// TIA-102.BBAC-1 E.9 / BBAC-A §5.6 I-OEMI; BBAD-A §4.6 CRC-12.
// Extract only the common first 18 MAC octets, after checking all 21.
inline bool check_sacch(payload::DibitBurst burst, const BurstContext& ctx,
                        payload::ScramblerIdentity system, payload::FacchMac& mac) {
  if (!payload::descramble_outbound(burst, ctx.position, ctx.duid, system)) return false;
  std::array<uint8_t, 52> code{};
  std::size_t n = 0;
  for (std::size_t i = 21; i < 179; ++i) {
    if (i != 57 && i != 142) append(code, n, burst[i]);
  }
  if (n != 156 || !verify_rs<30>(code)) return false;
  std::array<uint8_t, 21> bytes{};
  for (std::size_t i = 0; i < 7; ++i) {
    bytes[3 * i] = static_cast<uint8_t>((code[4 * i] << 2u) | (code[4 * i + 1] >> 4u));
    bytes[3 * i + 1] = static_cast<uint8_t>((code[4 * i + 1] << 4u) | (code[4 * i + 2] >> 2u));
    bytes[3 * i + 2] = static_cast<uint8_t>((code[4 * i + 2] << 6u) | code[4 * i + 3]);
  }
  if (((code[28] << 6u) | code[29]) != crc12_prefix(bytes.data(), bytes.size())) return false;
  if ((bytes[0] >> 5u) == 4 && (bytes[18] || bytes[19] || bytes[20])) return false;
  for (std::size_t i = 0; i < mac.size(); ++i) mac[i] = bytes[i];
  return true;
}
}  // namespace detail

// Single selected outbound logical channel. Supply every aligned burst of
// that logical channel, including its SACCH/corrupt/unknown bursts. Do not
// supply the other channel to this instance. Call loss() as soon as timing
// lock is lost. No production audio enable, keys, buffering or vocoder here.
class ClearCallGate {
 public:
  bool bind(const Binding& binding) {
    if (binding.epoch == 0 || binding.epoch <= binding_.epoch) {
      close(State::discontinuity);
      bound_ = false;
      return false;
    }
    binding_ = binding;
    seen_ = false;
    close(State::idle);
    bound_ = binding.logical_channel < 2 && binding.source != 0 &&
             binding.source < 0xffffff && binding.group != 0 &&
             payload::detail::valid_identity(binding.system);
    return bound_;
  }

  void loss() {
    // Require a new epoch and new independently verified MAC_PTT after loss.
    bound_ = false;
    close(State::discontinuity);
  }

  Observation observe(const BurstContext& ctx, const payload::DibitBurst& burst) {
    if (!bound_ || ctx.epoch != binding_.epoch ||
        ctx.logical_channel != binding_.logical_channel || ctx.position >= 12 ||
        detail::lch_for(ctx.position) != ctx.logical_channel ||
        !is_next(ctx)) {
      loss();
      return {State::discontinuity, {}};
    }
    seen_ = true;
    previous_position_ = ctx.position;
    previous_ordinal_ = ctx.ordinal;

    if (!detail::exact_duid(burst, ctx.duid)) return close(State::sequence_invalid);
    const bool facch = ctx.duid == 9 || ctx.duid == 15;
    const bool sacch = ctx.duid == 3 || ctx.duid == 12;
    if (facch || sacch) {
      payload::FacchMac mac{};
      const bool valid = facch ? (payload::check_outbound_facch(
          burst, ctx.position, ctx.duid, binding_.system, mac) == payload::FacchStatus::verified)
          : detail::check_sacch(burst, ctx, binding_.system, mac);
      if (!valid) return close(State::control_invalid);
      return control(mac, sacch, ctx.duid);
    }
    if (ctx.duid != 0 && ctx.duid != 6) return close(State::sequence_invalid);

    auto clear = burst;
    if (!payload::descramble_outbound(clear, ctx.position, ctx.duid, binding_.system)) {
      return close(State::sequence_invalid);
    }
    if (!armed_) return {State::idle, {}};
    if (skip_ != 0) {
      --skip_;
      return {State::awaiting_ess, {}};
    }

    // TIA-102.BBAC-1 Annex E.5-E.7. The header layout is offset +10 from
    // the standard's Annex E slot indices. ESS-B is ordered by 4V occurrence.
    if (ctx.duid == 0) {
      if (voice_count_ >= 4) return close(State::sequence_invalid);
      std::size_t n = voice_count_ * 12;
      for (std::size_t i = 94; i < 106; ++i) detail::append(ess_, n, clear[i]);
      voice_ordinals_[voice_count_++] = ctx.ordinal;
      return {State::awaiting_ess, {}};
    }
    if (voice_count_ != 4) return close(State::sequence_invalid);
    std::size_t n = 48;
    for (std::size_t i = 94; i < 179; ++i) if (i != 142) detail::append(ess_, n, clear[i]);
    if (n != 132 || !detail::verify_rs<16>(ess_)) return close(State::ess_invalid);

    // Only read ALGID (first eight ESS bits). Do not expose or interpret
    // the remaining ESS fields, and never decode encrypted voice.
    const uint8_t algid = static_cast<uint8_t>((ess_[0] << 2u) | (ess_[1] >> 4u));
    if (algid != detail::kClearAlgid) return close(State::not_clear);
    voice_ordinals_[4] = ctx.ordinal;
    const Observation result{State::verified_clear_cycle, voice_ordinals_};
    clear_cycle();
    return result;
  }

 private:
  bool is_next(const BurstContext& ctx) const {
    if (!seen_) return true;
    // Each logical channel advances 1, 2 or 3 physical bursts, depending on
    // the 10/11 swap. Require exact counter and phase; reject wrap/replays.
    for (uint8_t step = 1; step <= 3; ++step) {
      const auto expected = static_cast<uint8_t>((previous_position_ + step) % 12u);
      if (detail::lch_for(expected) != binding_.logical_channel) continue;
      return ctx.position == expected &&
             previous_ordinal_ <= std::numeric_limits<uint64_t>::max() - step &&
             ctx.ordinal == previous_ordinal_ + step;
    }
    return false;
  }

  Observation control(const payload::FacchMac& mac, bool sacch, uint8_t duid) {
    // BBAD-A §2.3.3 Figures 12-15 and §4.1-4.2. Interpret only the call
    // envelope fields. No untrusted grant, unknown PTT, or late entry.
    const uint8_t op = mac[0] >> 5u;
    const uint8_t offset = (mac[0] >> 2u) & 7u;
    if (op == 1 || op == 2) {
      const uint32_t source = (uint32_t{mac[13]} << 16u) | (uint32_t{mac[14]} << 8u) | mac[15];
      const uint16_t group = static_cast<uint16_t>((mac[16] << 8u) | mac[17]);
      if (source != binding_.source || group != binding_.group) return close(State::mismatched);
      if (op == 2) {
        const auto color = static_cast<uint16_t>(((mac[1] & 15u) << 8u) | mac[2]);
        if ((duid != 15 && duid != 12) || color != binding_.system.color_code) {
          return close(State::mismatched);
        }
        return close(State::ended);
      }
      if (mac[10] != detail::kClearAlgid) return close(State::not_clear);
      if (offset > 5) return close(State::sequence_invalid);
      clear_cycle();
      skip_ = offset;
      armed_ = true;
      return {State::awaiting_ess, {}, true};
    }

    // Only a verified, empty SACCH MAC_ACTIVE is treated as neutral. This
    // prototype does not interpret nested MAC messages or assume them safe.
    if (sacch && op == 4) {
      for (std::size_t i = 1; i < mac.size(); ++i) {
        if (mac[i] != 0) return close(State::control_invalid);
      }
      return {armed_ ? State::awaiting_ess : State::idle, {}};
    }
    return close(State::control_invalid);
  }

  void clear_cycle() {
    voice_count_ = 0;
    voice_ordinals_ = {};
    ess_ = {};
  }
  Observation close(State reason) {
    armed_ = false;
    skip_ = 0;
    clear_cycle();
    return {reason, {}};
  }

  Binding binding_{};
  std::array<uint8_t, 44> ess_{};
  std::array<uint64_t, 5> voice_ordinals_{};
  uint64_t previous_ordinal_ = 0;
  uint8_t previous_position_ = 0;
  uint8_t voice_count_ = 0;
  uint8_t skip_ = 0;
  bool bound_ = false;
  bool seen_ = false;
  bool armed_ = false;
};

}  // namespace orcsdr::p25phase2::call
