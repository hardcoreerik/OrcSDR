// Host test of the window judge (dv_window_judge.hpp) with the reuse rules and the scanner: which channels it calls quiet, how
// weak or short a signal it still sends to a visit, and how a sweep goes. Synthetic IQ: flat Gaussian noise, 4-level FSK,
// no DC spike, no images. It bounds the logic; it says nothing about a real dongle.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <vector>

#include "dv_scanner.hpp"
#include "dv_window_judge.hpp"
#include "dv_window_reuse.hpp"

namespace judge = orcsdr::dv_judge;
namespace reuse = orcsdr::dv_reuse;
namespace dv = orcsdr::dv;

namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

constexpr double kPi = 3.14159265358979323846;
constexpr size_t kPairs = 16384;                      // one 68 ms block
constexpr uint32_t kCentre = 445087500u, kStep = 12500u;

// offset_hz from the centre; snr_db in 12.5 kHz; burst = a DMR mobile's 27.5 ms in every 60 ms.
struct Carrier { double offset_hz, snr_db; bool burst; };

std::vector<uint8_t> block(std::mt19937& rng, const std::vector<Carrier>& carriers, double sigma = 3.0) {
  std::normal_distribution<double> noise(0.0, sigma);
  std::vector<double> re(kPairs), im(kPairs);
  for (size_t n = 0; n < kPairs; ++n) { re[n] = noise(rng); im[n] = noise(rng); }
  for (const Carrier& c : carriers) {
    const double amp = std::sqrt(2.0 * sigma * sigma * (12500.0 / judge::kRate) * std::pow(10.0, c.snr_db / 10.0));
    double ph = (rng() % 6283) / 1000.0, dev = 648.0;
    const size_t start = rng() % 14400;                // where in the 60 ms frame this block begins
    for (size_t n = 0; n < kPairs; ++n) {
      if (n % 50 == 0) dev = (static_cast<int>(rng() % 4) * 2 - 3) * 648.0;
      ph += 2.0 * kPi * (c.offset_hz + dev) / judge::kRate;
      if (c.burst && (start + n) % 14400 >= 6600) continue;
      re[n] += amp * std::cos(ph); im[n] += amp * std::sin(ph);
    }
  }
  std::vector<uint8_t> out(2 * kPairs);
  const auto q = [](double v) { return static_cast<uint8_t>(std::fmin(255.0, std::fmax(0.0, std::round(127.5 + v)))); };
  for (size_t n = 0; n < kPairs; ++n) { out[2 * n] = q(re[n]); out[2 * n + 1] = q(im[n]); }
  return out;
}

struct Rig {
  std::unique_ptr<orcsdr::dv_survey::Work> work{new orcsdr::dv_survey::Work()};
  judge::Judge j;
  std::mt19937 rng;
  explicit Rig(unsigned seed) : rng(seed) { orcsdr::dv_survey::init(*work); }
  void add(uint32_t window, const std::vector<Carrier>& c, int blocks = 1, uint32_t centre = kCentre) {
    for (int i = 0; i < blocks; ++i) {
      const auto iq = block(rng, c);
      j.add(*work, iq.data(), iq.size(), window, centre, centre - 87500u, kStep);
    }
  }
};

uint32_t at(int offset) { return static_cast<uint32_t>(static_cast<int>(kCentre) + offset); }
const int kOffsets[] = {-87500, -75000, -62500, -50000, -37500, -25000, -12500, 0, 12500, 25000, 37500, 50000, 62500, 75000, 87500};

