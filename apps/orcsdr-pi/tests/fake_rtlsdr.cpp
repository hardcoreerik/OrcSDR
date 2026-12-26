// A dongle made of code, for the host tests: the rtlsdr_* calls the receiver uses,
// a stream of blocks that say which frequency they came from, and an unplug switch.

#include "fake_rtlsdr.hpp"

#include <rtl-sdr.h>

#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

namespace fake_rtlsdr {
std::atomic<int> bias{0};
std::atomic<int> agc{0};
std::atomic<uint32_t> frequency_hz{0};
std::atomic<uint32_t> sample_rate_sps{0};
std::atomic<bool> unplugged{false};
}  // namespace fake_rtlsdr

namespace {
std::atomic<bool> g_streaming{false};
std::atomic<bool> g_cancel{false};
int g_device = 0;
constexpr int kGains[] = {0, 90, 297, 496};
}  // namespace

extern "C" {

uint32_t rtlsdr_get_device_count(void) { return 1; }

int rtlsdr_open(rtlsdr_dev_t** dev, uint32_t) {
  *dev = reinterpret_cast<rtlsdr_dev_t*>(&g_device);
  return 0;
}
int rtlsdr_close(rtlsdr_dev_t*) { return 0; }

int rtlsdr_get_device_usb_strings(uint32_t, char* manufact, char* product, char* serial) {
  std::strcpy(manufact, "Fake");
  std::strcpy(product, "Dongle");
  std::strcpy(serial, "SN1");
  return 0;
}
enum rtlsdr_tuner rtlsdr_get_tuner_type(rtlsdr_dev_t*) { return RTLSDR_TUNER_R820T; }
int rtlsdr_get_tuner_gains(rtlsdr_dev_t*, int* gains) {
  if (gains != nullptr) std::memcpy(gains, kGains, sizeof(kGains));
  return 4;
}

int rtlsdr_set_center_freq(rtlsdr_dev_t*, uint32_t freq) {
  fake_rtlsdr::frequency_hz = freq;
  return 0;
}
int rtlsdr_set_sample_rate(rtlsdr_dev_t*, uint32_t rate) {
  // librtlsdr's own check.
  if (rate <= 225000 || rate > 3200000 || (rate > 300000 && rate <= 900000)) return -22;
  fake_rtlsdr::sample_rate_sps = rate;
  return 0;
}
int rtlsdr_set_freq_correction(rtlsdr_dev_t*, int) { return 0; }
int rtlsdr_set_direct_sampling(rtlsdr_dev_t*, int) { return 0; }
int rtlsdr_set_offset_tuning(rtlsdr_dev_t*, int) { return 0; }
int rtlsdr_set_agc_mode(rtlsdr_dev_t*, int on) {
  fake_rtlsdr::agc = on;
  return 0;
}
int rtlsdr_set_tuner_gain_mode(rtlsdr_dev_t*, int) { return 0; }
int rtlsdr_set_tuner_gain(rtlsdr_dev_t*, int) { return 0; }
int rtlsdr_set_bias_tee(rtlsdr_dev_t*, int on) {
  fake_rtlsdr::bias = on;
  return 0;
}
int rtlsdr_reset_buffer(rtlsdr_dev_t*) { return 0; }

int rtlsdr_read_async(rtlsdr_dev_t*, rtlsdr_read_async_cb_t cb, void* ctx, uint32_t, uint32_t) {
  g_cancel = false;
  g_streaming = true;
  std::vector<unsigned char> block(fake_rtlsdr::kBlockBytes);
  while (!g_cancel && !fake_rtlsdr::unplugged) {
    // The first half is on the frequency at the start of the block and the rest on
    // the one at its end, like a transfer that a tune lands in the middle of.
    const size_t half = block.size() / 2;
    std::memset(block.data(), static_cast<int>(fake_rtlsdr::frequency_hz / 1000000), half);
    std::this_thread::sleep_for(std::chrono::milliseconds(fake_rtlsdr::kBlockMs));
    std::memset(block.data() + half, static_cast<int>(fake_rtlsdr::frequency_hz / 1000000), half);
    cb(block.data(), static_cast<uint32_t>(block.size()), ctx);
  }
  g_streaming = false;
  return fake_rtlsdr::unplugged ? -1 : 0;
}
int rtlsdr_cancel_async(rtlsdr_dev_t*) {
  if (!g_streaming) return -2;
  g_cancel = true;
  return 0;
}

}  // extern "C"
