#include "p25_phase2_bench.hpp"

#include <cstdint>
#include <cstdio>
#include <initializer_list>

namespace {
using orcsdr::p25bench::Lease;
using Result = Lease::Result;
using State = Lease::State;
constexpr uint32_t kHz = 430000000, kOldHz = 430012500, kGeneration = 17;
constexpr Lease::Request kRequest{kHz, kHz, kGeneration, 1000, 1};

#define CHECK(expr) \
  do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)
}  // namespace

int main() {
  Lease lease;
  CHECK(!lease.stop() && lease.state() == State::idle && lease.logical_channel() == 0xff);
  CHECK(!lease.start({}, 0));
  for (auto invalid : {0u, kOldHz}) {
    auto r = kRequest;
    r.allowed_frequency_hz = invalid;
    CHECK(!lease.start(r, 0));
  }
  auto r = kRequest;
  r.logical_channel = 2;
  CHECK(!lease.start(r, 0));
  r = kRequest;
  r.duration_ms = 0;
  CHECK(!lease.start(r, 0));
  r.duration_ms = Lease::kMaxLeaseMs + 1;
  CHECK(!lease.start(r, 0));
  r.duration_ms = Lease::kMaxLeaseMs;
  CHECK(lease.start(r, 0));
  CHECK(lease.stop());
  CHECK(lease.start(kRequest, 30));
  CHECK(lease.state() == State::awaiting_tune && lease.frequency_hz() == kHz &&
        lease.logical_channel() == 1 && lease.remaining_ms(30) == 1000);
  CHECK(!lease.start(kRequest, 50));
  CHECK(lease.poll(75, true, kGeneration, 0) == Result::no_change);
  CHECK(lease.poll(80, true, kGeneration, kOldHz) == Result::no_change);
  CHECK(lease.remaining_ms(80) == 950);
  CHECK(lease.poll(100, true, kGeneration, kHz) == Result::receiving);
  CHECK(lease.state() == State::receiving);
  CHECK(lease.poll(200, true, kGeneration, kHz) == Result::no_change);
  CHECK(lease.poll(201, true, kGeneration, kOldHz) == Result::stopped_frequency_changed);
  CHECK(lease.state() == State::idle && lease.frequency_hz() == 0 &&
        lease.logical_channel() == 0xff && lease.remaining_ms(202) == 0);
  CHECK(lease.poll(203, true, kGeneration, kHz) == Result::no_change);

  CHECK(lease.start(kRequest, 210));
  CHECK(lease.poll(220, false, kGeneration, kHz) == Result::stopped_owner_lost);
  CHECK(lease.start(kRequest, 230));
  CHECK(lease.poll(240, true, kGeneration, kHz) == Result::receiving);
  CHECK(lease.poll(250, true, kGeneration + 1, kHz) == Result::stopped_owner_lost);
  CHECK(lease.start(kRequest, 260));
  CHECK(lease.poll(1259, true, kGeneration, 0) == Result::no_change);
  CHECK(lease.poll(1260, true, kGeneration, kHz) == Result::stopped_expired);

  CHECK(lease.start(kRequest, UINT32_MAX - 199));
  CHECK(lease.poll(199, true, kGeneration, kHz) == Result::receiving);
  CHECK(lease.remaining_ms(799) == 1);
  CHECK(lease.poll(800, true, kGeneration, kHz) == Result::stopped_expired);
  CHECK(!lease.stop());

  r = kRequest;
  r.logical_channel = 0;
  CHECK(lease.start(r, 0) && lease.logical_channel() == 0);
  CHECK(lease.poll(0, true, kGeneration, kHz) == Result::receiving);
  CHECK(lease.stop() && lease.state() == State::idle && !lease.stop());
  return 0;
}
