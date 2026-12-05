#pragma once
// DEVELOPMENT measurement tool, off after every boot: how soon after a retune is the IQ really the new channel's? While on, every
// block that arrives within kWatchMs of a tune request is cut into parts and each part's strongest-tone estimate (frequency,
// purity, power) is kept, whether or not the radio discards the block. With one steady carrier on the cable the frequency shows
// which centre the samples were taken at. It changes nothing the receiver does. Serial: RTL_DV SETTLE ON | OFF | STATUS | DUMP
// (DUMP after OFF). offer() is called by the DSP path; command() by the UI task. The store lives in PSRAM and is never freed.
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#endif

namespace orcsdr::dv_settle_probe {

constexpr size_t kParts = 8;           // per block: 8.5 ms each for a 16384-pair block at 240 kS/s
constexpr size_t kBlocks = 240;        // the first 240 watched blocks after ON; then it stops by itself
constexpr uint32_t kWatchMs = 1200;

struct Tone { int32_t hz; uint16_t purity_pm; int16_t power_db_x10; };

// The mean frequency of cu8 IQ from its lag-one product, with the block mean (the receiver's DC spike) removed. purity is 1000 for
// a single clean tone and near 0 for noise. power is dB over one converter step squared.
inline Tone tone(const uint8_t* cu8, size_t pairs, uint32_t sample_rate) noexcept {
  if (pairs < 2) return {0, 0, -999};
  float mi = 0, mq = 0;
  for (size_t n = 0; n < pairs; ++n) { mi += cu8[2 * n]; mq += cu8[2 * n + 1]; }
  mi /= static_cast<float>(pairs); mq /= static_cast<float>(pairs);
  float re = 0, im = 0, energy = 0;
  float pi = cu8[0] - mi, pq = cu8[1] - mq;
  for (size_t n = 1; n < pairs; ++n) {
    const float i = cu8[2 * n] - mi, q = cu8[2 * n + 1] - mq;
    re += i * pi + q * pq;
    im += q * pi - i * pq;
    energy += i * i + q * q;
    pi = i; pq = q;
  }
  if (energy <= 0) return {0, 0, -999};
  const float hz = std::atan2(im, re) * static_cast<float>(sample_rate) / 6.2831853f;
  float purity = std::sqrt(re * re + im * im) / energy;
  if (purity > 1.0f) purity = 1.0f;
  return {static_cast<int32_t>(std::lround(hz)), static_cast<uint16_t>(std::lround(purity * 1000.0f)),
          static_cast<int16_t>(std::lround(100.0f * std::log10(energy / static_cast<float>(pairs - 1))))};
}

struct Block { uint32_t tune, channel_hz, since_ms, pairs; Tone part[kParts]; };
struct Store { Block block[kBlocks]; };

inline std::atomic<Store*> g_store{nullptr};
inline std::atomic<bool> g_on{false};
inline std::atomic<uint32_t> g_count{0};

// since_ms: from the tune request to this block's arrival. The samples inside were taken earlier than their arrival.
inline void offer(const uint8_t* cu8, size_t bytes, uint32_t sample_rate, uint32_t tune, uint32_t channel_hz, uint32_t since_ms) noexcept {
  if (!g_on.load(std::memory_order_acquire)) return;
  Store* s = g_store.load(std::memory_order_acquire);
  const size_t pairs = bytes / 2, each = pairs / kParts;
  const uint32_t n = g_count.load(std::memory_order_relaxed);
  if (!s || n >= kBlocks || since_ms > kWatchMs || each < 2) return;
  Block& b = s->block[n];
  b.tune = tune; b.channel_hz = channel_hz; b.since_ms = since_ms; b.pairs = static_cast<uint32_t>(pairs);
  for (size_t k = 0; k < kParts; ++k) b.part[k] = tone(cu8 + 2 * k * each, each, sample_rate);
  g_count.store(n + 1, std::memory_order_release);
}

using WriteLine = void (*)(const char*);

inline void command(const char* arg, WriteLine write) noexcept {
  char line[256];
  Store* s = g_store.load(std::memory_order_acquire);
  if (std::strcmp(arg, " ON") == 0) {
    g_on.store(false, std::memory_order_release);
    if (!s) {
#if defined(ESP_PLATFORM)
      void* mem = heap_caps_malloc(sizeof(Store), MALLOC_CAP_SPIRAM);
#else
      void* mem = std::malloc(sizeof(Store));
#endif
      if (!mem) { write("RTL_DV_SETTLE_ERROR no memory"); return; }
      s = new (mem) Store();
      g_store.store(s, std::memory_order_release);
    }
    g_count.store(0, std::memory_order_release);
    g_on.store(true, std::memory_order_release);
  } else if (std::strcmp(arg, " OFF") == 0) {
    g_on.store(false, std::memory_order_release);
  }
  const uint32_t n = g_count.load(std::memory_order_acquire);
  std::snprintf(line, sizeof(line), "RTL_DV_SETTLE enabled=%d blocks=%lu capacity=%u parts=%u bytes=%lu", g_on.load() ? 1 : 0,
                static_cast<unsigned long>(n), static_cast<unsigned>(kBlocks), static_cast<unsigned>(kParts),
                static_cast<unsigned long>(sizeof(Store)));
  write(line);
  if (std::strcmp(arg, " DUMP") != 0 || !s) return;
  if (g_on.load()) { write("RTL_DV_SETTLE_ERROR turn it OFF before DUMP"); return; }
  for (uint32_t i = 0; i < n; ++i) {
    const Block& b = s->block[i];
    int used = std::snprintf(line, sizeof(line), "RTL_DV_SETTLE_B n=%lu tune=%lu hz=%lu since_ms=%lu pairs=%lu p=",
                             static_cast<unsigned long>(i), static_cast<unsigned long>(b.tune), static_cast<unsigned long>(b.channel_hz),
                             static_cast<unsigned long>(b.since_ms), static_cast<unsigned long>(b.pairs));
    for (size_t k = 0; k < kParts && used > 0 && static_cast<size_t>(used) < sizeof(line); ++k)
      used += std::snprintf(line + used, sizeof(line) - used, "%s%ld:%u:%d", k ? "," : "", static_cast<long>(b.part[k].hz),
                            static_cast<unsigned>(b.part[k].purity_pm), static_cast<int>(b.part[k].power_db_x10));
    write(line);
  }
}

}  // namespace orcsdr::dv_settle_probe
