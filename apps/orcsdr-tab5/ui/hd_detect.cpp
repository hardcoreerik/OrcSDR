#include "hd_detect.hpp"

#include <atomic>
#include <cstring>

#if __has_include("esp_attr.h")
#include "esp_attr.h"
#else
#define EXT_RAM_BSS_ATTR
#endif
#include "../dsp/hd_detect.hpp"

namespace orcsdr::hd_detect {
namespace {

constexpr unsigned kEvery = 8;   // one block in eight: a result about every 0.9 s
EXT_RAM_BSS_ATTR Spectrum g_spectrum;
Latch g_latch;
std::atomic<bool> g_seen{false};
uint32_t g_hz = 0;
unsigned g_block = 0;

}  // namespace

void feed(const uint8_t* iq, size_t bytes, uint32_t hz) {
  if (hz != g_hz) {
    g_hz = hz;
    g_spectrum.reset();
    g_latch.reset();
    g_seen.store(false);
  }
  if (++g_block % kEvery) return;
  if (!g_spectrum.add(iq, bytes)) return;
  g_latch.result(looks_like_hd(g_spectrum.db));
  g_seen.store(g_latch.shown);
}

bool seen() {
  return g_seen.load();
}

bool spectrum(float* db) {
  if (!g_spectrum.valid) return false;
  std::memcpy(db, g_spectrum.db, sizeof(g_spectrum.db));   // a torn read only blurs one diagnostic line
  return true;
}

}  // namespace orcsdr::hd_detect
