// Host sweep of the POCSAG receiver: synthesizes 2-FSK CU8 IQ at 960 kS/s from the independently encoded golden
// vectors (tools/pocsag_golden_vectors.py, which shares no code with the decoder), adds impairments, feeds it through
// Decoder::process_cu8 and counts exact and false pages. Deterministic: the noise comes from the seed. Host only.
//
// SNR is carrier power over noise power in a 12.5 kHz bandwidth.
//
// Build and run: see docs/pocsag/PERFORMANCE_RESULTS.md.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "pocsag_decoder_core.hpp"
#include "pocsag_golden_vectors.inc"

using namespace orcsdr::pocsag;

namespace {

constexpr double kTwoPi = 6.283185307179586;

struct Case {
  unsigned baud = 1200;
  bool inverted = false;       // false: a 1 is sent as -deviation (ITU-R M.584-2)
  bool forced = false;         // configure the decoder for this baud and polarity instead of AUTO
  double cfo_hz = 0;
  double deviation_hz = 4500;
  double snr_db = 30;
  double clock_ppm = 0;
  double drift_hz_per_s = 0;
  int preamble_bits = 576;
  int skip_bits = 0;           // reception starts this many bits into the transmission
  double adjacent_offset_hz = 0;
  double adjacent_db = 0;      // neighbour level relative to the wanted carrier
  double impulse_per_s = 0;    // full-scale spikes, 50 us each
  double level = 0;            // carrier amplitude in full-scale units; 0 derives it from a fixed noise floor
  const char* vector = "function1_alpha";
};

struct Expected { uint32_t capcode; const char* text; };

std::vector<Expected> expected_for(const char* vector) {
  static const std::string long_page = [] {
    std::string s;
    for (int i = 0; i < 70; ++i) s += static_cast<char>('A' + i % 26);
    return s;
  }();
  if (std::strcmp(vector, "function1_alpha") == 0) return {{1234563, "PAGE ME NOW"}};
  if (std::strcmp(vector, "three_pages_clean") == 0)
    return {{8001, long_page.c_str()}, {16001, "SECOND PAGE"}, {24002, "THIRD PAGE"}};
  if (std::strcmp(vector, "numeric_space_filled") == 0) return {{1234563, "5551234"}};
  if (std::strcmp(vector, "function2_numeric") == 0) return {{1234563, "123456"}};
  return {};
}

struct Outcome {
  unsigned expected = 0, exact = 0, wrong = 0;
  bool synced = false;
};

struct Collector {
  std::vector<Expected> expected;
  std::vector<bool> seen;
  Outcome out;
};

void on_message(const Message& m, void* context) {
  Collector& c = *static_cast<Collector*>(context);
  for (size_t i = 0; i < c.expected.size(); ++i) {
    if (!c.seen[i] && m.capcode == c.expected[i].capcode && !m.incomplete &&
        std::strcmp(m.text, c.expected[i].text) == 0) {
      c.seen[i] = true;
      ++c.out.exact;
      return;
    }
  }
  ++c.out.wrong;
}

Outcome run(const Case& k, uint32_t seed) {
  const GoldenVector* vector = nullptr;
  for (const auto& v : kGoldenVectors)
    if (std::strcmp(v.name, k.vector) == 0) vector = &v;
  if (!vector) { std::fprintf(stderr, "unknown vector %s\n", k.vector); std::exit(2); }

  std::vector<uint8_t> bits;
  for (int i = 0; i < k.preamble_bits; ++i) bits.push_back((i & 1) == 0);
  for (size_t w = 0; w < vector->count; ++w)
    for (int b = 31; b >= 0; --b) bits.push_back((vector->words[w] >> b) & 1u);

  uint64_t state = (static_cast<uint64_t>(seed) * 0x9E3779B97F4A7C15ull) | 1u;
  auto uniform = [&]() {
    state ^= state << 13; state ^= state >> 7; state ^= state << 17;
    return (static_cast<double>(state >> 11) + 0.5) / 9007199254740992.0;
  };

  constexpr double kSigma = 0.06;  // noise per component, full-scale units
  double amplitude = std::sqrt(2.0 * kSigma * kSigma * 12500.0 / kInputSampleRateHz * std::pow(10.0, k.snr_db / 10.0));
  double sigma = kSigma;
  const double adjacent_ratio = std::pow(10.0, k.adjacent_db / 20.0);
  // Keep the sum of carriers inside the 8-bit range; scaling signal and noise together leaves the SNR unchanged.
  const double peak = amplitude * (1.0 + (k.adjacent_offset_hz != 0 ? adjacent_ratio : 0.0));
  if (peak > 0.75) { sigma *= 0.75 / peak; amplitude *= 0.75 / peak; }
  if (k.level > 0) { sigma *= k.level / amplitude; amplitude = k.level; }

  Decoder* decoder = new Decoder();
  if (k.forced)
    decoder->configure(k.baud == 512 ? Baud::b512 : k.baud == 2400 ? Baud::b2400 : Baud::b1200,
                       k.inverted ? Polarity::inverted : Polarity::normal);
  Collector collector;
  collector.expected = expected_for(k.vector);
  collector.seen.assign(collector.expected.size(), false);
  collector.out.expected = static_cast<unsigned>(collector.expected.size());

  std::array<uint8_t, 8192> iq{};
  size_t used = 0;
  double phase = 0, adjacent_phase = 0, t = 0;
  int impulse_left = 0;
  auto flush = [&]() {
    decoder->process_cu8(iq.data(), used, on_message, &collector);
    used = 0;
  };
  auto quantize = [&](double v) {
    return static_cast<uint8_t>(std::fmin(255.0, std::fmax(0.0, std::floor(v * 127.5 + 128.0))));
  };
  auto sample = [&](double level, double frequency, bool adjacent_bit) {
    phase = std::fmod(phase + kTwoPi * frequency / kInputSampleRateHz, kTwoPi);
    const double radius = sigma * std::sqrt(-2.0 * std::log(uniform())), angle = kTwoPi * uniform();
    double i = level * std::cos(phase) + radius * std::cos(angle);
    double q = level * std::sin(phase) + radius * std::sin(angle);
    if (k.adjacent_offset_hz != 0) {
      adjacent_phase = std::fmod(
          adjacent_phase + kTwoPi * (k.adjacent_offset_hz + (adjacent_bit ? 4500.0 : -4500.0)) / kInputSampleRateHz,
          kTwoPi);
      i += amplitude * adjacent_ratio * std::cos(adjacent_phase);
      q += amplitude * adjacent_ratio * std::sin(adjacent_phase);
    }
    if (k.impulse_per_s > 0) {
      if (impulse_left == 0 && uniform() < k.impulse_per_s / kInputSampleRateHz) impulse_left = 48;
      if (impulse_left > 0) { --impulse_left; i += 0.9; q -= 0.9; }
    }
    iq[used++] = quantize(i);
    iq[used++] = quantize(q);
    t += 1.0 / kInputSampleRateHz;
    if (used == iq.size()) flush();
  };

  // Noise before the transmission, with a random symbol phase.
  const int lead = 200000 + static_cast<int>(uniform() * 4000);
  for (int n = 0; n < lead; ++n) sample(0.0, 0.0, false);
  const double samples_per_bit = kInputSampleRateHz / (k.baud * (1.0 + k.clock_ppm * 1e-6));
  if (k.skip_bits < 0 || static_cast<size_t>(k.skip_bits) > bits.size()) {
    std::fprintf(stderr, "skip must be 0 to %zu bits\n", bits.size());
    std::exit(2);
  }
  const size_t total = static_cast<size_t>((bits.size() - static_cast<size_t>(k.skip_bits)) * samples_per_bit);
  for (size_t n = 0; n < total; ++n) {
    const size_t bit = std::min(bits.size() - 1, static_cast<size_t>(k.skip_bits + n / samples_per_bit));
    const bool high = (bits[bit] != 0) == k.inverted;
    const double f = k.cfo_hz + k.drift_hz_per_s * t + (high ? k.deviation_hz : -k.deviation_hz);
    sample(amplitude, f, (n / 700) & 1);
  }
  for (int n = 0; n < 400000; ++n) sample(0.0, 0.0, false);
  flush();
  collector.out.synced = decoder->stats().batches_synced > 0;
  delete decoder;
  return collector.out;
}

bool set_field(Case& k, const std::string& name, const std::string& value) {
  const double v = std::atof(value.c_str());
  if (name == "baud") k.baud = static_cast<unsigned>(v);
  else if (name == "inverted") k.inverted = v != 0;
  else if (name == "forced") k.forced = v != 0;
  else if (name == "cfo") k.cfo_hz = v;
  else if (name == "dev") k.deviation_hz = v;
  else if (name == "snr") k.snr_db = v;
  else if (name == "ppm") k.clock_ppm = v;
  else if (name == "drift") k.drift_hz_per_s = v;
  else if (name == "preamble") k.preamble_bits = static_cast<int>(v);
  else if (name == "skip") k.skip_bits = static_cast<int>(v);
  else if (name == "adjoff") k.adjacent_offset_hz = v;
  else if (name == "adjdb") k.adjacent_db = v;
  else if (name == "impulse") k.impulse_per_s = v;
  else if (name == "level") k.level = v;
  else if (name == "vector") {
    for (const auto& g : kGoldenVectors)
      if (value == g.name) { k.vector = g.name; return true; }
    return false;
  } else return false;
  return true;
}

}  // namespace

