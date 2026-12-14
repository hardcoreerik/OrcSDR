// Host tests for the RDS physical layer (apps/orcsdr-tab5/ui/rds_phy.cpp).
//
// With no arguments: synthetic FM multiplex (pilot, audio, noise and a valid RDS group stream on a pilot-locked
// 57 kHz carrier) whose station clock is offset from ours by a chosen ppm. It shows the fault (the old open-loop chip
// clock at -10 ppm loses lock every chip slip) and that the closed loop holds lock for minutes over a wide offset
// range.
//
// With arguments: replay captured MPX files (RTL_RDS_CAPTURE_STOP's .s16, 240 kS/s) and report lock, losses and the
// measured clock offset. Options before the files: --ppm <x> stretches the capture to add a clock offset,
// --open-loop runs the old fixed -10 ppm clock.
//   rds_phy_tests --ppm 60 001_96100000_mpx.s16 ...
#include "rds_phy.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace rds = orcsdr::rds_phy;

namespace {

int g_failures = 0;
#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                       \
    }                                                                     \
  } while (0)

constexpr double kFs = 240000.0;
constexpr double kPi = 3.14159265358979323846;
constexpr size_t kBlock = 1639;  // one 2.4 MS/s IQ block of MPX, as on the device

// ---- PS collected through the group hook --------------------------------------------------------------------------
char g_ps[9];
uint16_t g_pi;
uint32_t g_groups;

void on_block(rds::Hypothesis& h) {
  for (bool valid : h.group_info_valid)
    if (!valid) return;
  if (!h.locked && h.streak < 4) return;
  ++g_groups;
  g_pi = h.group_info[0];
  const uint16_t b = h.group_info[1];
  if ((b >> 12) == 0) {  // group 0A/0B: two PS characters in block D
    const int seg = b & 3;
    const uint16_t d = h.group_info[3];
    g_ps[seg * 2] = static_cast<char>(d >> 8);
    g_ps[seg * 2 + 1] = static_cast<char>(d & 0xFF);
  }
  for (bool& valid : h.group_info_valid) valid = false;
}

// ---- Run statistics ------------------------------------------------------------------------------------------------
struct Stats {
  double first_lock_s = -1;
  int losses = 0;              // locked -> unlocked after the first lock
  double longest_gap_s = 0;    // longest unlocked stretch after the first lock
  double locked_s = 0;         // time spent locked after the first lock
  double after_first_s = 0;
  uint32_t good = 0, total = 0;
  float rate_ppm = 0;
};

class Runner {
 public:
  // collapsed: all four tracks start on one phase, as `rtl_audio = {}` left them before the fix.
  explicit Runner(bool closed_loop, bool collapsed = false, float open_rate_ppm = -10.0f) {
    rds::reset(state_);
    state_.closed_loop = closed_loop;
    if (collapsed)
      for (rds::Track& track : state_.tracks) track.chip_phase = 0.0f;
    if (!closed_loop) {
      state_.rate = open_rate_ppm * 1.0e-6f;
      state_.chip_inc = rds::kNominalChipInc * (1.0f + state_.rate);
    }
    std::memset(g_ps, 0, sizeof(g_ps));
    g_pi = 0;
    g_groups = 0;
  }
  void feed(const float* mpx, size_t n) {
    rds::process(state_, mpx, n, on_block);
    samples_ += n;
    const rds::Selection sel = rds::select(state_);
    const double now = static_cast<double>(samples_) / kFs;
    const double dt = static_cast<double>(n) / kFs;
    if (sel.locked && stats_.first_lock_s < 0) stats_.first_lock_s = now;
    if (stats_.first_lock_s >= 0) {
      stats_.after_first_s += dt;
      if (sel.locked) stats_.locked_s += dt;
      if (was_locked_ && !sel.locked) ++stats_.losses;
      gap_s_ = sel.locked ? 0.0 : gap_s_ + dt;
      if (gap_s_ > stats_.longest_gap_s) stats_.longest_gap_s = gap_s_;
    }
    if (sel.best != nullptr && sel.locked) {
      good_ = sel.best->good_blocks;
      total_ = sel.best->total_blocks;
    }
    was_locked_ = sel.locked;
  }
  Stats finish() {
    stats_.good = good_;
    stats_.total = total_;
    stats_.rate_ppm = rds::rate_ppm(state_);
    return stats_;
  }
  const rds::State& state() const { return state_; }

 private:
  rds::State state_;
  Stats stats_;
  size_t samples_ = 0;
  bool was_locked_ = false;
  double gap_s_ = 0;
  uint32_t good_ = 0, total_ = 0;
};

