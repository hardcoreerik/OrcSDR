#pragma once
// Judges every raster channel of the running 240 kS/s window from one spectrum per IQ block, so a range sweep can pass a
// quiet channel without listening to it on its own. Pure logic over the survey's FFT (dv_survey.hpp); no radio.
//
// "Quiet" is only ever said about a channel that stayed below the margin in each of the last kHistory blocks of this window
// (at least kMinBlocks of them), against a floor taken from the window itself and held down by quieter windows seen before,
// so a mostly occupied window cannot hide its own channels. Anything else is visited as before. A quiet verdict is used
// once per kMinBlocks of new IQ, so one old spectrum can never count as evaluating a channel twice.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "dv_survey.hpp"
#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#include "esp_timer.h"
#else
#include <cstdlib>
#endif
#include <new>

namespace orcsdr::dv_judge {

constexpr uint32_t kRate = 240000;
constexpr int32_t kReachHz = 90000;        // the usable half window, as dv_window_reuse.hpp
constexpr int32_t kDcSkipHz = 600;         // bins this close to the tuned centre are the tuner's spike and are left out
constexpr float kMarginDb = 5.0f;          // above the floor: not quiet
constexpr float kPeakBackOffDb = 4.0f;     // peak-hold counts, this much down: a TDMA burst fills only part of a block
constexpr float kFloorSlackDb = 3.0f;      // a window floor may sit this far above the remembered one
constexpr float kFloorRiseDb = 0.05f;      // and the remembered floor follows a rise this much per 68 ms block
constexpr uint32_t kBandJumpHz = 10000000; // a move farther than this forgets the remembered floor
constexpr size_t kMaxChannels = 40;
constexpr uint32_t kMinBlocks = 2, kHistory = 6;
constexpr size_t kBlockFrames = 8;         // frames per block, spread over the whole block
constexpr size_t kMinBytes = kBlockFrames * dv_survey::kFft * 2;

// Offsets from the tuned centre of the raster channels inside the window: first_hz is any channel of the raster.
struct Raster {
  int32_t first = 0;
  uint32_t step = 0;
  size_t count = 0;
};
inline Raster raster(uint32_t centre_hz, uint32_t channel_hz, uint32_t step_hz) noexcept {
  Raster r;
  if (step_hz == 0) return r;
  const int64_t off = static_cast<int64_t>(channel_hz) - static_cast<int64_t>(centre_hz);
  if (off < -kReachHz || off > kReachHz) return r;
  const int64_t first = off - (off + kReachHz) / static_cast<int64_t>(step_hz) * static_cast<int64_t>(step_hz);
  r.first = static_cast<int32_t>(first);
  r.step = step_hz;
  const size_t n = static_cast<size_t>((kReachHz - first) / static_cast<int64_t>(step_hz)) + 1u;
  r.count = n > kMaxChannels ? 0 : n;      // a raster too fine to hold is not judged at all
  return r;
}

// Power (dB, relative) of the band of width_hz at offset_hz, from the averaged and peak-hold spectra, DC bins left out.
inline float band_db(const dv_survey::Work& w, int32_t offset_hz, uint32_t width_hz) noexcept {
  constexpr double kBin = static_cast<double>(kRate) / dv_survey::kFft;
  constexpr long kMid = dv_survey::kFft / 2, kDcBins = static_cast<long>(kDcSkipHz / kBin);
  const long lo = static_cast<long>(std::ceil((offset_hz - width_hz / 2.0) / kBin)) + kMid;
  const long hi = static_cast<long>(std::floor((offset_hz + width_hz / 2.0) / kBin)) + kMid;
  double sum = 0, peak = 0;
  long n = 0;
  for (long k = lo < 1 ? 1 : lo; k <= hi && k <= static_cast<long>(dv_survey::kFft) - 2; ++k) {
    if (k >= kMid - kDcBins && k <= kMid + kDcBins) continue;
    sum += w.pw[k];
    peak += w.pw_peak[k];
    ++n;
  }
  if (n == 0) return -200.0f;
  const float avg = 10.0f * std::log10(static_cast<float>(sum / n) + 1e-12f);
  const float pk = 10.0f * std::log10(static_cast<float>(peak / n) + 1e-12f) - kPeakBackOffDb;
  return pk > avg ? pk : avg;
}

// Owned by the DSP path (add) and read by the UI task (take_quiet) through a sequence count.
class Judge {
 public:
  // One block of the window `window` (a number that changes with every hardware retune). Needs kMinBytes of cu8.
  void add(dv_survey::Work& w, const uint8_t* cu8, size_t bytes, uint32_t window, uint32_t centre_hz, uint32_t channel_hz,
           uint32_t step_hz) noexcept {
    if (!cu8 || bytes < kMinBytes) return;
    const Raster r = raster(centre_hz, channel_hz, step_hz);
    if (r.count < 4) return;
    const size_t frame_bytes = dv_survey::kFft * 2, frames = bytes / frame_bytes, stride = frames / kBlockFrames;
    for (size_t f = 0; f < kBlockFrames; ++f) std::memcpy(w.cap + f * frame_bytes, cu8 + f * stride * frame_bytes, frame_bytes);
    dv_survey::analyze(w, kBlockFrames);
    const uint32_t width = step_hz > 12500u ? 12500u : step_hz < 6250u ? 6250u : step_hz;
    float level[kMaxChannels], sorted[kMaxChannels];
    for (size_t i = 0; i < r.count; ++i) level[i] = band_db(w, r.first + static_cast<int32_t>(i * r.step), width);
    std::copy_n(level, r.count, sorted);
    std::sort(sorted, sorted + r.count);
    const float own = sorted[r.count / 4];
    if (!have_floor_ || own < floor_db_ || (centre_hz > centre_ ? centre_hz - centre_ : centre_ - centre_hz) > kBandJumpHz) floor_db_ = own;
    else floor_db_ = std::min(own, floor_db_ + kFloorRiseDb);
    have_floor_ = true;
    const float floor_db = std::min(own, floor_db_ + kFloorSlackDb);
    seq_.fetch_add(1, std::memory_order_acq_rel);
    if (window != window_ || r.first != raster_.first || r.step != raster_.step || r.count != raster_.count) {
      window_ = window;
      centre_ = centre_hz;
      raster_ = r;
      blocks_ = 0;
      for (size_t i = 0; i < kMaxChannels; ++i) { loud_[i] = 0; taken_[i].store(0, std::memory_order_relaxed); }
    }
    ++blocks_;
    for (size_t i = 0; i < r.count; ++i)
      loud_[i] = static_cast<uint8_t>(((loud_[i] << 1) | (level[i] - floor_db >= kMarginDb ? 1 : 0)) & ((1u << kHistory) - 1u));
    seq_.fetch_add(1, std::memory_order_acq_rel);
    total_blocks_.fetch_add(1, std::memory_order_relaxed);
  }

