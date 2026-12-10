// Phase II demodulator and framer tests against a waveform built independently of the receiver: a Gaussian-windowed sinc
// pulse evaluated in continuous time (not the receiver's root-raised cosine), so timing offset and clock drift are exact.
// Every dibit of every recovered slot is compared with what was sent. All signals are generated.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

#include "p25p2_demod.hpp"

using namespace orcsdr::p25p2;

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {

constexpr double kPi = 3.14159265358979323846;

struct Random {
  uint32_t state = 12345;
  uint32_t next() { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; }
  double uniform() { return (next() % 1000000u) / 1000000.0; }
  double gauss() {
    const double a = uniform() + 1e-9, b = uniform();
    return std::sqrt(-2.0 * std::log(a)) * std::cos(2.0 * kPi * b);
  }
};

// Dibit streams of whole slots; positions 2 and 3 of every four start with the sync word.
std::vector<uint8_t> make_dibits(size_t slots, Random& random) {
  std::vector<uint8_t> out;
  for (size_t slot = 0; slot < slots; ++slot) {
    for (size_t i = 0; i < kSlotDibits; ++i) {
      const bool sync = i < 20 && slot % 4 >= 2;
      out.push_back(sync ? static_cast<uint8_t>((kSync >> (38 - 2 * i)) & 3u) : static_cast<uint8_t>(random.next() & 3u));
    }
  }
  return out;
}

struct Channel {
  double offset_hz = 0;
  double start = 0.0;      // fraction of a sample
  double drift_ppm = 0;    // receiver clock against the transmitter's
  double snr_db = 99;      // in the 48 kHz stream
  double amplitude = 0.3;
  double fade_db = 0;      // slow amplitude swing
  double echo = 0;         // second path's relative amplitude
  double echo_symbols = 0; // and delay
  bool conjugate = false;
  size_t silence_from = 0, silence_length = 0;  // in samples
};

std::vector<float> make_iq(const std::vector<uint8_t>& dibits, const Channel& channel, Random& random) {
  std::vector<double> phase_i, phase_q;
  double phase = 0;
  for (uint8_t d : dibits) {
    const double step = (d == 0 ? 1.0 : d == 1 ? 3.0 : d == 2 ? -1.0 : -3.0) * kPi / 4.0;
    phase += step;
    phase_i.push_back(std::cos(phase));
    phase_q.push_back(std::sin(phase));
  }
  const auto shape = [&](double symbol_time, double* i, double* q) {
    *i = *q = 0;
    const long centre = std::lround(symbol_time);
    for (long k = centre - 6; k <= centre + 6; ++k) {
      if (k < 0 || k >= static_cast<long>(dibits.size())) continue;
      const double v = symbol_time - static_cast<double>(k);
      const double sinc = std::fabs(v) < 1e-9 ? 1.0 : std::sin(kPi * v) / (kPi * v);
      const double pulse = sinc * std::exp(-v * v / (2.0 * 1.6 * 1.6));
      *i += pulse * phase_i[static_cast<size_t>(k)];
      *q += pulse * phase_q[static_cast<size_t>(k)];
    }
  };
  const size_t samples = dibits.size() * kSamplesPerSymbol;
  const double noise = channel.snr_db > 90 ? 0.0 : channel.amplitude * std::pow(10.0, -channel.snr_db / 20.0) / std::sqrt(2.0);
  std::vector<float> out;
  out.reserve(samples * 2);
  for (size_t n = 0; n < samples; ++n) {
    const double t = (static_cast<double>(n) + channel.start) * (1.0 + channel.drift_ppm * 1e-6) / kSamplesPerSymbol;
    double i, q;
    shape(t, &i, &q);
    if (channel.echo != 0) {
      double ei, eq;
      shape(t - channel.echo_symbols, &ei, &eq);
      i += channel.echo * (ei * 0.5 - eq * 0.8660254);  // the second path arrives with its own carrier phase
      q += channel.echo * (ei * 0.8660254 + eq * 0.5);
    }
    const double angle = 2.0 * kPi * channel.offset_hz * static_cast<double>(n) / 48000.0;
    const double level = channel.amplitude *
                         std::pow(10.0, channel.fade_db * std::sin(2.0 * kPi * static_cast<double>(n) / 48000.0) / 20.0);
    double x = level * (i * std::cos(angle) - q * std::sin(angle));
    double y = level * (i * std::sin(angle) + q * std::cos(angle));
    if (n >= channel.silence_from && n < channel.silence_from + channel.silence_length) x = y = 0;
    x += noise * random.gauss();
    y += noise * random.gauss();
    out.push_back(static_cast<float>(x));
    out.push_back(static_cast<float>(channel.conjugate ? -y : y));
  }
  return out;
}

struct Score {
  size_t slots = 0;        // slots emitted
  size_t matched = 0;      // that lie on the sent slot grid
  size_t dibits = 0, dibit_errors = 0;
  size_t clean = 0;        // matched slots without any wrong dibit
  size_t misaligned = 0;   // emitted but unlike anything sent
  bool inverted = false;
  uint32_t last_matched_sample = 0;
};

// Finds each emitted slot in the sent stream by content: the best slot-boundary match, at most a quarter wrong.
Score score(const std::vector<uint8_t>& sent, const std::vector<float>& iq, size_t skip_slots = 0, Receiver* keep = nullptr) {
  std::unique_ptr<Receiver> own;
  if (keep == nullptr) { own.reset(new Receiver); own->reset(); keep = own.get(); }
  Score out;
  for (size_t n = 0; n + 1 < iq.size(); n += 2) {
    if (!keep->push(iq[n], iq[n + 1])) continue;
    const Slot& slot = keep->framer.slot();
    ++out.slots;
    size_t best = kSlotDibits, where = 0;
    for (size_t s = 0; s * kSlotDibits + kSlotDibits <= sent.size(); ++s) {
      size_t wrong = 0;
      for (size_t i = 0; i < kSlotDibits && wrong < best; ++i) wrong += slot.dibits[i] != sent[s * kSlotDibits + i];
      if (wrong < best) { best = wrong; where = s; }
    }
    if (best > kSlotDibits / 4) { ++out.misaligned; continue; }
    if (where < skip_slots) continue;  // settling
    ++out.matched;
    out.dibits += kSlotDibits;
    out.dibit_errors += best;
    out.clean += best == 0;
    out.last_matched_sample = static_cast<uint32_t>(n / 2);
  }
  out.inverted = keep->framer.stats().reverse_polarity;
  return out;
}

constexpr size_t kSlots = 40, kSettle = 6;

Score run(const char* name, const Channel& channel) {
  Random random;
  const std::vector<uint8_t> sent = make_dibits(kSlots, random);
  const Score s = score(sent, make_iq(sent, channel, random), kSettle);
  std::printf("  %-28s slots %zu/%zu clean %zu dibit errors %zu/%zu off-grid %zu\n", name, s.matched, kSlots - kSettle - 1,
              s.clean, s.dibit_errors, s.dibits, s.misaligned);
  return s;
}

void expect_exact(const char* name, const Channel& channel) {
  const Score s = run(name, channel);
  CHECK(s.matched >= kSlots - kSettle - 2);
  CHECK(s.dibit_errors == 0);
}

void test_impairments() {
  Channel c;
  expect_exact("clean", c);
  for (double hz : {-900.0, -250.0, 250.0, 900.0}) { c = {}; c.offset_hz = hz; expect_exact("carrier offset", c); }
  for (double start : {0.25, 0.5, 0.75, 3.4, 6.9}) { c = {}; c.start = start; expect_exact("starting phase", c); }
  for (double ppm : {-60.0, 60.0}) { c = {}; c.drift_ppm = ppm; expect_exact("clock drift", c); }
  c = {}; c.conjugate = true; c.offset_hz = 400;
  expect_exact("conjugated IQ", c);
  CHECK(run("conjugated IQ (polarity)", c).inverted);
  c = {}; c.amplitude = 0.002; expect_exact("weak amplitude", c);
  c = {}; c.fade_db = 8; expect_exact("8 dB amplitude swing", c);
  c = {}; c.snr_db = 20; c.offset_hz = 300; expect_exact("20 dB SNR", c);
  c = {}; c.echo = 0.2; c.echo_symbols = 0.15; expect_exact("echo 0.2 at 0.15 symbol", c);
}

// Where it breaks: printed for the record, not asserted beyond the easy end.
void report_limits() {
  for (double snr : {10.0, 6.0, 2.0, 0.0, -2.0, -4.0}) {
    Channel c; c.snr_db = snr;
    char name[40];
    std::snprintf(name, sizeof(name), "SNR %.0f dB", snr);
    run(name, c);
  }
  for (double echo : {0.3, 0.6}) {
    for (double delay : {0.15, 0.3, 0.5}) {
      Channel c; c.echo = echo; c.echo_symbols = delay;
      char name[40];
      std::snprintf(name, sizeof(name), "echo %.1f at %.2f symbol", echo, delay);
      run(name, c);
    }
  }
}

void test_loss_and_truncation() {
  Random random;
  const std::vector<uint8_t> sent = make_dibits(60, random);
  Channel c;
  c.silence_from = 20 * kSlotDibits * kSamplesPerSymbol + 333;
  c.silence_length = 15 * kSlotDibits * kSamplesPerSymbol;
  const std::vector<float> iq = make_iq(sent, c, random);
  std::unique_ptr<Receiver> rx(new Receiver);
  rx->reset();
  size_t during = 0, after_clean = 0;
  uint32_t first_generation = 0, last_generation = 0;
  for (size_t n = 0; n + 1 < iq.size(); n += 2) {
    if (!rx->push(iq[n], iq[n + 1])) continue;
    const Slot& slot = rx->framer.slot();
    if (first_generation == 0) first_generation = slot.generation;
    last_generation = slot.generation;
    const size_t sample = n / 2;
    if (sample > c.silence_from + 8 * kSlotDibits * kSamplesPerSymbol && sample < c.silence_from + c.silence_length) ++during;
    if (sample > c.silence_from + c.silence_length + 4 * kSlotDibits * kSamplesPerSymbol) after_clean += slot.corroborated;
  }
  CHECK(during == 0);        // the grid is given up within kGridLife slots of silence
  CHECK(after_clean >= 10);  // and found again
  CHECK(last_generation != first_generation);

  // Dropped input (a missing block) moves the grid: nothing emitted afterwards may claim the old placement.
  std::vector<float> cut = make_iq(sent, Channel{}, random);
  const size_t at = 30 * kSlotDibits * kSamplesPerSymbol;
  cut.erase(cut.begin() + static_cast<long>(at * 2), cut.begin() + static_cast<long>((at + 70 * kSamplesPerSymbol) * 2));
  rx->reset();
  const Score s = score(sent, cut, 0, rx.get());
  CHECK(s.matched >= 45);

  // A capture that ends mid-slot emits no partial slot.
  std::vector<float> part = make_iq(sent, Channel{}, random);
  part.resize(part.size() / 2 + 777 * 2);
  rx->reset();
  const Score t = score(sent, part, 0, rx.get());
  CHECK(t.misaligned == 0 && t.slots <= 31);
  rx->framer.finish();
  CHECK(rx->framer.stats().truncated == 1);
}

void test_noise_only() {
  Random random;
  std::unique_ptr<Receiver> rx(new Receiver);
  rx->reset();
  size_t slots = 0, corroborated = 0;
  for (size_t n = 0; n < 48000 * 60; ++n) {
    if (!rx->push(static_cast<float>(random.gauss() * 0.1), static_cast<float>(random.gauss() * 0.1))) continue;
    ++slots;
    corroborated += rx->framer.slot().corroborated;
  }
  std::printf("  noise only, 60 s: false sync words %u, slots %zu, corroborated %zu\n", rx->framer.stats().sync_words, slots,
              corroborated);
  CHECK(corroborated == 0);
}

void test_sync_confidence_and_wrap() {
  // Sync dibits report the confidence they were received with, not a made-up maximum.
  Random random;
  const std::vector<uint8_t> sent = make_dibits(12, random);
  Channel c;
  c.snr_db = 12;
  const std::vector<float> iq = make_iq(sent, c, random);
  std::unique_ptr<Receiver> rx(new Receiver);
  rx->reset();
  bool seen = false, below_maximum = false;
  for (size_t n = 0; n + 1 < iq.size(); n += 2) {
    if (!rx->push(iq[n], iq[n + 1]) || !rx->framer.slot().has_sync) continue;
    seen = true;
    for (size_t i = 0; i < 20; ++i) below_maximum = below_maximum || rx->framer.slot().soft_low[i] < 255;
  }
  CHECK(seen && below_maximum);

  // The start-up counters pass their wrap without disturbing a locked receiver.
  const std::vector<uint8_t> long_sent = make_dibits(kSlots, random);
  const std::vector<float> long_iq = make_iq(long_sent, Channel{}, random);
  rx->reset();
  rx->demod.set_counters(0xFFFFFFFFu - 20000u, 0xFFFFFFFFu - 2500u);
  const Score s = score(long_sent, long_iq, kSettle, rx.get());
  CHECK(s.matched >= kSlots - kSettle - 2);
  CHECK(s.dibit_errors == 0);
}

}  // namespace

int main() {
  test_impairments();
  report_limits();
  test_loss_and_truncation();
  test_noise_only();
  test_sync_confidence_and_wrap();
  std::printf("p25p2_demod_tests: PASS\n");
}