// ---- Synthetic RDS group stream -----------------------------------------------------------------------------------
uint32_t make_block(uint16_t info, uint16_t offset) {
  const uint32_t shifted = static_cast<uint32_t>(info) << 10;
  return shifted | static_cast<uint32_t>(rds::syndrome(shifted) ^ offset);
}

std::vector<uint8_t> group_bits() {
  static const char kPs[] = "TESTFM  ";
  constexpr uint16_t kPiCode = 0x3F12;
  std::vector<uint8_t> bits;
  for (int seg = 0; seg < 4; ++seg) {
    const uint16_t b = static_cast<uint16_t>((22u << 5) | seg);  // 0A, PTY 22
    const uint16_t d = static_cast<uint16_t>((kPs[seg * 2] << 8) | kPs[seg * 2 + 1]);
    const uint32_t blocks[4] = {make_block(kPiCode, 0x0FC), make_block(b, 0x198), make_block(0xE0CD, 0x168),
                                make_block(d, 0x1B4)};
    for (uint32_t block : blocks)
      for (int i = 25; i >= 0; --i) bits.push_back(static_cast<uint8_t>((block >> i) & 1u));
  }
  return bits;
}

struct Synth {
  double ppm = 0;            // station clock against ours
  double noise = 0.02;       // white noise, radians/sample
  double rds_amp = 0.05;     // about 2.9 kHz deviation
  uint32_t seed = 1;
};

// Streams MPX: pilot, two audio tones, noise and the RDS stream, differentially coded and biphase (Manchester) on
// 57 kHz locked to the pilot's third harmonic, all on the station's clock.
class Generator {
 public:
  explicit Generator(const Synth& synth)
      : synth_(synth), bits_(group_bits()), rng_(synth.seed), gauss_(0.0, synth.noise),
        clock_(1.0 + synth.ppm * 1.0e-6) {}
  void next(float* out, size_t n) {
    for (size_t k = 0; k < n; ++k, ++sample_) {
      const double t = static_cast<double>(sample_) / kFs * clock_;   // station time
      const long long chip = static_cast<long long>(t * 2375.0);
      const long long bit = chip >> 1;
      while (last_bit_ < bit) {
        ++last_bit_;
        const uint8_t b = bits_[static_cast<size_t>(last_bit_ % static_cast<long long>(bits_.size()))];
        d_ = static_cast<uint8_t>(b ^ d_);
      }
      const double symbol = (d_ ? 1.0 : -1.0) * ((chip & 1) == 0 ? 1.0 : -1.0);
      shaped_ += 0.35 * (symbol - shaped_);   // soften the chip edges (~2.4 kHz)
      const double pilot_phase = 2.0 * kPi * std::fmod(19000.0 * t, 1.0);
      const double mpx = 0.177 * std::cos(pilot_phase) + synth_.rds_amp * shaped_ * std::cos(3.0 * pilot_phase) +
                         0.6 * std::sin(2.0 * kPi * std::fmod(437.0 * t, 1.0)) +
                         0.3 * std::sin(2.0 * kPi * std::fmod(3170.0 * t, 1.0)) + gauss_(rng_);
      out[k] = static_cast<float>(mpx);
    }
  }

 private:
  Synth synth_;
  std::vector<uint8_t> bits_;
  std::mt19937 rng_;
  std::normal_distribution<double> gauss_;
  double clock_;
  size_t sample_ = 0;
  long long last_bit_ = -1;
  uint8_t d_ = 0;
  double shaped_ = 0;
};

Stats run_synth(const Synth& synth, double seconds, Runner& runner) {
  Generator gen(synth);
  const size_t total = static_cast<size_t>(seconds * kFs);
  std::vector<float> block(kBlock);
  for (size_t start = 0; start < total; start += kBlock) {
    const size_t n = std::min(kBlock, total - start);
    gen.next(block.data(), n);
    runner.feed(block.data(), n);
  }
  return runner.finish();
}

void print(const char* name, const Stats& s) {
  std::printf("%-44s first_lock=%.2fs losses=%d longest_gap=%.1fs locked=%.1f%% good=%u/%u rate=%+.1fppm ps=\"%s\" "
              "pi=%04X\n",
              name, s.first_lock_s, s.losses, s.longest_gap_s,
              s.after_first_s > 0 ? 100.0 * s.locked_s / s.after_first_s : 0.0, s.good, s.total,
              static_cast<double>(s.rate_ppm), g_ps, g_pi);
}

