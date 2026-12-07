#pragma once
// DEVELOPMENT measurement tool, off after every boot: on the first processed block of each visit, run the neighbour-channel
// judgement (dv_window_sense.hpp) beside the radio's own level, time it, and keep the last visits for a serial dump.
// It changes nothing the scanner does. Serial: RTL_DV WINDOW ON | OFF | STATUS | DUMP.
// offer() is called by the DSP path; command() by the UI task. The buffers live in PSRAM and are never freed once made.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "dv_window_sense.hpp"
#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#include "esp_timer.h"
#endif

namespace orcsdr::dv_window_probe {

constexpr size_t kKept = 128;
struct Visit { uint32_t hz, level_micro, us; int32_t margin_x10; };
struct Store {
  dv_survey::Work work;
  Visit visits[kKept];
  uint32_t count = 0, us_max = 0, us_min = 0xffffffffu, no_margin = 0;
  uint64_t us_total = 0;
  uint32_t last_tune = 0;
};

inline std::atomic<Store*> g_store{nullptr};
inline std::atomic<bool> g_on{false};

inline uint32_t clock_us() noexcept {
#if defined(ESP_PLATFORM)
  return static_cast<uint32_t>(esp_timer_get_time());
#else
  return 0;
#endif
}

// cu8 must hold at least one survey window (16 KB); the channel sits offset_hz above the tuned centre.
inline void offer(const uint8_t* cu8, size_t bytes, uint32_t tune, uint32_t channel_hz, float level, int32_t offset_hz) noexcept {
  if (!g_on.load(std::memory_order_acquire)) return;
  Store* s = g_store.load(std::memory_order_acquire);
  constexpr size_t kNeed = dv_survey::kFrames * dv_survey::kFft * 2;
  if (!s || tune == s->last_tune || bytes < kNeed) return;
  s->last_tune = tune;
  const uint32_t t0 = clock_us();
  std::memcpy(s->work.cap, cu8, kNeed);
  float margin = 0;
  const bool ok = dv_window::own_margin_db(s->work, offset_hz, margin);
  const uint32_t us = clock_us() - t0;
  if (!ok) { ++s->no_margin; return; }
  s->visits[s->count % kKept] = {channel_hz, static_cast<uint32_t>(level * 1000000.0f), us, static_cast<int32_t>(margin * 10.0f)};
  ++s->count;
  s->us_total += us;
  if (us > s->us_max) s->us_max = us;
  if (us < s->us_min) s->us_min = us;
}

using WriteLine = void (*)(const char*);

inline void command(const char* arg, WriteLine write) noexcept {
  char line[200];
  Store* s = g_store.load(std::memory_order_acquire);
  if (std::strcmp(arg, " ON") == 0) {
    g_on.store(false, std::memory_order_release);
    if (!s) {
#if defined(ESP_PLATFORM)
      void* mem = heap_caps_malloc(sizeof(Store), MALLOC_CAP_SPIRAM);
#else
      void* mem = std::malloc(sizeof(Store));
#endif
      if (!mem) { write("RTL_DV_WINDOW_ERROR no memory"); return; }
      s = new (mem) Store();
      dv_survey::init(s->work);
      g_store.store(s, std::memory_order_release);
    }
    s->count = s->us_max = s->no_margin = s->last_tune = 0;
    s->us_min = 0xffffffffu;
    s->us_total = 0;
    g_on.store(true, std::memory_order_release);
  } else if (std::strcmp(arg, " OFF") == 0) {
    g_on.store(false, std::memory_order_release);
  }
  std::snprintf(line, sizeof(line), "RTL_DV_WINDOW enabled=%d visits=%lu us_avg=%lu us_min=%lu us_max=%lu no_margin=%lu bytes=%lu",
                g_on.load() ? 1 : 0, static_cast<unsigned long>(s ? s->count : 0),
                static_cast<unsigned long>(s && s->count ? s->us_total / s->count : 0),
                static_cast<unsigned long>(s && s->count ? s->us_min : 0), static_cast<unsigned long>(s ? s->us_max : 0),
                static_cast<unsigned long>(s ? s->no_margin : 0), static_cast<unsigned long>(sizeof(Store)));
  write(line);
  if (std::strcmp(arg, " DUMP") == 0 && s) {
    const uint32_t n = s->count, first = n > kKept ? n - kKept : 0;
    for (uint32_t i = first; i < n; ++i) {
      const Visit v = s->visits[i % kKept];
      std::snprintf(line, sizeof(line), "RTL_DV_WINDOW_V n=%lu hz=%lu level_micro=%lu margin_x10=%ld us=%lu", static_cast<unsigned long>(i),
                    static_cast<unsigned long>(v.hz), static_cast<unsigned long>(v.level_micro), static_cast<long>(v.margin_x10),
                    static_cast<unsigned long>(v.us));
      write(line);
    }
  }
}

}  // namespace orcsdr::dv_window_probe
