#pragma once

#include <cstdint>

namespace orcsdr::board_defaults {

// Speaker buffers of 256 frames each. On the ESP32-S31 the sound has gaps with two and none with four or six.
#if ORCSDR_BOARD_GUITION7
inline constexpr uint8_t kSpeakerBuffers = 6;
#else
inline constexpr uint8_t kSpeakerBuffers = 2;
#endif

// First-start display settings. A value the user has saved in Settings always wins.
#if ORCSDR_BOARD_GUITION10 || ORCSDR_BOARD_GUITION7
inline constexpr uint8_t kRotation = 1;     // 3 is upside down on these boards
inline constexpr uint8_t kBrightness = 255;
#else
inline constexpr uint8_t kRotation = 3;
inline constexpr uint8_t kBrightness = 180;
#endif

}  // namespace orcsdr::board_defaults
