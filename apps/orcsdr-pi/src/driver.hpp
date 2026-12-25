#pragma once

// Receiver port for the Raspberry Pi: librtlsdr behind the same shape of
// interface the Tab5 gets from its esp-rtl-sdr driver. One implementation, used
// both by the local DSP thread and by the rtl_tcp server backend.
//
// Ownership is the caller's: exactly one of the DSP thread or the rtl_tcp server
// holds the dongle at a time, and that is what start/stop_streaming decides.
// The bias tee is an accessory: it is set locally and a remote client never
// switches it.

#include <rtl-sdr.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace orcsdr::pi {

// librtlsdr's tuner index. rtl_tcp carries the raw value, so the greeting is
// built from this and not from a profile name.
inline uint32_t rtl_tcp_tuner_type(int tuner_index) {
  switch (tuner_index) {
    case RTLSDR_TUNER_E4000: return 1u;
    case RTLSDR_TUNER_R820T: return 5u;
    case RTLSDR_TUNER_R828D: return 6u;
    default: return 0u;
  }
}

// Rates the UI offers. These are choices, not a second limit: librtlsdr applies
// its own supported-rate check and our own rule is never stricter than its.
constexpr uint32_t kDefaultRate = 240000;  // the remote-Pi default, 3.84 Mbit/s
constexpr uint32_t kDefaultFrequency = 100000000;
constexpr int kMaxGainSteps = 64;
constexpr uint32_t kMaxFrequencyHz = 3800000000u;
constexpr int kMinPpm = -200;
constexpr int kMaxPpm = 200;
// 15, rtl_test's own count on this HAT: librtlsdr 2.0.2 does not clamp
// buf_num (the old 0.6git lib clamped 32 to 16), and 32 zero-copy buffers of
// the default 256 KiB never complete a single URB here. rtl_tcp parity is 16
// effective buffers either way.
constexpr uint32_t kMaxAsyncBuffers = 15;

struct DeviceInfo {
  bool present = false;
  std::string product;
  std::string manufacturer;
  std::string serial;
  int tuner_index = -1;
  uint32_t tuner_type = 0;  // raw rtl_tcp value (5 = R820T, 6 = R828D)
  int gain_count = 0;
  int gain_steps[kMaxGainSteps]{};  // tenths of dB, ascending as the driver reports them
  bool has_gain_table = false;
};

// A connected receiver. Move-only: one owner, one dongle.
class Receiver {
 public:
  Receiver() = default;
  ~Receiver();
  Receiver(const Receiver&) = delete;
  Receiver& operator=(const Receiver&) = delete;

  // Opens the first dongle, or `index` when one is named. `index` is 0-based;
  // -1 means "the first", so a caller with no preference passes -1.
  // Returns false when none is present or it could not be claimed.
  bool open(int index = -1);
  void close();
  bool open_p() const { return device_ != nullptr; }

  DeviceInfo info() const;

  // Tuning and gain. Each returns false when the library refused it; the
  // library's own limits are what is applied.
  bool set_frequency(uint32_t hz);
  bool set_sample_rate(uint32_t sps);
  bool set_ppm(int ppm);
  bool set_direct_sampling(int mode);
  bool set_offset_tuning(bool on);
  bool set_agc(bool on);
  bool set_gain_mode(bool manual);
  bool set_gain(int16_t tenths_db);
  bool set_gain_by_index(uint32_t index);
  bool set_bias_tee(bool on);

  uint32_t frequency_hz() const { return frequency_hz_; }
  uint32_t sample_rate_sps() const { return sample_rate_sps_; }
  int ppm() const { return ppm_; }
  int16_t gain() const { return gain_tenths_db_; }
  bool gain_is_manual() const { return gain_manual_; }
  bool agc() const { return agc_; }
  bool bias_tee() const { return bias_on_; }

  // Streaming. IQ is CU8 interleaved I/Q, as rtl_tcp carries it. `callback` runs
  // on the library's transfer thread with each block it hands over; the library
  // reports 0 on success and the buffer count on a bad argument. A null callback
  // means the local owner's own stream: blocks go to the sink set with
  // set_iq_sink() (the bridge), which is how the web UI gets IQ with no rtl_tcp
  // client connected.
  bool start_streaming(void (*callback)(const uint8_t*, size_t, void*), void* user);
  void stop_streaming();
  bool streaming() const { return streaming_.load(std::memory_order_relaxed); }

  // The bridge's sink: every block the library delivers, whether or not the
  // rtl_tcp server holds the receiver, so IQ is kept for the web UI between
  // clients. The server still wins its own blocks through its callback while a
  // client is connected.
  void set_iq_sink(void (*sink)(const uint8_t*, size_t, void*), void* user);

  // librtlsdr's own count of samples delivered, for the status page.
  uint64_t transferred_bytes() const { return transferred_.load(std::memory_order_relaxed); }
  const std::string& last_error() const { return error_; }

  // The library's transfer thread calls this with each block.
  void on_block(const uint8_t* data, size_t count);

 private:
  rtlsdr_dev_t* device_ = nullptr;

  uint32_t device_index_ = 0;
  std::atomic<bool> streaming_{false};
  std::atomic<uint64_t> transferred_{0};
  uint32_t frequency_hz_ = kDefaultFrequency;
  uint32_t sample_rate_sps_ = kDefaultRate;
  int ppm_ = 0;
  int16_t gain_tenths_db_ = 0;
  bool gain_manual_ = false;
  bool agc_ = false;
  bool bias_on_ = false;
  void (*callback_)(const uint8_t*, size_t, void*) = nullptr;
  void* callback_user_ = nullptr;
  void (*sink_)(const uint8_t*, size_t, void*) = nullptr;
  void* sink_user_ = nullptr;
  std::string error_;
};

// Clamps a wanted gain in tenths of dB onto the nearest step the tuner reports.
// With no table it returns the request unchanged: the driver is the authority.
int16_t nearest_gain_step(const DeviceInfo& info, int16_t tenths_db);

}  // namespace orcsdr::pi