// ---- Synthetic tests ----------------------------------------------------------------------------------------------
void test_syndrome_offsets() {
  CHECK(rds::offset_match(rds::syndrome(make_block(0x1234, 0x0FC))) == 0);
  CHECK(rds::offset_match(rds::syndrome(make_block(0x1234, 0x198))) == 1);
  CHECK(rds::offset_match(rds::syndrome(make_block(0x1234, 0x168))) == 2);
  CHECK(rds::offset_match(rds::syndrome(make_block(0x1234, 0x350))) == 2);
  CHECK(rds::offset_match(rds::syndrome(make_block(0x1234, 0x1B4))) == 3);
  CHECK(rds::offset_match(rds::syndrome(make_block(0x1234, 0x1B4) ^ 0x400)) == -1);
}

// A value-initialised State is a reset one: `rtl_audio = {}` on stream start must not collapse the tracks.
void test_default_state_is_reset() {
  rds::State fresh{};
  rds::State reset_state;
  rds::reset(reset_state);
  for (size_t t = 0; t < rds::kTracks; ++t) {
    CHECK(fresh.tracks[t].chip_phase == static_cast<float>(t) / static_cast<float>(rds::kTracks));
    CHECK(fresh.tracks[t].chip_phase == reset_state.tracks[t].chip_phase);
  }
  CHECK(fresh.nco_omega > 1.49f && fresh.nco_omega < 1.50f);
  CHECK(fresh.nco_inc_cos == reset_state.nco_inc_cos && fresh.nco_inc_sin == reset_state.nco_inc_sin);
  CHECK(fresh.closed_loop);
}

// The device fault, reproduced: after a stream start the four tracks sat on one phase, and the open-loop clock
// (-10 ppm) slid that phase through the chip. On a station 30 ppm from it, lock comes and goes every 14 s with dead
// stretches of seconds: the 25-30 s cycle seen on KRVM.
void test_open_loop_collapsed_loses_lock(double seconds) {
  Runner runner(false, true);
  Synth synth;
  synth.ppm = 5.0;      // 15 ppm from the open-loop clock: one chip slip every 28 s
  synth.noise = 0.1;
  const Stats s = run_synth(synth, seconds, runner);
  print("old: open loop, one phase, station +5 ppm", s);
  CHECK(s.first_lock_s >= 0);
  CHECK(s.losses >= 2);
  CHECK(s.longest_gap_s > 1.0);
}

// The fix: lock holds at the offsets a dongle can have, the loop measures the offset, and the tracks keep their
// quarter-chip spacing (the detector's mid-chip sample is track 2).
void test_closed_loop_holds_lock(double ppm, double seconds, double noise) {
  Runner runner(true);
  Synth synth;
  synth.ppm = ppm;
  synth.noise = noise;
  synth.seed = static_cast<uint32_t>(1000 + ppm);
  const Stats s = run_synth(synth, seconds, runner);
  char name[64];
  std::snprintf(name, sizeof(name), "closed loop, station %+g ppm", ppm);
  print(name, s);
  CHECK(s.first_lock_s >= 0 && s.first_lock_s < 1.5);
  CHECK(s.losses == 0);
  CHECK(s.total > 0 && s.good * 100u >= s.total * 99u);
  CHECK(std::strcmp(g_ps, "TESTFM  ") == 0);
  CHECK(g_pi == 0x3F12);
  CHECK(std::fabs(s.rate_ppm - ppm) < 5.0);
  for (size_t t = 1; t < rds::kTracks; ++t) {
    float spacing = runner.state().tracks[t].chip_phase - runner.state().tracks[0].chip_phase;
    spacing -= std::floor(spacing);
    CHECK(std::fabs(spacing - static_cast<float>(t) / static_cast<float>(rds::kTracks)) < 0.02f);
  }
}

// Noise alone: the loop wanders but stays inside its clamp, and nothing locks.
void test_noise_only() {
  Runner runner(true);
  std::mt19937 rng(7);
  std::normal_distribution<double> gauss(0.0, 0.3);
  std::vector<float> block(kBlock);
  for (int b = 0; b < 3000; ++b) {
    for (float& x : block) x = static_cast<float>(gauss(rng));
    runner.feed(block.data(), block.size());
  }
  const Stats s = runner.finish();
  CHECK(std::fabs(s.rate_ppm) <= rds::kTimingMaxPpm + 0.01f);
  CHECK(s.first_lock_s < 0);
}

