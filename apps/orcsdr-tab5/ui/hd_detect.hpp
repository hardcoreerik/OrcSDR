// The HD signal indicator's view of the FM receiver (dsp/hd_detect.hpp).
#pragma once
#include <cstddef>
#include <cstdint>

namespace orcsdr::hd_detect {

// DSP task: one analog FM IQ block at 2.4 MS/s, tuned to hz.
void feed(const uint8_t* iq, size_t bytes, uint32_t hz);
// True when the last average looks like an HD signal is present.
bool seen();
// Last averaged spectrum in dB (512 bins, bin 256 = tuned); false until one exists.
bool spectrum(float* db);

}  // namespace orcsdr::hd_detect
