#pragma once

#include <cstdint>

// First-start display settings. A value the user has saved in Settings always wins.
namespace orcsdr::board_defaults {

#if ORCSDR_BOARD_GUITION10
inline constexpr uint8_t kRotation = 1;     // 3 is upside down on this board
inline constexpr uint8_t kBrightness = 255;
#else
inline constexpr uint8_t kRotation = 3;
inline constexpr uint8_t kBrightness = 180;
#endif

}  // namespace orcsdr::board_defaults
