#pragma once

// What the fake dongle in fake_rtlsdr.cpp was last told, and its unplug switch.

#include <atomic>
#include <cstdint>

namespace fake_rtlsdr {

extern std::atomic<int> bias;
extern std::atomic<int> agc;
extern std::atomic<uint32_t> frequency_hz;
extern std::atomic<uint32_t> sample_rate_sps;
extern std::atomic<bool> unplugged;

// Every byte of a block carries the frequency it was received on, in MHz.
constexpr uint32_t kBlockBytes = 16384;
constexpr int kBlockMs = 10;

}  // namespace fake_rtlsdr
