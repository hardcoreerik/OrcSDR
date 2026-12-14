#include "serial_auth.hpp"

#include <cstring>

namespace orcsdr {

void SerialAuthChallenge::issue(uint32_t now_ms, FillNonce fill) {
  if (fill != nullptr) fill(nonce_, kNonceBytes);
  issued_ms_ = now_ms;
  active_ = true;
}

bool SerialAuthChallenge::offer(const uint8_t* candidate, uint32_t now_ms,
                                uint32_t ttl_ms) {
  if (!active_ || candidate == nullptr) return false;
  if (static_cast<uint32_t>(now_ms - issued_ms_) > ttl_ms) {
    clear();
    return false;
  }
  if (std::memcmp(candidate, nonce_, kNonceBytes) != 0) return false;
  clear();
  return true;
}

}  // namespace orcsdr