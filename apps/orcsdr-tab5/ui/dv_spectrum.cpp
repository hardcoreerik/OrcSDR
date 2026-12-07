#include "dv_spectrum.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

#include <M5Unified.h>
#include <esp_heap_caps.h>

#include "dv_radio.hpp"
#include "rf_analysis.hpp"

namespace orcsdr::dv_spectrum {
namespace {

Frame* g_frame = nullptr;                    // PSRAM
Frame* g_scratch = nullptr;                  // PSRAM: the UI task copies into it first (no new internal-RAM statics)
std::atomic<uint32_t> g_ver{0};              // seqlock: odd while the observer is writing
std::atomic<bool> g_on{false};
std::atomic<uint32_t> g_epoch{0}, g_channel{0};
std::atomic<uint32_t> g_drops{0};
uint32_t g_cfg_channel = 0;                  // DSP task only: the channel the analyser is configured for
int32_t g_cfg_offset = 0;                    // DSP task only: the channel offset the analyser is configured for

int16_t tenths(float db) {
  const float v = std::isfinite(db) ? db * 10.0f : static_cast<float>(kFloorTenths);
  return static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(v)), static_cast<int>(kFloorTenths), 0));
}

void pool(const float* in, uint16_t in_n, int16_t* out) {
  const size_t n = std::max<uint16_t>(in_n, 1);
  for (size_t i = 0; i < kBins; ++i) {
    const size_t first = i * n / kBins;
    const size_t last = std::max(first + 1, (i + 1) * n / kBins);
    float best = -160.0f;
    for (size_t k = first; k < last && k < n; ++k) best = std::max(best, in[k]);
    out[i] = tenths(best);
  }
}

// Runs on the rf_analysis worker (core 1, priority just above idle): reduce the 1024-bin snapshot to the small Frame the UI reads.
void observer(const rf_analysis::Snapshot& s, const uint8_t*, size_t) {
  Frame* f = g_frame;
  if (!f || !g_on.load(std::memory_order_relaxed)) return;
  const uint32_t v = g_ver.load(std::memory_order_relaxed);
  g_ver.store(v + 1, std::memory_order_release);            // odd: writing
  f->seq = f->seq + 1;
  f->epoch = g_epoch.load(std::memory_order_relaxed);
  f->channel_hz = g_channel.load(std::memory_order_relaxed);
  f->center_hz = s.center_hz;
  f->span_hz = s.span_hz;
  f->t_ms = millis();
  g_drops.store(s.input_drops, std::memory_order_relaxed);
  f->fft_size = s.fft_size;
  f->rbw_hz = static_cast<uint16_t>(std::min(65535.0f, s.rbw_hz));
  pool(s.live, s.bins, f->live);
  pool(s.average, s.bins, f->avg);
  pool(s.peak, s.bins, f->peak);
  f->noise_tenths = tenths(s.noise);
  f->strongest_tenths = tenths(s.strongest);
  f->strongest_offset_hz = static_cast<int32_t>(s.strongest_offset_hz);
  f->clip_permille = static_cast<uint16_t>(std::clamp(s.clipping_percent * 10.0f, 0.0f, 1000.0f));
  f->dc_i_milli = static_cast<int16_t>(std::clamp(s.dc_i * 1000.0f, -1000.0f, 1000.0f));
  f->dc_q_milli = static_cast<int16_t>(std::clamp(s.dc_q * 1000.0f, -1000.0f, 1000.0f));
  const size_t n = std::min<size_t>(kIq, s.iq_count);
  for (size_t i = 0; i < n; ++i) {
    f->iq_i[i] = static_cast<int8_t>(std::clamp(s.iq_i[i] * 127.0f, -127.0f, 127.0f));
    f->iq_q[i] = static_cast<int8_t>(std::clamp(s.iq_q[i] * 127.0f, -127.0f, 127.0f));
  }
  f->iq_count = static_cast<uint16_t>(n);
  g_ver.store(v + 2, std::memory_order_release);            // even: stable
}

void configure(uint32_t channel_hz) {
  rf_analysis::Config c{};
  c.center_hz = static_cast<uint32_t>(static_cast<int64_t>(channel_hz) - dv_radio::channel_offset_hz());
  c.span_hz = dv_radio::kStreamRate;
  c.sample_rate_sps = dv_radio::kStreamRate;
  c.fft_size = 512;                    // 512 points: 2.1 ms of IQ, RBW about 700 Hz, half the work of 1024 on a core the decoder front end shares
  c.interval_ms = 50;                  // about 20 frames a second: bounded work (512-point FFT), smooth enough for a scrolling waterfall
  c.dc_guard_bins = 3;
  c.measurement_bandwidth_hz = 0;
  rf_analysis::set_config(c);
}

}  // namespace

bool start() {
  if (!g_frame) g_frame = static_cast<Frame*>(heap_caps_calloc(1, sizeof(Frame), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_scratch) g_scratch = static_cast<Frame*>(heap_caps_calloc(1, sizeof(Frame), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_frame || !g_scratch) return false;
  return rf_analysis::initialize();
}

void set_active(bool on) {
  if (on == g_on.load(std::memory_order_acquire)) return;
  if (on) {
    if (!start()) return;
    g_cfg_channel = 0;                                       // reconfigure for the current channel on the next block
    rf_analysis::clear_average();
    rf_analysis::clear_peak();
    rf_analysis::set_observer(observer);
    rf_analysis::set_enabled(true);
    g_on.store(true, std::memory_order_release);
  } else {
    g_on.store(false, std::memory_order_release);
    rf_analysis::set_enabled(false);
    rf_analysis::set_observer(nullptr);
  }
}

bool active() { return g_on.load(std::memory_order_acquire); }

void stop() { set_active(false); }

void tap(const uint8_t* cu8, size_t bytes, uint32_t epoch, uint32_t channel_hz) {
  if (!g_on.load(std::memory_order_relaxed) || !cu8 || bytes < 512) return;
  const int32_t off = dv_radio::channel_offset_hz();
  if (channel_hz != g_cfg_channel || off != g_cfg_offset) {   // a retune or window-offset change: point the analyser at the new centre
    configure(channel_hz);
    g_cfg_channel = channel_hz;
    g_cfg_offset = off;
  }
  g_epoch.store(epoch, std::memory_order_relaxed);
  g_channel.store(channel_hz, std::memory_order_relaxed);
  rf_analysis::offer_iq(cu8, bytes);          // non-blocking: a busy analyser drops the block and counts it
}

bool read(Frame* out) {
  if (!out || !g_frame || !g_scratch) return false;
  for (int attempt = 0; attempt < 4; ++attempt) {
    const uint32_t v1 = g_ver.load(std::memory_order_acquire);
    if (v1 & 1u) continue;
    if (g_frame->seq == 0) return false;
    std::memcpy(g_scratch, g_frame, sizeof(Frame));           // UI task only: a torn copy never reaches the caller's last good frame
    std::atomic_thread_fence(std::memory_order_acquire);
    if (g_ver.load(std::memory_order_acquire) == v1) { std::memcpy(out, g_scratch, sizeof(Frame)); return true; }
  }
  return false;
}

uint32_t input_drops() { return g_drops.load(std::memory_order_relaxed); }

}  // namespace orcsdr::dv_spectrum
