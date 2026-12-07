// Measures the neighbour-channel sensing prototype (dv_window_sense.hpp) against the sweep's current quiet rule
// (dv_rf_quiet.hpp over the production channelizer) on IDENTICAL synthetic IQ. Synthetic: flat Gaussian noise, ideal
// filters, no DC spike, no images. It bounds the algorithm; it says nothing about a real dongle.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <vector>

#include "dv_channelizer.hpp"
#include "dv_rf_quiet.hpp"
#include "dv_window_sense.hpp"

using namespace orcsdr;

#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr uint32_t kStart = 460000000u, kStep = 12500u;
constexpr size_t kPairs = dv_survey::kFrames * dv_survey::kFft;   // one 34 ms block: what both rules are given
constexpr float kMarginDb = 7.0f;                                 // the wideband survey's default

struct Carrier { double offset_hz, snr_db; };                     // SNR in 12.5 kHz

// 4-level FSK at 4800 symbols/s (+-1944 / +-648 Hz) in noise of `sigma` LSB per component, as CU8.
std::vector<uint8_t> make_iq(std::mt19937& rng, double sigma, const std::vector<Carrier>& carriers) {
  std::normal_distribution<double> noise(0.0, sigma);
  std::vector<double> re(kPairs), im(kPairs);
  for (size_t n = 0; n < kPairs; ++n) { re[n] = noise(rng); im[n] = noise(rng); }
  for (const Carrier& c : carriers) {
    const double amp = std::sqrt(2.0 * sigma * sigma * (12500.0 / dv_window::kRate) * std::pow(10.0, c.snr_db / 10.0));
    double ph = (rng() % 6283) / 1000.0, dev = 648.0;
    for (size_t n = 0; n < kPairs; ++n) {
      if (n % 50 == 0) dev = (static_cast<int>(rng() % 4) * 2 - 3) * 648.0;
      ph += 2.0 * kPi * (c.offset_hz + dev) / dv_window::kRate;
      re[n] += amp * std::cos(ph); im[n] += amp * std::sin(ph);
    }
  }
  std::vector<uint8_t> out(2 * kPairs);
  const auto q = [](double v) { return static_cast<uint8_t>(std::fmin(255.0, std::fmax(0.0, std::round(127.5 + v)))); };
  for (size_t n = 0; n < kPairs; ++n) { out[2 * n] = q(re[n]); out[2 * n + 1] = q(im[n]); }
  return out;
}

uint32_t channel_level_micro(const std::vector<uint8_t>& cu8) {
  dv::Channelizer ch;
  std::vector<dv::Iq48> out(kPairs / 5 + 2);
  (void)ch.process_cu8(cu8.data(), kPairs, out.data(), out.size());
  return static_cast<uint32_t>(ch.take_level() * 1000000.0f);
}

bool current_rule_quiet(dv::RfQuiet& judge, uint32_t level, uint32_t visit) {
  dv::ScanStatus s; s.state = dv::ScanState::sampling; s.kind = dv::PlanKind::range; s.frequency_hz = kStart; s.visited = visit;
  dv_radio::Status r; r.visit_level_micro = level;
  return judge.judge(s, r, false, true);
}

// Detection of one carrier on the channel under test, and false alarms on noise, for both rules at one noise level.
void sensitivity(double sigma) {
  std::mt19937 rng(1000 + static_cast<unsigned>(sigma * 10));
  auto work = std::make_unique<dv_survey::Work>();
  dv_survey::init(*work);
  const size_t under_test = 6;                                    // channel index inside the window
  const uint32_t centre = dv_window::centre_for(kStart, kStep);
  const double offset = static_cast<double>(kStart + under_test * kStep) - centre;
  dv::RfQuiet learned;
  for (int i = 0; i < 300; ++i) (void)current_rule_quiet(learned, channel_level_micro(make_iq(rng, sigma, {})), i);
  dv_window::Verdict v[dv_window::kMaxChannels];
  const double snrs[] = {-100, 0, 3, 6, 9, 12, 20};
  for (const double snr : snrs) {
    const bool signal = snr > -50;
    const int trials = 300;
    int window_hits = 0, current_hits = 0, window_other = 0, others = 0, hits3 = 0, hits5 = 0, other3 = 0;
    uint32_t level_sum = 0;
    for (int t = 0; t < trials; ++t) {
      // Window rule: the whole block at the window tune.
      const auto w_iq = make_iq(rng, sigma, signal ? std::vector<Carrier>{{offset, snr}} : std::vector<Carrier>{});
      std::copy(w_iq.begin(), w_iq.end(), work->cap);
      const size_t n = dv_window::judge(*work, centre, kStart, kStep, 64, kMarginDb, v, dv_window::kMaxChannels);
      CHECK(n >= dv_window::kMinForFloor);
      for (size_t k = 0; k < n; ++k) {
        if (v[k].index == under_test) { window_hits += v[k].occupied; hits3 += v[k].margin_db >= 3.0f; hits5 += v[k].margin_db >= 5.0f; }
        else { window_other += v[k].occupied; other3 += v[k].margin_db >= 3.0f; ++others; }
      }
      // Current rule: the same channel and SNR, tuned 60 kHz above centre as the sweep does.
      const auto c_iq = make_iq(rng, sigma, signal ? std::vector<Carrier>{{60000.0, snr}} : std::vector<Carrier>{});
      const uint32_t level = channel_level_micro(c_iq);
      level_sum += level;
      dv::RfQuiet judge = learned;                                // each trial from the same learned floor
      current_hits += !current_rule_quiet(judge, level, 300);
    }
    std::printf("sense sigma=%.1f snr=%s%.0f level_micro=%u window_hit=%.1f%% current_hit=%.1f%% window_other_channels=%.2f%%\n",
                sigma, signal ? "" : "noise ", signal ? snr : 0.0, level_sum / trials, 100.0 * window_hits / trials,
                100.0 * current_hits / trials, 100.0 * window_other / others);
    std::printf("  lower margins: 5dB_hit=%.1f%% 3dB_hit=%.1f%% 3dB_other_channels=%.2f%%\n",
                100.0 * hits5 / trials, 100.0 * hits3 / trials, 100.0 * other3 / others);
    if (signal && snr >= 12) CHECK(window_hits >= trials * 99 / 100);
    if (!signal) CHECK(window_hits <= trials / 100);
    if (!signal) CHECK(current_hits <= trials / 100);             // learned noise must read quiet at any of these gains
    if (signal && snr >= 9) CHECK(current_hits >= trials * 99 / 100);   // at every noise level, not only the louder ones
    CHECK(window_other <= others / 100);
  }
}

