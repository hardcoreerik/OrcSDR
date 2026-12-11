// Host test for the LoRa survey's band-limited channel power (ui/lora_channel_power.cpp).
// Build and run from the worktree root in one line:
//   g++ -std=c++17 -Wall -Wextra -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/lora_channel_power_host_test.cpp apps/orcsdr-tab5/ui/lora_channel_power.cpp -o lora_channel_power_host_test && ./lora_channel_power_host_test
#include "lora_channel_power.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <vector>

using orcsdr::lora_channel::power::Sums;
using orcsdr::lora_channel::power::accumulate_cu8;
using orcsdr::lora_channel::power::dbfs;
using orcsdr::lora_channel::power::merge;
using orcsdr::lora_channel::power::taps_for;

namespace {

constexpr uint32_t kRate = 960000;
constexpr uint32_t kBandwidth = 250000;
constexpr double kPi = 3.14159265358979323846;

// CU8 complex tone: I = 128 + A cos, Q = 128 + A sin, at frequency f relative to the stream centre.
std::vector<uint8_t> tone(double f_hz, double amplitude, size_t samples, double dc = 0.0) {
  std::vector<uint8_t> out(samples * 2);
  for (size_t n = 0; n < samples; ++n) {
    const double phase = 2.0 * kPi * f_hz * static_cast<double>(n) / kRate;
    out[2 * n] = static_cast<uint8_t>(std::lround(128.0 + dc + amplitude * std::cos(phase)));
    out[2 * n + 1] = static_cast<uint8_t>(std::lround(128.0 + dc + amplitude * std::sin(phase)));
  }
  return out;
}

float reading(const std::vector<uint8_t>& iq, uint32_t taps) {
  return dbfs(accumulate_cu8(iq.data(), iq.size(), taps));
}

}  // namespace

int main() {
  // Tap count: 960 kS/s over 250 kHz gives 4 taps, first null at 240 kHz.
  assert(taps_for(kRate, kBandwidth) == 4);
  assert(taps_for(kBandwidth, kBandwidth) == 1);
  assert(taps_for(0, kBandwidth) == 1);
  assert(taps_for(kRate, 0) == 1);
  assert(taps_for(100 * kRate, 1) == 16);  // clamped

  const uint32_t taps = taps_for(kRate, kBandwidth);
  const size_t samples = 16384;

  // Null inputs and short blocks give no outputs and the floor reading.
  assert(accumulate_cu8(nullptr, 100, taps).count == 0);
  assert(accumulate_cu8(tone(0, 0, 2).data(), 4, taps).count == 0);  // 2 samples < 4 taps
  assert(dbfs(Sums{}) == -120.0f);

  // Constant (DC) input: the tuner spur. After the mean is removed nothing remains.
  std::vector<uint8_t> dc(samples * 2, 150);
  const float dc_reading = reading(dc, taps);
  assert(dc_reading < -100.0f);
  std::printf("dc-only reading %.1f dBFS\n", static_cast<double>(dc_reading));

  // A tone inside the channel (50 kHz off centre) against one at the neighbour's centre (250 kHz off): the neighbour sits in the
  // boxcar's first null, so the in-channel tone must read at least 20 dB higher. Analytic gap is about 26 dB.
  const float in_channel = reading(tone(50000.0, 100.0, samples), taps);
  const float neighbour = reading(tone(250000.0, 100.0, samples), taps);
  std::printf("in-channel %.2f dBFS, neighbour %.2f dBFS\n", static_cast<double>(in_channel), static_cast<double>(neighbour));
  assert(in_channel - neighbour >= 20.0f);

  // Absolute level: boxcar power gain at 50 kHz is |H|^2 = 0.872 (|H| = 0.9337), so the reading is 10 log10(0.872 * 100^2 / 32512.5).
  const double expected = 10.0 * std::log10(0.872 * 100.0 * 100.0 / (2.0 * 127.5 * 127.5));
  assert(std::fabs(static_cast<double>(in_channel) - expected) < 0.5);

  // Splitting a stream into blocks and merging the sums gives the same reading within the block-edge outputs (taps - 1 per block).
  const std::vector<uint8_t> whole = tone(50000.0, 100.0, samples);
  const std::vector<uint8_t> first(whole.begin(), whole.begin() + samples);       // first half of the samples
  const std::vector<uint8_t> second(whole.begin() + samples, whole.end());        // second half
  Sums merged;
  assert(merge(merged, accumulate_cu8(first.data(), first.size(), taps)));
  assert(merge(merged, accumulate_cu8(second.data(), second.size(), taps)));
  assert(std::fabs(static_cast<double>(dbfs(merged)) - static_cast<double>(in_channel)) < 0.05);

  // Mismatched boxcar lengths are refused and leave the sums alone.
  Sums other = accumulate_cu8(whole.data(), whole.size(), 2);
  const Sums before = merged;
  assert(!merge(merged, other));
  assert(merged.count == before.count && merged.re == before.re && merged.sq == before.sq);

  std::printf("lora_channel_power host test ok\n");
  return 0;
}
