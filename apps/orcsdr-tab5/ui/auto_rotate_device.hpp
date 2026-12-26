// Reads the CoreP4X motion sensor for auto_rotate.hpp. UI task only.
#pragma once
#include "auto_rotate.hpp"

namespace orcsdr::auto_rotate {
// Polls at 10 Hz. True when the display should change to *out.
bool poll(uint32_t now_ms, uint8_t current, uint8_t* out);
// Rotation for the boot splash, before settings load: the saved fixed angle, else how the board is held now.
uint8_t boot_rotation(uint8_t saved_mode);
}  // namespace orcsdr::auto_rotate
