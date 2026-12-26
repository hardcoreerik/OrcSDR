#pragma once

#include <cstddef>

// How much PSRAM the large optional buffers may take. The ESP32-P4 boards have 32 MB. The ESP32-S31 board (Guition 7") has 16 MB, of which the program
// itself takes 5 MB and the screen 3 MB, and the FT8 decoder needs 4 MB.
namespace orcsdr::memory_budget {

#if ORCSDR_BOARD_GUITION7
inline constexpr size_t kHeardStations = 4096;       // callsigns FT8 remembers, 40 bytes each; a power of two
inline constexpr bool kCopyEverySlot = false;        // FT8 DUMP and SAVE get their copy of a slot (384 KB) only after they first ask for one
inline constexpr bool kOneDecoderAtATime = true;     // FT8/FT4 and JS8 take turns with the memory; a change of mode swaps them
inline constexpr bool kReturnIdleDecoder = true;     // leaving FT8 gives its buffers back; the next visit takes them again
#else
inline constexpr size_t kHeardStations = 16384;
inline constexpr bool kCopyEverySlot = true;
inline constexpr bool kOneDecoderAtATime = false;
inline constexpr bool kReturnIdleDecoder = false;
#endif

}  // namespace orcsdr::memory_budget
