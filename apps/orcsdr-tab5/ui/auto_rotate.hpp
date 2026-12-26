// Turns the accelerometer reading into a display rotation (square 480x480 panel). Pure logic: host-testable.
#pragma once
#include <cmath>
#include <cstdint>

namespace orcsdr::auto_rotate {

constexpr uint8_t kAutoMode = 4;   // setting values: 0..3 = fixed rotation, 4 = follow the sensor
constexpr uint32_t kSettleMs = 600;   // a new orientation must hold this long

// Gravity in g on the screen axes (x right, y top). Returns -1 while the answer is unclear: lying flat,
// or held near a diagonal.
inline int rotation_for(float x, float y) {
  const float ax = std::fabs(x), ay = std::fabs(y);
  const float major = ax > ay ? ax : ay, minor = ax > ay ? ay : ax;
  if (major < 0.6f || major - minor < 0.3f) return -1;
  if (ay >= ax) return y > 0 ? 0 : 2;
  return x > 0 ? 1 : 3;
}

struct Filter {
  int candidate = -1;
  uint32_t since_ms = 0;
  // True when rotation should change; *out is the new one.
  bool step(float x, float y, uint32_t now_ms, uint8_t current, uint8_t* out) {
    const int next = rotation_for(x, y);
    if (next < 0 || next == current) { candidate = -1; return false; }
    if (next != candidate) { candidate = next; since_ms = now_ms; return false; }
    if (now_ms - since_ms < kSettleMs) return false;
    candidate = -1;
    *out = static_cast<uint8_t>(next);
    return true;
  }
};

}  // namespace orcsdr::auto_rotate
