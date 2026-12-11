#include "lora_channel_power.hpp"

#include <cmath>

namespace orcsdr::lora_channel::power {
namespace {

constexpr uint32_t kMaxTaps = 16;
// CU8 full-scale complex power, 2 * 127.5^2: the reference of the whole-stream meter (update_signal_power_from_iq).
constexpr double kFullScale = 2.0 * 127.5 * 127.5;

}  // namespace

uint32_t taps_for(uint32_t sample_rate_sps, uint32_t bandwidth_hz) {
  if (sample_rate_sps == 0 || bandwidth_hz == 0) return 1;
  const uint64_t rounded = (static_cast<uint64_t>(sample_rate_sps) * 2u + bandwidth_hz) / (2u * bandwidth_hz);
  if (rounded < 1) return 1;
  return rounded > kMaxTaps ? kMaxTaps : static_cast<uint32_t>(rounded);
}

Sums accumulate_cu8(const uint8_t* iq, size_t bytes, uint32_t taps) {
  Sums out;
  out.taps = taps;
  const size_t samples = bytes / 2;
  if (iq == nullptr || taps == 0 || taps > kMaxTaps || samples < taps) return out;
  // Running window over the last `taps` samples. Each value is at most 128 * taps in magnitude, so int32 holds the window.
  int32_t window_i = 0;
  int32_t window_q = 0;
  for (size_t k = 0; k < samples; ++k) {
    window_i += static_cast<int32_t>(iq[2 * k]) - 128;
    window_q += static_cast<int32_t>(iq[2 * k + 1]) - 128;
    if (k >= taps) {
      window_i -= static_cast<int32_t>(iq[2 * (k - taps)]) - 128;
      window_q -= static_cast<int32_t>(iq[2 * (k - taps) + 1]) - 128;
    }
    if (k + 1 < taps) continue;  // window not full yet
    out.re += window_i;
    out.im += window_q;
    out.sq += static_cast<int64_t>(window_i) * window_i + static_cast<int64_t>(window_q) * window_q;
    ++out.count;
  }
  return out;
}

bool merge(Sums& into, const Sums& add) {
  if (add.count == 0) return true;
  if (into.count != 0 && into.taps != add.taps) return false;
  into.re += add.re;
  into.im += add.im;
  into.sq += add.sq;
  into.count += add.count;
  into.taps = add.taps;
  return true;
}

float dbfs(const Sums& sums) {
  if (sums.count == 0 || sums.taps == 0) return -120.0f;
  const double n = static_cast<double>(sums.count);
  const double mean_re = static_cast<double>(sums.re) / n;
  const double mean_im = static_cast<double>(sums.im) / n;
  // Variance of the filtered output: mean power minus the power of its mean (the DC term).
  double variance = static_cast<double>(sums.sq) / n - (mean_re * mean_re + mean_im * mean_im);
  if (variance < 0.0) variance = 0.0;  // rounding only
  const double taps = static_cast<double>(sums.taps);
  // A boxcar of `taps` samples has DC gain `taps`, so divide by taps^2 to read the channel power, not the filter gain.
  const double normalised = variance / (taps * taps * kFullScale);
  return static_cast<float>(10.0 * std::log10(normalised + 1.0e-12));
}

}  // namespace orcsdr::lora_channel::power
