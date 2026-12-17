// Finds an HD Radio signal in the analog FM receiver's own IQ, without
// switching to the HD decoder: a low-rate averaged spectrum of the 2.4 MS/s
// stream. Plain C++ so the host tests can run it.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace orcsdr::hd_detect {

constexpr size_t kBins = 512;               // 4687.5 Hz each at 2.4 MS/s
constexpr float kBinHz = 2400000.0f / kBins;
constexpr unsigned kSegments = 16;          // averaged per result

struct Spectrum {
  float power[kBins];                       // being accumulated
  float db[kBins];                          // last complete average; bin 256 is the tuned frequency
  float window[kBins], cosine[kBins / 2], sine[kBins / 2], re[kBins], im[kBins];
  unsigned segments;
  bool ready, valid;

  void reset() {
    segments = 0;
    valid = false;
    for (size_t i = 0; i < kBins; ++i) power[i] = 0.0f;
  }

  void prepare() {
    for (size_t i = 0; i < kBins; ++i)
      window[i] = 0.5f - 0.5f * std::cos(6.28318531f * float(i) / float(kBins));
    for (size_t i = 0; i < kBins / 2; ++i) {
      cosine[i] = std::cos(6.28318531f * float(i) / float(kBins));
      sine[i] = -std::sin(6.28318531f * float(i) / float(kBins));
    }
    ready = true;
    reset();
  }

  // Adds the first kBins pairs of a CU8 block. True when a new average is in db.
  bool add(const uint8_t* iq, size_t bytes) {
    if (!ready) prepare();
    if (bytes < kBins * 2) return false;
    for (size_t i = 0, j = 0; i < kBins; ++i) {
      re[j] = (float(iq[2 * i]) - 127.5f) * window[i];
      im[j] = (float(iq[2 * i + 1]) - 127.5f) * window[i];
      size_t bit = kBins >> 1;              // bit-reversed counter
      while (j & bit) { j ^= bit; bit >>= 1; }
      j |= bit;
    }
    for (size_t span = 1; span < kBins; span <<= 1) {
      const size_t step = kBins / (2 * span);
      for (size_t start = 0; start < kBins; start += 2 * span)
        for (size_t k = 0; k < span; ++k) {
          const size_t a = start + k, b = a + span;
          const float wr = cosine[k * step], wi = sine[k * step];
          const float tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
          re[b] = re[a] - tr; im[b] = im[a] - ti;
          re[a] += tr; im[a] += ti;
        }
    }
    for (size_t i = 0; i < kBins; ++i) power[i] += re[i] * re[i] + im[i] * im[i];
    if (++segments < kSegments) return false;
    for (size_t i = 0; i < kBins; ++i) {
      const size_t from = (i + kBins / 2) % kBins;
      db[i] = 10.0f * std::log10(power[from] / float(kSegments) + 1.0e-6f);
      power[from] = 0.0f;
    }
    segments = 0;
    valid = true;
    return true;
  }
};

// Mean level of the bins from lo to hi Hz off the tuned frequency, in dB.
inline float band_db(const float* db, float lo, float hi) {
  float sum = 0.0f;
  unsigned count = 0;
  for (size_t i = 0; i < kBins; ++i) {
    const float f = (float(i) - float(kBins / 2)) * kBinHz;
    if (f < lo || f >= hi) continue;
    sum += std::pow(10.0f, db[i] * 0.1f);
    ++count;
  }
  return count ? 10.0f * std::log10(sum / float(count) + 1.0e-12f) : -120.0f;
}

// The digital sidebands of an HD station are two flat shelves about 130-200 kHz
// out. On each side: the shelf stands kStepDb above what lies just beyond it
// (an analog skirt or a neighbour does not end there), and its inner and outer
// halves are level. Both sides must pass. COM17 band survey 2026-12-16: the one
// HD station scored 6.7 and 9.3 dB; no other frequency passed 1.7 on both sides.
constexpr float kStepDb = 4.0f, kSlopeDb = 6.0f;
inline bool looks_like_hd(const float* db) {
  for (const float side : {1.0f, -1.0f}) {
    const auto band = [&](float lo, float hi) {
      return side > 0 ? band_db(db, lo, hi) : band_db(db, -hi, -lo);
    };
    if (band(132e3f, 196e3f) - band(212e3f, 270e3f) < kStepDb) return false;
    if (std::fabs(band(135e3f, 160e3f) - band(165e3f, 190e3f)) > kSlopeDb) return false;
  }
  return true;
}

// Steadies the button: two results in a row to show it, four to hide it.
struct Latch {
  bool shown;
  unsigned against;
  void reset() { shown = false; against = 0; }
  void result(bool hd) {
    if (hd == shown) against = 0;
    else if (++against >= (shown ? 4u : 2u)) { shown = hd; against = 0; }
  }
};

}  // namespace orcsdr::hd_detect