// Block size does not change the decode: one sample at a time gives bit-identical state.
void test_block_size_invariant() {
  Synth synth;
  synth.ppm = 37.0;
  Generator gen(synth);
  std::vector<float> mpx(static_cast<size_t>(3.0 * kFs));
  gen.next(mpx.data(), mpx.size());
  rds::State whole, single;
  rds::reset(whole);
  rds::reset(single);
  for (size_t at = 0; at < mpx.size(); at += kBlock)
    rds::process(whole, mpx.data() + at, std::min(kBlock, mpx.size() - at), nullptr);
  for (float x : mpx) rds::process(single, &x, 1, nullptr);
  CHECK(whole.rate == single.rate && whole.nco_omega == single.nco_omega && whole.i_lpf2 == single.i_lpf2);
  for (size_t t = 0; t < rds::kTracks; ++t) {
    CHECK(whole.tracks[t].chip_phase == single.tracks[t].chip_phase);
    CHECK(whole.tracks[t].chip_index == single.tracks[t].chip_index);
    for (int p = 0; p < 2; ++p) {
      CHECK(whole.tracks[t].hyp[p].shift_reg == single.tracks[t].hyp[p].shift_reg);
      CHECK(whole.tracks[t].hyp[p].good_blocks == single.tracks[t].hyp[p].good_blocks);
    }
  }
  CHECK(rds::select(whole).locked);
}

// ---- Capture replay -----------------------------------------------------------------------------------------------
bool load_s16(const char* path, std::vector<float>& out) {
  FILE* f = std::fopen(path, "rb");
  if (f == nullptr) return false;
  std::vector<int16_t> raw;
  int16_t buf[4096];
  size_t got;
  while ((got = std::fread(buf, sizeof(int16_t), 4096, f)) > 0) raw.insert(raw.end(), buf, buf + got);
  std::fclose(f);
  const float scale = 3.14159265358979323846f / 32767.0f;  // rds_capture's radians per LSB
  out.resize(raw.size());
  for (size_t i = 0; i < raw.size(); ++i) out[i] = static_cast<float>(raw[i]) * scale;
  return true;
}

// Linear-interpolation stretch: a positive ppm makes the station's clock run fast against ours.
std::vector<float> stretch(const std::vector<float>& in, double ppm) {
  if (ppm == 0) return in;
  const double step = 1.0 + ppm * 1.0e-6;
  std::vector<float> out;
  out.reserve(in.size());
  for (double pos = 0; pos + 1 < static_cast<double>(in.size()); pos += step) {
    const size_t i = static_cast<size_t>(pos);
    const double frac = pos - static_cast<double>(i);
    out.push_back(static_cast<float>(in[i] * (1.0 - frac) + in[i + 1] * frac));
  }
  return out;
}

int replay(int argc, char** argv) {
  double ppm = 0;
  bool closed = true;
  bool collapsed = false;
  int failures = 0;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--ppm") == 0 && i + 1 < argc) {
      ppm = std::atof(argv[++i]);
      continue;
    }
    if (std::strcmp(argv[i], "--open-loop") == 0) {
      closed = false;
      continue;
    }
    if (std::strcmp(argv[i], "--one-phase") == 0) {
      collapsed = true;
      continue;
    }
    std::vector<float> mpx;
    if (!load_s16(argv[i], mpx)) {
      std::fprintf(stderr, "cannot read %s\n", argv[i]);
      ++failures;
      continue;
    }
    mpx = stretch(mpx, ppm);
    Runner runner(closed, collapsed);
    for (size_t at = 0; at < mpx.size(); at += kBlock) runner.feed(mpx.data() + at, std::min(kBlock, mpx.size() - at));
    const Stats s = runner.finish();
    const char* base = std::strrchr(argv[i], '/');
    const char* base2 = std::strrchr(argv[i], '\\');
    if (base2 > base) base = base2;
    char name[96];
    std::snprintf(name, sizeof(name), "%s %s%s %+gppm", base ? base + 1 : argv[i], closed ? "closed" : "open",
                  collapsed ? " one-phase" : "", ppm);
    print(name, s);
  }
  return failures;
}

}  // namespace

int main(int argc, char** argv) {
  // --long: the five-minute runs (about a minute on a PC); the default is sized for CI under the sanitizers.
  const bool long_run = argc > 1 && std::strcmp(argv[1], "--long") == 0;
  if (argc > 1 && !long_run) return replay(argc, argv);
  const double minutes = long_run ? 300.0 : 40.0;
  test_syndrome_offsets();
  test_default_state_is_reset();
  test_open_loop_collapsed_loses_lock(long_run ? 300.0 : 90.0);
  test_closed_loop_holds_lock(5.0, minutes, 0.1);     // the faulting case, fixed
  test_closed_loop_holds_lock(0.0, minutes, 0.02);
  test_closed_loop_holds_lock(-35.0, minutes, 0.05);
  if (long_run) {
    test_closed_loop_holds_lock(-120.0, 120.0, 0.02);
    test_closed_loop_holds_lock(200.0, 120.0, 0.02);
  }
  test_noise_only();
  test_block_size_invariant();
  if (g_failures != 0) {
    std::fprintf(stderr, "rds_phy_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("rds_phy_tests: all passed\n");
  return 0;
}
