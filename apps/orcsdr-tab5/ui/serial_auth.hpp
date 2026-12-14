#pragma once

// Device-issued challenge for the serial PAIR/AUTH session (issue #263).
// AUTH used to accept a host-chosen nonce with any valid HMAC of it, and the
// device never stored, expired or rejected a nonce it had already seen, so a
// single captured AUTH line could be replayed for a signed-in session (able
// to approve PREPARE_FLASH) forever. The host must now answer a challenge the
// device issued through AUTH_CHALLENGE: single-use, with a bounded lifetime.
// Pure state with injected clock and nonce source, so every case is
// host-tested (tests/serial_auth_tests.cpp, tools/test-serial-auth.sh).

#include <cstddef>
#include <cstdint>

namespace orcsdr {

class SerialAuthChallenge {
 public:
  static constexpr size_t kNonceBytes = 16;
  static constexpr uint32_t kDefaultTtlMs = 120000;

  using FillNonce = void (*)(uint8_t* out, size_t length);

  // Starts a new single-use challenge, replacing any previous one.
  // `now_ms` is a 64-bit monotonic clock in milliseconds (main.cpp extends
  // millis() across the 32-bit wrap); `fill` writes kNonceBytes of
  // device-random bytes into the nonce (a null fill leaves the buffer
  // unchanged and is only a defensive case; main.cpp always passes
  // esp_fill_random).
  void issue(uint64_t now_ms, FillNonce fill);

  // True when `candidate` is the live challenge. A match consumes the
  // challenge so each one authenticates exactly once; an expired or
  // never-issued challenge never matches, and a wrong candidate leaves the
  // live challenge intact for its legitimate holder. On the 64-bit clock a
  // pending challenge cannot expire and then resurrect after a full counter
  // cycle, and a timely offer is judged correctly either side of the old
  // 32-bit wrap point.
  bool offer(const uint8_t* candidate, uint64_t now_ms,
             uint32_t ttl_ms = kDefaultTtlMs);

  void clear() { active_ = false; }
  bool active() const { return active_; }
  const uint8_t* nonce() const { return nonce_; }

 private:
  uint8_t nonce_[kNonceBytes] = {};
  uint64_t issued_ms_ = 0;
  bool active_ = false;
};

}  // namespace orcsdr