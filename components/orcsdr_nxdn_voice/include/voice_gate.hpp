// SPDX-License-Identifier: AGPL-3.0-or-later
// Experimental NXDN EHR clear-call gate for host and development bench builds.
#pragma once
#include "orcsdr_nxdn/decoder.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace orcsdr::nxdn::voice {
using Bits = std::array<uint8_t, 288>;
using Wire = std::array<uint8_t, 9>;
using Payload = std::array<uint8_t, 10>;

struct Frame {
    uint64_t start = 0;
    uint32_t epoch = 0;
    bool rate96 = false, lich_valid = false, sacch_valid = false;
    uint8_t rfct = 0, function = 0, steal = 0, direction = 0, ran = 0, structure = 0;
    std::array<uint8_t, 18> fragment{};
    Bits body{};
};

Frame from_observation(const FrameObservation& observation, uint32_t epoch) noexcept;

enum class Privacy : uint8_t { unknown, clear, protected_voice, unsupported };

// Identity fields are internal continuity tokens, not independently verified names.
struct Call {
    uint16_t source = 0, destination = 0;
    uint8_t type = 0, option = 0, cipher = 0, key = 0;
    Privacy privacy = Privacy::unknown;
};
struct Output {
    std::array<Wire, 16> frames{};
    uint8_t count = 0;
    Call call{};
    uint32_t call_epoch = 0;      // changes when the call identity changes
    // Changes only when speech already released must be discarded: an open call broke off (bad or discontinuous
    // frame, changed identity, unknown message) or protected/unsupported voice appeared. A matching release does not.
    uint32_t fence_epoch = 0;
    bool ended = false;           // this frame was a matching release of the open clear call
    uint64_t first_dibit = 0;
};
struct Stats {
    uint32_t accepted = 0, held = 0, facch_ok = 0, facch_bad = 0, late_calls = 0, resets = 0, ends = 0;
};

// Historical FACCH1 algorithm, independently cross-checked on the short NXDN96
// recording. Full normative/conformance review remains outstanding.
bool facch(const uint8_t* bits, Payload& payload, uint8_t& distance) noexcept;

class Gate {
public:
    void reset() noexcept;
    Output consume(const Frame& frame) noexcept;
    Output consume(const FrameObservation& observation, uint32_t epoch) noexcept {
        return consume(from_observation(observation, epoch));
    }
    const Stats& stats() const noexcept { return stats_; }
    const Call& call() const noexcept { return call_; }
private:
    void invalidate() noexcept;
    void clear_call() noexcept;
    void refuse(const Call& next) noexcept;
    bool releases_call(const Payload& message) const noexcept;
    void end_call(Output& out) noexcept;
    bool have_ = false, rate96_ = false, prev_voice96_ = false;
    uint64_t prev_ = 0;
    uint32_t epoch_ = 0, call_epoch_ = 0, fence_epoch_ = 0;
    uint8_t rfct_ = 0, ran_ = 0, direction_ = 0, parts_ = 0;
    uint64_t held_start_ = 0;
    std::array<uint8_t, 72> l3_{};
    std::array<Wire, 16> held_{};
    uint8_t held_n_ = 0;
    Call call_{};
    Payload control_{}; // exact last CRC-valid duplicate FACCH1
    Stats stats_{};
};
} // namespace orcsdr::nxdn::voice
