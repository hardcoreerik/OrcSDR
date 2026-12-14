// Host regression for orcsdr::SerialAuthChallenge (issue #263: the serial
// AUTH handshake accepted a replayed host-chosen nonce, so a captured AUTH
// line could re-authenticate a session forever). Build and run with
// tools/test-serial-auth.sh (Linux/WSL) or tools/test-serial-auth.ps1.

#include "serial_auth.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

using orcsdr::SerialAuthChallenge;

constexpr uint32_t kTtl = SerialAuthChallenge::kDefaultTtlMs;
constexpr size_t kNonce = SerialAuthChallenge::kNonceBytes;

int failures = 0;

void check(bool condition, const char* name) {
  if (!condition) {
    std::printf("FAIL %s\n", name);
    ++failures;
  }
}

// Deterministic fill: every issue writes base+index and then advances the
// base, so consecutive issues produce different nonces and the expected
// pattern can be reconstructed exactly.
uint8_t fill_base = 0xA5;

void fill_counter(uint8_t* out, size_t length) {
  for (size_t index = 0; index < length; ++index) {
    out[index] = static_cast<uint8_t>(fill_base + index);
  }
  ++fill_base;
}

void expected_pattern(uint8_t base, uint8_t* out) {
  for (size_t index = 0; index < kNonce; ++index) {
    out[index] = static_cast<uint8_t>(base + index);
  }
}

}  // namespace

int main() {
  SerialAuthChallenge challenge;
  uint8_t candidate[kNonce] = {};
  uint8_t expected[kNonce] = {};

  // 1. Nothing issued: no candidate can match.
  check(!challenge.active(), "fresh challenge is inactive");
  check(!challenge.offer(candidate, 0), "offer before issue fails");
  check(!challenge.offer(nullptr, 0), "null candidate fails");

  // 2. Issue and answer the challenge.
  fill_base = 0xA5;
  challenge.issue(1000, fill_counter);
  check(challenge.active(), "issued challenge is active");
  expected_pattern(0xA5, expected);
  check(std::memcmp(challenge.nonce(), expected, kNonce) == 0,
        "issued nonce matches the fill");
  std::memcpy(candidate, challenge.nonce(), kNonce);
  check(challenge.offer(candidate, 1000), "issued nonce is accepted");
  check(!challenge.active(), "accepted challenge is consumed");

  // 3. The replay that motivated the fix: the same nonce offered again.
  check(!challenge.offer(candidate, 1001), "replayed nonce is rejected");

  // 4. A wrong candidate does not consume the live challenge.
  challenge.issue(2000, fill_counter);
  std::memcpy(candidate, challenge.nonce(), kNonce);
  uint8_t wrong[kNonce] = {};
  std::memcpy(wrong, candidate, kNonce);
  wrong[0] ^= 0xFF;
  check(!challenge.offer(wrong, 2000), "wrong nonce is rejected");
  check(challenge.active(), "wrong nonce leaves the challenge live");
  check(challenge.offer(candidate, 2000), "correct nonce still works after a miss");

  // 5. Expiry: the boundary is inclusive, one millisecond past it is not,
  //    and an expired offer clears the challenge.
  challenge.issue(10000, fill_counter);
  std::memcpy(candidate, challenge.nonce(), kNonce);
  check(challenge.offer(candidate, 10000 + kTtl), "exact TTL boundary is accepted");

  challenge.issue(10000, fill_counter);
  std::memcpy(candidate, challenge.nonce(), kNonce);
  check(!challenge.offer(candidate, 10000 + kTtl + 1), "one ms past TTL is rejected");
  check(!challenge.active(), "expired offer clears the challenge");
  check(!challenge.offer(candidate, 10000 + kTtl + 2), "expired nonce stays rejected");

  // 6. A custom TTL is honoured.
  challenge.issue(0, fill_counter);
  std::memcpy(candidate, challenge.nonce(), kNonce);
  check(challenge.offer(candidate, 3000, 4000), "custom TTL accepts inside window");
  challenge.issue(0, fill_counter);
  std::memcpy(candidate, challenge.nonce(), kNonce);
  check(!challenge.offer(candidate, 5000, 4000), "custom TTL rejects outside window");

  // 7. Re-issue replaces the previous challenge.
  uint8_t previous[kNonce] = {};
  std::memcpy(previous, candidate, kNonce);
  challenge.issue(9000, fill_counter);
  std::memcpy(candidate, challenge.nonce(), kNonce);
  check(std::memcmp(previous, candidate, kNonce) != 0,
        "re-issue produces a different nonce");
  check(!challenge.offer(previous, 9000), "superseded nonce is rejected");
  check(challenge.offer(candidate, 9000), "new nonce is accepted");

  // 8. The clock is 64-bit. Values straddling the old 32-bit wrap point are
  //    judged by true elapsed time, and a challenge left pending for one full
  //    32-bit cycle does not resurrect (CodeRabbit review of PR #306).
  challenge.issue(0xFFFFFF00ull, fill_counter);
  std::memcpy(candidate, challenge.nonce(), kNonce);
  check(challenge.offer(candidate, 0xFFFFFF00ull + 256),
        "timely offer either side of the old wrap point is accepted");
  challenge.issue(0xFFFFFF00ull, fill_counter);
  std::memcpy(candidate, challenge.nonce(), kNonce);
  check(!challenge.offer(candidate, 0xFFFFFF00ull + 0x100000),
        "past TTL either side of the old wrap point is rejected");
  challenge.issue(1000, fill_counter);
  std::memcpy(candidate, challenge.nonce(), kNonce);
  check(!challenge.offer(candidate, 1000ull + 0x100000000ull + 100),
        "a pending challenge does not resurrect after a full counter cycle");

  // 9. clear() before any offer deactivates without consuming.
  challenge.issue(1000, fill_counter);
  challenge.clear();
  check(!challenge.active(), "clear deactivates");
  std::memcpy(candidate, challenge.nonce(), kNonce);
  check(!challenge.offer(candidate, 1000), "cleared challenge does not match");

  if (failures != 0) {
    std::printf("serial_auth: %d check(s) failed\n", failures);
    return 1;
  }
  std::printf("serial_auth host tests passed\n");
  return 0;
}