#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

#include "p25_phase2_call.hpp"
#include "p25_phase2_framing.hpp"
#include "p25_phase2_vch.hpp"

namespace orcsdr::p25phase2 {

struct ClearVoiceCycle {
  std::array<vch::Frame, 18> frames{};  // Four 4V bursts and one 2V.
};

// Runs on the receive worker. No speech leaves this class until all of the
// matching PTT, contiguous physical cadence, and complete ESS validate.
class CycleReceiver {
 public:
  bool bind(const call::Binding& binding) {
    discard();
    seen_ = false;
    binding_ = binding;
    return active_ = gate_.bind(binding);
  }

  void loss() {
    active_ = false;
    discard();
    gate_.loss();
  }

  enum class Result : uint8_t { waiting, revoked, clear_cycle };
  Result observe(const ::p25::phase2::Burst& burst, ClearVoiceCycle& output) {
    if (!active_) return Result::waiting;
    if (burst.index >= 12 || burst.lch != call::detail::lch_for(burst.index) ||
        (seen_ && (burst.index != (last_index_ + 1) % 12 ||
                   ordinal_ == UINT64_MAX))) {
      loss();
      return Result::revoked;
    }
    last_index_ = burst.index;
    ordinal_ = seen_ ? ordinal_ + 1 : burst.index;
    seen_ = true;
    if (burst.lch != binding_.logical_channel) return Result::waiting;

    uint8_t duid = 0xff;
    for (uint8_t candidate : {0, 3, 6, 9, 12, 15}) {
      if (call::detail::exact_duid(burst.dibits, candidate)) {
        duid = candidate;
        break;
      }
    }
    const auto observation = gate_.observe(
        {binding_.epoch, ordinal_, burst.index, burst.lch, duid}, burst.dibits);
    if (observation.started) {
      discard();
      return Result::revoked;
    }
    if (observation.state == call::State::awaiting_ess ||
        observation.state == call::State::verified_clear_cycle) {
      if (duid == 0 || duid == 6) {
        recent_[cursor_] = {ordinal_, burst.index, duid, burst.dibits, true};
        cursor_ = (cursor_ + 1) % recent_.size();
      }
      if (observation.state == call::State::awaiting_ess) return Result::waiting;
      const bool ok = decode(observation.voice_ordinals, output);
      discard();
      return ok ? Result::clear_cycle : Result::revoked;
    }

    discard();
    if (observation.state == call::State::discontinuity) loss();
    return observation.state == call::State::idle ? Result::waiting : Result::revoked;
  }

 private:
  struct Pending {
    uint64_t ordinal = 0;
    uint8_t position = 0;
    uint8_t duid = 0;
    payload::DibitBurst dibits{};
    bool present = false;
  };

  void discard() {
    for (auto& burst : recent_) burst.present = false;
    cursor_ = 0;
  }

  bool decode(const std::array<uint64_t, 5>& ordinals, ClearVoiceCycle& output) {
    constexpr std::array<size_t, 4> kOffsets{21, 58, 106, 143};
    ClearVoiceCycle ready{};
    size_t out = 0;
    for (size_t i = 0; i < ordinals.size(); ++i) {
      const auto it = std::find_if(recent_.begin(), recent_.end(), [&](const Pending& b) {
        return b.present && b.ordinal == ordinals[i];
      });
      if (it == recent_.end() || it->duid != (i == 4 ? 6 : 0)) return false;
      auto dibits = it->dibits;
      if (!payload::descramble_outbound(dibits, it->position, it->duid, binding_.system)) return false;
      for (size_t j = 0; j < (i == 4 ? 2u : 4u); ++j) {
        vch::Dibits word{};
        std::copy_n(dibits.begin() + kOffsets[j], word.size(), word.begin());
        if (vch::decode(word, ready.frames[out++]) != vch::Status::ok) return false;
      }
    }
    output = ready;
    return true;
  }

  call::ClearCallGate gate_{};
  call::Binding binding_{};
  std::array<Pending, 5> recent_{};
  size_t cursor_ = 0;
  uint64_t ordinal_ = 0;
  uint8_t last_index_ = 0;
  bool active_ = false;
  bool seen_ = false;
};

}  // namespace orcsdr::p25phase2
