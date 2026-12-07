// Host test of the retune settle probe (dv_settle_probe.hpp): the tone estimate and what it keeps.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "dv_settle_probe.hpp"

namespace probe = orcsdr::dv_settle_probe;

namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
std::vector<std::string> lines;
void keep(const char* l) { lines.emplace_back(l); }

std::vector<uint8_t> block(double hz, double amplitude, double noise, size_t pairs = 16384) {
  std::vector<uint8_t> v(2 * pairs);
  std::srand(1);
  const auto jitter = [noise] { return noise * (2.0 * std::rand() / RAND_MAX - 1.0); };
  for (size_t n = 0; n < pairs; ++n) {
    const double a = 6.283185307179586 * hz * static_cast<double>(n) / 240000.0;
    v[2 * n] = static_cast<uint8_t>(std::lround(131.0 + amplitude * std::cos(a) + jitter()));      // off centre: the DC spike
    v[2 * n + 1] = static_cast<uint8_t>(std::lround(125.0 + amplitude * std::sin(a) + jitter()));
  }
  return v;
}
}  // namespace

int main() {
  for (const double hz : {-90000.0, -12500.0, 62500.0, 77500.0, 90000.0}) {
    const auto v = block(hz, 60.0, 6.0);
    const auto t = probe::tone(v.data(), 2048, 240000);
    CHECK(std::abs(t.hz - hz) < 150);
    CHECK(t.purity_pm > 950);
  }
  const auto quiet = block(0.0, 0.0, 6.0);
  CHECK(probe::tone(quiet.data(), 2048, 240000).purity_pm < 150);
  const auto flat = block(0.0, 0.0, 0.0);
  CHECK(probe::tone(flat.data(), 2048, 240000).purity_pm == 0);

  const auto v = block(77500.0, 60.0, 4.0);
  probe::offer(v.data(), v.size(), 240000, 2, 445012500, 10);       // off: nothing kept, nothing allocated
  CHECK(probe::g_store.load() == nullptr);
  probe::command(" ON", keep);
  probe::offer(v.data(), v.size(), 240000, 2, 445012500, 10);
  probe::offer(v.data(), v.size(), 240000, 2, 445012500, probe::kWatchMs + 1);   // long after the tune: not watched
  CHECK(probe::g_count.load() == 1);
  lines.clear();
  probe::command(" DUMP", keep);                                    // refused while on
  CHECK(lines.size() == 2 && lines[1].find("ERROR") != std::string::npos);
  for (size_t i = 0; i < probe::kBlocks + 5; ++i) probe::offer(v.data(), v.size(), 240000, 4, 445000000, 20);
  CHECK(probe::g_count.load() == probe::kBlocks);                   // it keeps the first ones and stops
  probe::command(" OFF", keep);
  lines.clear();
  probe::command(" DUMP", keep);
  CHECK(lines.size() == 1 + probe::kBlocks);
  CHECK(lines[1].find("RTL_DV_SETTLE_B n=0 tune=2 hz=445012500 since_ms=10 pairs=16384 p=") == 0);
  CHECK(lines[1].find(":-") == std::string::npos || lines[1].size() < 255);
  size_t commas = 0;
  for (const char c : lines[1]) commas += c == ',';
  CHECK(commas == probe::kParts - 1);                               // every part fits on the line
  probe::command(" ON", keep);
  CHECK(probe::g_count.load() == 0);
  std::printf(failures ? "%d failures\n" : "ok\n", failures);
  return failures ? 1 : 0;
}