// A stored-channel list on which every channel carries a signal of the same strength: MONITOR's present rule against the
// block's own neighbours. The channel sits at +60 kHz, as the radio tunes it.
void monitor_all_busy(double sigma) {
  std::mt19937 rng(2000 + static_cast<unsigned>(sigma * 10));
  auto work = std::make_unique<dv_survey::Work>();
  dv_survey::init(*work);
  for (const double snr : {-100.0, 6.0, 9.0, 12.0, 20.0}) {
    const bool signal = snr > -50;
    const int trials = 300;
    int skipped_now = 0, skipped_own = 0;
    dv::RfQuiet judge;
    for (int t = 0; t < trials; ++t) {
      const auto iq = make_iq(rng, sigma, signal ? std::vector<Carrier>{{60000.0, snr}} : std::vector<Carrier>{});
      dv::ScanStatus s; s.state = dv::ScanState::sampling; s.kind = dv::PlanKind::list; s.visited = t;
      dv_radio::Status r; r.visit_level_micro = channel_level_micro(iq);
      skipped_now += judge.judge(s, r, true, false);
      std::copy(iq.begin(), iq.end(), work->cap);
      float margin = 0;
      CHECK(dv_window::own_margin_db(*work, 60000, margin));
      skipped_own += margin < 5.0f;
    }
    std::printf("monitor all-busy sigma=%.1f snr=%s%.0f skipped_now=%.1f%% skipped_own_window_5dB=%.1f%%\n", sigma,
                signal ? "" : "noise ", signal ? snr : 0.0, 100.0 * skipped_now / trials, 100.0 * skipped_own / trials);
    if (!signal) CHECK(skipped_own >= trials * 99 / 100);
    if (signal && snr >= 9) CHECK(skipped_own <= trials / 100);
  }
}

// Retunes for one pass: the lowest unjudged channel is placed at the lowest usable offset until all are judged.
void retunes(uint32_t step, size_t count) {
  auto work = std::make_unique<dv_survey::Work>();
  dv_survey::init(*work);
  std::mt19937 rng(7);
  const auto iq = make_iq(rng, 3.0, {});
  std::copy(iq.begin(), iq.end(), work->cap);
  std::vector<bool> judged(count, false);
  dv_window::Verdict v[dv_window::kMaxChannels];
  size_t tunes = 0, next = 0;
  while (next < count) {
    const uint32_t centre = dv_window::centre_for(kStart + static_cast<uint32_t>(next) * step, step);
    size_t n = dv_window::judge(*work, centre, kStart, step, count, kMarginDb, v, dv_window::kMaxChannels);
    ++tunes;
    for (size_t k = 0; k < n; ++k) judged[v[k].index] = true;
    if (!judged[next]) judged[next] = true;                       // too few visible (end of range): visit it directly
    while (next < count && judged[next]) ++next;
  }
  const double per = static_cast<double>(count) / tunes;
  // 623 ms is the measured host figure for one quiet visit after the stall fix (600 ms discard + a block).
  std::printf("retunes step=%u channels=%zu tunes=%zu channels_per_tune=%.1f pass_s=%.0f sequential_pass_s=%.0f\n",
              step, count, tunes, per, tunes * 0.623, count * 0.623);
  CHECK(per >= 6.0);
}
}  // namespace

int main() {
  for (const double sigma : {1.0, 3.0, 8.0}) sensitivity(sigma);
  for (const double sigma : {1.0, 3.0, 8.0}) monitor_all_busy(sigma);
  retunes(12500, 800);
  retunes(25000, 400);
  std::puts("PASS neighbour-channel sensing prototype (synthetic IQ)");
  return 0;
}
