// Reads the CoreP4X motion sensor for auto_rotate.hpp. UI task only.
#pragma once
#include "auto_rotate.hpp"

namespace orcsdr::auto_rotate {
// Polls at 10 Hz. True when the display should change to *out.
bool poll(uint32_t now_ms, uint8_t current, uint8_t* out);
}  // namespace orcsdr::auto_rotate
