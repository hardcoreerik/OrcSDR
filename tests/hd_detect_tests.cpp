#include "../apps/orcsdr-tab5/dsp/hd_detect.hpp"

#include <cassert>
#include <cstdio>
#include <vector>

using namespace orcsdr::hd_detect;

// A spectrum in dB with the given level from lo to hi Hz on each side.
static void shelf(float* db, float lo, float hi, float level, bool upper, bool lower) {
  for (size_t i = 0; i < kBins; ++i) {
    const float f = (float(i) - 256.0f) * kBinHz;
    if ((upper && f >= lo && f < hi) || (lower && f <= -lo && f > -hi)) db[i] = level;
  }
}

int main() {
  float db[kBins];
  const auto floor = [&] { for (float& v : db) v = 10.0f; };

  floor();
  assert(!looks_like_hd(db));                       // noise only
  shelf(db, 0, 110e3f, 50, true, true);
  assert(!looks_like_hd(db));                       // strong analog station, no sidebands
  shelf(db, 129e3f, 199e3f, 22, true, true);
  assert(looks_like_hd(db));                        // the same station with HD
  floor(); shelf(db, 129e3f, 199e3f, 22, true, false);
  assert(!looks_like_hd(db));                       // one side only
  floor(); shelf(db, 100e3f, 300e3f, 30, true, true);
  assert(!looks_like_hd(db));                       // neighbours carry on past the shelf
  floor(); shelf(db, 130e3f, 162e3f, 40, true, true); shelf(db, 162e3f, 199e3f, 22, true, true);
  assert(!looks_like_hd(db));                       // a falling skirt is not flat

  Latch latch;
  latch.reset();
  latch.result(true);  assert(!latch.shown);
  latch.result(false); latch.result(true); assert(!latch.shown);   // not two in a row
  latch.result(true);  assert(latch.shown);
  for (int i = 0; i < 3; ++i) latch.result(false);
  assert(latch.shown);
  latch.result(false); assert(!latch.shown);

  // The spectrum itself: a tone 150 kHz up lands in that bin and nowhere else.
  static Spectrum spectrum;
  std::vector<uint8_t> iq(2 * kBins);
  for (size_t i = 0; i < kBins; ++i) {
    iq[2 * i] = uint8_t(127.5f + 100 * std::cos(6.28318531f * 32 * float(i) / kBins));
    iq[2 * i + 1] = uint8_t(127.5f + 100 * std::sin(6.28318531f * 32 * float(i) / kBins));
  }
  unsigned results = 0;
  for (unsigned n = 0; n < kSegments; ++n) results += spectrum.add(iq.data(), iq.size());
  assert(results == 1 && spectrum.valid);
  size_t best = 0;
  for (size_t i = 1; i < kBins; ++i) if (spectrum.db[i] > spectrum.db[best]) best = i;
  assert(best == 256 + 32 && spectrum.db[best] - spectrum.db[256 - 32] > 40);
  assert(!spectrum.add(iq.data(), 16));             // short block ignored
  puts("PASS HD sideband rule, latch and spectrum");
}