void rules() {
  Rig r(1);
  r.add(7, {});
  CHECK(!r.j.take_quiet(7, at(25000)));                              // one block is not enough
  r.add(7, {});
  CHECK(!r.j.take_quiet(8, at(25000)));                              // another window
  CHECK(!r.j.take_quiet(7, at(26000)) && !r.j.take_quiet(7, at(100000)));   // off the raster, outside the window
  for (const int off : kOffsets) CHECK(r.j.take_quiet(7, at(off)));  // both sides and the centre channel
  CHECK(!r.j.take_quiet(7, at(25000)));                              // used: needs new IQ
  r.add(7, {});
  CHECK(!r.j.take_quiet(7, at(25000)));
  r.add(7, {});
  CHECK(r.j.take_quiet(7, at(25000)));

  const std::vector<Carrier> three = {{50000, 12, false}, {-25000, 12, false}, {0, 12, false}};
  r.add(9, three, 2);
  CHECK(!r.j.take_quiet(9, at(50000)) && !r.j.take_quiet(9, at(-25000)) && !r.j.take_quiet(9, at(0)));
  for (const int off : {-87500, -62500, 25000, 75000, 87500}) CHECK(r.j.take_quiet(9, at(off)));
  r.add(9, {}, static_cast<int>(judge::kHistory) - 1);
  CHECK(!r.j.take_quiet(9, at(50000)));                              // still remembered
  r.add(9, {});
  CHECK(r.j.take_quiet(9, at(50000)));

  // A window with 12 of its 15 channels occupied, after quiet ones: its own floor is a signal, the remembered one is not.
  std::vector<Carrier> dense;
  for (int i = 0; i < 12; ++i) dense.push_back({static_cast<double>(kOffsets[i]), 15, false});
  r.add(10, dense, 2);
  for (int i = 0; i < 12; ++i) CHECK(!r.j.take_quiet(10, at(kOffsets[i])));
}

// How often a window with one signal on a channel, judged over two blocks, calls that channel quiet; and noise alone.
void sensitivity() {
  std::printf("two blocks per window, 200 windows per row, 14 other channels of noise each\n");
  for (const bool burst : {false, true}) {
    for (const double snr : {0.0, 3.0, 6.0, 9.0, 12.0}) {
      Rig r(100 + static_cast<unsigned>(snr) + (burst ? 50 : 0));
      int visited = 0, false_loud = 0, others = 0;
      constexpr int kTrials = 200;
      r.add(1, {}, 2);
      for (int t = 0; t < kTrials; ++t) {
        const uint32_t w = static_cast<uint32_t>(t + 2);
        r.add(w, {{37500, snr, burst}}, 2);
        visited += r.j.take_quiet(w, at(37500)) ? 0 : 1;
        for (const int off : {-87500, -50000, -12500, 0, 12500, 75000}) { ++others; false_loud += r.j.take_quiet(w, at(off)) ? 0 : 1; }
      }
      std::printf("  %s %4.0f dB in 12.5 kHz: signal sent to a visit %3d %%, empty channels not passed %.1f %%\n", burst ? "DMR-like burst" : "continuous    ",
                  snr, visited * 100 / kTrials, 100.0 * false_loud / others);
      if (snr >= 9.0) CHECK(visited >= kTrials * 99 / 100);
      CHECK(false_loud * 100 <= others * 2);
    }
  }
}

// A rising sweep of 1 MHz of empty spectrum as the app runs it: reuse rules, judge, scanner. Two blocks reach the judge on
// every channel that is really visited.
void sweep() {
  Rig r(7);
  dv::Scanner sc;
  CHECK(!sc.skip_quiet(0));
  CHECK(sc.set_range(445000000u, kStep, 80));
  CHECK(sc.start(1000));
  dv::ScanInputs in;
  in.receiver_ready = true;
  in.rf_quiet = true;
  uint32_t t = 1000, centre = 0, window = 0, tunes = 0, moves = 0;
  while (sc.status().passes == 0 && t < 200000) {
    dv::ScanStep step = sc.service(t, in);
    for (int n = 0; n < 32 && step.tune && r.j.take_quiet(window, step.tune_hz) && sc.skip_quiet(t); ++n) step = sc.service(t, in);
    if (step.tune && sc.status().passes == 0) {       // not the second pass's first tune
      const bool inside = reuse::fits(centre, step.tune_hz);
      if (inside) ++moves;
      else { centre = reuse::centre_above(step.tune_hz, kStep); ++window; ++tunes; }
      sc.retune_result(true, t, inside);
      r.add(window, {}, 2, centre);
    }
    t += 10;
  }
  const dv::ScanStatus s = sc.status();
  std::printf("sweep of 80 empty channels: %u hardware retunes, %u channels listened to, %u passed on the window spectrum\n",
              static_cast<unsigned>(tunes), static_cast<unsigned>(s.visited), static_cast<unsigned>(s.window_skips));
  CHECK(s.passes == 1 && s.visited + s.window_skips == 80);
  CHECK(tunes <= 8 && s.visited <= 2 * tunes && moves + tunes == s.visited);
}
}  // namespace

int main() {
  rules();
  sensitivity();
  sweep();
  std::printf(failures ? "%d failures\n" : "ok\n", failures);
  return failures ? 1 : 0;
}