// pocsag_sweep [seeds=N] name=v1,v2,... (repeatable): every combination is one output row.
int main(int argc, char** argv) {
  unsigned seeds = 10;
  std::vector<std::pair<std::string, std::vector<std::string>>> axes;
  for (int a = 1; a < argc; ++a) {
    const std::string arg = argv[a];
    const size_t eq = arg.find('=');
    if (eq == std::string::npos) { std::fprintf(stderr, "bad argument %s\n", arg.c_str()); return 2; }
    const std::string name = arg.substr(0, eq);
    std::vector<std::string> values;
    for (size_t from = eq + 1; from <= arg.size();) {
      const size_t comma = std::min(arg.find(',', from), arg.size());
      values.push_back(arg.substr(from, comma - from));
      from = comma + 1;
    }
    if (name == "seeds") seeds = static_cast<unsigned>(std::atoi(values[0].c_str()));
    else axes.push_back({name, values});
  }
  for (const auto& axis : axes) std::printf("%s,", axis.first.c_str());
  std::printf("recovered,expected,false_pages,sync_runs,runs\n");
  std::vector<size_t> index(axes.size(), 0);
  for (;;) {
    Case k;
    for (size_t i = 0; i < axes.size(); ++i)
      if (!set_field(k, axes[i].first, axes[i].second[index[i]])) {
        std::fprintf(stderr, "unknown field %s\n", axes[i].first.c_str());
        return 2;
      }
    unsigned exact = 0, expected = 0, wrong = 0, synced = 0;
    for (unsigned s = 1; s <= seeds; ++s) {
      const Outcome o = run(k, s);
      exact += o.exact;
      expected += o.expected;
      wrong += o.wrong;
      synced += o.synced ? 1u : 0u;
    }
    for (size_t i = 0; i < axes.size(); ++i) std::printf("%s,", axes[i].second[index[i]].c_str());
    std::printf("%u,%u,%u,%u,%u\n", exact, expected, wrong, synced, seeds);
    std::fflush(stdout);
    size_t i = axes.size();
    while (i > 0) {
      --i;
      if (++index[i] < axes[i].second.size()) break;
      index[i] = 0;
      if (i == 0) return 0;
    }
    if (axes.empty()) return 0;
  }
}
