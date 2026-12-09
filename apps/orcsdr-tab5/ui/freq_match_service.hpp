#pragma once
// "Match frequencies": gathers every source for one frequency and ranks it (core/freq_match.hpp).
// Sources: the built-in FCC list, the public safety data in the `fccdb` flash partition, SD card
// systems and the website builder's SD channel lists. Working memory is PSRAM. Call from the UI loop.

#include <cstdint>

#include "../core/freq_match.hpp"

namespace orcsdr::freq_match_service {

// Searches for freq_hz at the receiver location set in Settings. The report stays valid until the
// next call. nullptr only when there is no memory.
const freq_match::Report* run(uint32_t freq_hz, freq_match::Context context, uint8_t emission = 0,
                              uint16_t nac = 0);

}  // namespace orcsdr::freq_match_service
