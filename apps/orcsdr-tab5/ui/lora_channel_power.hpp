#pragma once
// Band-limited power of one LoRa channel from a CU8 IQ stream. Integer sums and no ESP-IDF includes, so the host tests build it.
//
// The survey tunes the stream's centre to the channel centre, so the channel is the band around DC. A boxcar of `taps` consecutive
// samples has its first null at sample_rate / taps; taps = round(sample_rate / 250 kHz) puts that null on the channel edge
// (4 taps at 960 kS/s: null at 240 kHz). Neighbouring channels, centred 250 kHz away, fall in that null. The mean of the filtered
// output is removed, so the tuner's DC spur (the same in every span) does not dominate the reading.
#include <cstddef>
#include <cstdint>

namespace orcsdr::lora_channel::power {

struct Sums {
  int64_t re = 0;          // sum of the filtered I values
  int64_t im = 0;          // sum of the filtered Q values
  int64_t sq = 0;          // sum of the filtered |y|^2
  uint32_t count = 0;      // filtered outputs included
  uint32_t taps = 0;       // boxcar length the sums were made with
};

// round(sample_rate / bandwidth), clamped to 1..16.
uint32_t taps_for(uint32_t sample_rate_sps, uint32_t bandwidth_hz);

// Sums over one CU8 block (I, Q bytes; the zero point is 128). Only outputs with a full window are counted, so a block stands alone.
Sums accumulate_cu8(const uint8_t* iq, size_t bytes, uint32_t taps);

// Adds `add` to `into`. Returns false, leaving `into` alone, when the boxcar lengths differ.
bool merge(Sums& into, const Sums& add);

// Variance of the filtered output (its mean removed), divided by taps^2 so the boxcar's DC gain is not counted, and referred to the
// CU8 full-scale complex power 2 * 127.5^2 (the whole-stream meter's reference). A tone in the channel reads its power relative to
// full scale. The reading is relative: a span holding only noise reads lower than the whole-stream meter by about 10 log10(taps),
// and every span uses the same taps, so spans compare fairly. Returns -120 when there are no outputs.
float dbfs(const Sums& sums);

}  // namespace orcsdr::lora_channel::power
