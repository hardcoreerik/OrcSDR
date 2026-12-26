// Host test of the Pi driver port: the gain-step clamp, the tuner-type mapping
// rtl_tcp reports, and the guards that keep a bad request from reaching
// librtlsdr. A receiver with no dongle open is the case that can be checked
// without hardware; the live path is measured on the Pi.

#include "driver.hpp"

#include <cstdio>
#include <string>

using namespace orcsdr::pi;

static int g_failures = 0;
#define CHECK(cond)                                          \
  do {                                                       \
    if (!(cond)) {                                           \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                          \
    }                                                        \
  } while (0)

static void test_nearest_gain_step() {
  DeviceInfo info;
  info.present = true;
  info.has_gain_table = true;
  const int steps[] = {0, 100, 200, 300, 400, 496, 580, 600};
  for (int i = 0; i < 8; ++i) info.gain_steps[i] = steps[i];
  info.gain_count = 8;

  CHECK(nearest_gain_step(info, 0) == 0);
  CHECK(nearest_gain_step(info, 296) == 300);
  CHECK(nearest_gain_step(info, 249) == 200);  // 249 is nearer 200 than 300
  CHECK(nearest_gain_step(info, 250) == 200);  // a tie takes the lower step, first found
  CHECK(nearest_gain_step(info, 599) == 600);
  CHECK(nearest_gain_step(info, -50) == 0);    // below the table clamps to its floor
  CHECK(nearest_gain_step(info, 9999) == 600);

  DeviceInfo empty;
  CHECK(nearest_gain_step(empty, 123) == 123);  // no table: the driver decides
}

static void test_tuner_type() {
  CHECK(rtl_tcp_tuner_type(RTLSDR_TUNER_E4000) == 1u);
  CHECK(rtl_tcp_tuner_type(RTLSDR_TUNER_R820T) == 5u);
  CHECK(rtl_tcp_tuner_type(RTLSDR_TUNER_R828D) == 6u);
  CHECK(rtl_tcp_tuner_type(RTLSDR_TUNER_UNKNOWN) == 0u);
}

static void test_closed_receiver() {
  Receiver receiver;
  CHECK(!receiver.open_p());
  CHECK(!receiver.streaming());

  const DeviceInfo info = receiver.info();
  CHECK(!info.present);
  CHECK(!info.has_gain_table);

  // Nothing is open, so every setter reports the refusal instead of crashing.
  CHECK(!receiver.set_frequency(145000000));
  CHECK(!receiver.set_sample_rate(960000));
  CHECK(!receiver.set_ppm(10));
  CHECK(!receiver.set_gain(100));
  CHECK(!receiver.set_gain_mode(true));
  CHECK(!receiver.set_agc(true));
  CHECK(!receiver.set_bias_tee(true));
  CHECK(!receiver.start_streaming(nullptr, nullptr));
  receiver.stop_streaming();  // a stop with nothing streaming is harmless
  CHECK(receiver.transferred_bytes() == 0);
}

static bool contains(const std::string& haystack, const std::string& needle) {
  return haystack.find(needle) != std::string::npos;
}

static void test_guards() {
  Receiver receiver;
  // The frequency guard is checked before the library is touched, so it holds on
  // a closed receiver too.
  CHECK(!receiver.set_frequency(kMaxFrequencyHz + 1));
  CHECK(contains(receiver.last_error(), "3.8 GHz"));
  CHECK(!receiver.set_ppm(kMaxPpm + 1));
  CHECK(contains(receiver.last_error(), "ppm"));
  CHECK(!receiver.set_ppm(kMinPpm - 1));
  CHECK(!receiver.set_gain_by_index(0));
}

int main() {
  test_nearest_gain_step();
  test_tuner_type();
  test_closed_receiver();
  test_guards();
  if (g_failures == 0) {
    std::printf("driver: ok\n");
    return 0;
  }
  std::printf("driver: %d failure(s)\n", g_failures);
  return 1;
}