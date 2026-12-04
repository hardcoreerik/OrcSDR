#pragma once

#include <cstdint>

namespace orcsdr::p25bench {

// Single-owner, RAM-only receive lease. Authentication, build opt-in, source
// eligibility, actual tuning, and audio/decoder cleanup belong to the caller.
class Lease {
 public:
  static constexpr uint32_t kMaxLeaseMs = 60000;

  enum class State : uint8_t { idle, awaiting_tune, receiving };
  enum class Result : uint8_t { no_change, receiving, stopped_owner_lost,
                                stopped_frequency_changed, stopped_expired };

  struct Request {
    uint32_t frequency_hz = 0;
    uint32_t allowed_frequency_hz = 0;  // An exact, caller-authorized lab center.
    uint32_t owner_generation = 0;
    uint32_t duration_ms = 0;
    uint8_t logical_channel = 0xff;
  };

  // A second request cannot extend an active lease. Call only after validating
  // the current source and receiver; if retune cannot be queued, call stop().
  bool start(const Request& request, uint32_t now_ms) {
    if (state_ != State::idle || request.frequency_hz == 0 ||
        request.frequency_hz != request.allowed_frequency_hz ||
        request.logical_channel > 1 || request.duration_ms == 0 ||
        request.duration_ms > kMaxLeaseMs) {
      return false;
    }
    request_ = request;
    started_ms_ = now_ms;
    state_ = State::awaiting_tune;
    return true;
  }

  // actual_hz must be a driver-confirmed center, never the UI target or a
  // queued retune. Provide 0 when the device has not confirmed a frequency.
  // Receiver/source/capture/band eligibility is checked again by the caller.
  Result poll(uint32_t now_ms, bool eligible, uint32_t owner_generation, uint32_t actual_hz) {
    if (state_ == State::idle) return Result::no_change;
    if (!eligible || owner_generation != request_.owner_generation) {
      stop();
      return Result::stopped_owner_lost;
    }
    if (now_ms - started_ms_ >= request_.duration_ms) {
      stop();
      return Result::stopped_expired;
    }
    if (state_ == State::receiving && actual_hz != request_.frequency_hz) {
      stop();
      return Result::stopped_frequency_changed;
    }
    if (state_ == State::awaiting_tune && actual_hz == request_.frequency_hz) {
      state_ = State::receiving;
      return Result::receiving;
    }
    return Result::no_change;
  }

  bool stop() {
    const bool was_active = state_ != State::idle;
    state_ = State::idle;
    request_ = {};
    started_ms_ = 0;
    return was_active;
  }

  State state() const { return state_; }
  uint32_t frequency_hz() const { return request_.frequency_hz; }
  uint8_t logical_channel() const { return request_.logical_channel; }
  uint32_t remaining_ms(uint32_t now_ms) const {
    if (state_ == State::idle) return 0;
    const uint32_t elapsed = now_ms - started_ms_;
    return elapsed >= request_.duration_ms ? 0 : request_.duration_ms - elapsed;
  }

 private:
  State state_ = State::idle;
  Request request_{};
  uint32_t started_ms_ = 0;
};

}  // namespace orcsdr::p25bench