  // UI task: may the sweep pass this channel without visiting it? True at most once per kMinBlocks of new IQ. `window` must
  // be the one the receiver is on now.
  bool take_quiet(uint32_t window, uint32_t channel_hz) noexcept {
    for (int attempt = 0; attempt < 3; ++attempt) {
      const uint32_t a = seq_.load(std::memory_order_acquire);
      if (a & 1u) continue;
      const uint32_t win = window_, centre = centre_, blocks = blocks_;
      const Raster r = raster_;
      const int64_t rel = static_cast<int64_t>(channel_hz) - static_cast<int64_t>(centre) - r.first;
      size_t i = kMaxChannels;
      if (r.step && rel >= 0 && rel % static_cast<int64_t>(r.step) == 0 && static_cast<size_t>(rel / r.step) < r.count)
        i = static_cast<size_t>(rel / r.step);
      const uint8_t loud = i < kMaxChannels ? loud_[i] : 0xff;
      if (seq_.load(std::memory_order_acquire) != a) continue;
      if (win != window || i >= kMaxChannels || blocks < kMinBlocks || loud != 0) return false;
      if (blocks - taken_[i].load(std::memory_order_relaxed) < kMinBlocks) return false;
      taken_[i].store(blocks, std::memory_order_relaxed);
      return true;
    }
    return false;
  }

  uint32_t blocks() const noexcept { return total_blocks_.load(std::memory_order_relaxed); }
  void reset() noexcept { window_ = 0; blocks_ = 0; raster_ = {}; have_floor_ = false; total_blocks_ = 0; }   // not while add() runs

 private:
  std::atomic<uint32_t> seq_{0}, total_blocks_{0};
  uint32_t window_ = 0, centre_ = 0, blocks_ = 0;
  Raster raster_{};
  uint8_t loud_[kMaxChannels]{};
  std::atomic<uint32_t> taken_[kMaxChannels]{};
  float floor_db_ = 0;
  bool have_floor_ = false;
};

// The one judge the receiver feeds. Its memory (PSRAM) is made on first use and never freed.
struct Live {
  dv_survey::Work work;
  Judge judge;
  uint32_t us_max = 0;
  uint64_t us_total = 0;
};
inline std::atomic<Live*> g_live{nullptr};
inline std::atomic<bool> g_on{false};

// UI task. False = no memory (stays off).
inline bool set(bool on) noexcept {
  g_on.store(false, std::memory_order_release);
  if (!on) return true;
  Live* l = g_live.load(std::memory_order_acquire);
  if (!l) {
#if defined(ESP_PLATFORM)
    void* mem = heap_caps_malloc(sizeof(Live), MALLOC_CAP_SPIRAM);
#else
    void* mem = std::malloc(sizeof(Live));
#endif
    if (!mem) return false;
    l = new (mem) Live();
    dv_survey::init(l->work);
    g_live.store(l, std::memory_order_release);
  }
  g_on.store(true, std::memory_order_release);
  return true;
}
inline bool on() noexcept { return g_on.load(std::memory_order_acquire); }

// DSP task: one live block of window `window`; step_hz 0 = this channel is not part of a sweep.
inline void offer(const uint8_t* cu8, size_t bytes, uint32_t window, uint32_t centre_hz, uint32_t channel_hz, uint32_t step_hz) noexcept {
  if (!on() || step_hz == 0 || centre_hz == 0) return;
  Live* l = g_live.load(std::memory_order_acquire);
  if (!l) return;
#if defined(ESP_PLATFORM)
  const int64_t t0 = esp_timer_get_time();
#endif
  l->judge.add(l->work, cu8, bytes, window, centre_hz, channel_hz, step_hz);
#if defined(ESP_PLATFORM)
  const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - t0);
  l->us_total += us;
  if (us > l->us_max) l->us_max = us;
#endif
}
inline bool take_quiet(uint32_t window, uint32_t channel_hz) noexcept {
  Live* l = g_live.load(std::memory_order_acquire);
  return on() && l && l->judge.take_quiet(window, channel_hz);
}
inline uint32_t blocks() noexcept { Live* l = g_live.load(std::memory_order_acquire); return l ? l->judge.blocks() : 0; }
inline uint32_t us_avg() noexcept { Live* l = g_live.load(std::memory_order_acquire); return l && l->judge.blocks() ? static_cast<uint32_t>(l->us_total / l->judge.blocks()) : 0; }
inline uint32_t us_max() noexcept { Live* l = g_live.load(std::memory_order_acquire); return l ? l->us_max : 0; }

}  // namespace orcsdr::dv_judge
