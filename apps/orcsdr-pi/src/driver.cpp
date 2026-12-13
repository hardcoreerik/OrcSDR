#include "driver.hpp"

#include <cmath>
#include <cstdlib>

namespace orcsdr::pi {

namespace {

// librtlsdr's read callback: it runs on the library's own transfer thread and is
// called with the block just dequantised into `buf`.
void read_callback(unsigned char* buf, uint32_t len, void* user) {
  static_cast<Receiver*>(user)->on_block(buf, len);
}

}  // namespace

Receiver::~Receiver() {
  close();
}

bool Receiver::open(int index) {
  if (device_ != nullptr) return true;
  const uint32_t count = rtlsdr_get_device_count();
  const uint32_t wanted = index < 0 ? 0 : static_cast<uint32_t>(index);
  if (count == 0) {
    error_ = "no dongle detected";
    return false;
  }
  if (wanted >= count) {
    error_ = "device index " + std::to_string(wanted) + " of " + std::to_string(count);
    return false;
  }
  rtlsdr_dev_t* dev = nullptr;
  if (rtlsdr_open(&dev, wanted) != 0 || dev == nullptr) {
    error_ = "rtlsdr_open refused index " + std::to_string(wanted);
    return false;
  }
  device_ = dev;
  device_index_ = wanted;
  return true;
}

void Receiver::close() {
  if (device_ == nullptr) return;
  stop_streaming();
  rtlsdr_set_bias_tee(device_, 0);
  bias_on_ = false;
  rtlsdr_close(device_);
  device_ = nullptr;
  device_index_ = 0;
  callback_ = nullptr;
}

DeviceInfo Receiver::info() const {
  DeviceInfo out;
  if (device_ == nullptr) return out;
  char manufacturer[256]{};
  char product[256]{};
  char serial[256]{};
  // The library has no "which index is this handle" call, so the index is the
  // one this Receiver opened.
  rtlsdr_get_device_usb_strings(device_index_, manufacturer, product, serial);
  out.manufacturer = manufacturer;
  out.product = product;
  out.serial = serial;
  out.present = true;
  out.tuner_index = rtlsdr_get_tuner_type(device_);
  out.tuner_type = rtl_tcp_tuner_type(out.tuner_index);

  int steps[kMaxGainSteps]{};
  const int count = rtlsdr_get_tuner_gains(device_, steps);
  if (count > 0) {
    const int keep = count < kMaxGainSteps ? count : kMaxGainSteps;
    for (int i = 0; i < keep; ++i) out.gain_steps[i] = steps[i];
    out.gain_count = keep;
    out.has_gain_table = true;
  }
  return out;
}

bool Receiver::set_frequency(uint32_t hz) {
  if (device_ == nullptr) return false;
  if (hz > kMaxFrequencyHz) {
    error_ = "frequency above 3.8 GHz";
    return false;
  }
  if (rtlsdr_set_center_freq(device_, hz) != 0) {
    error_ = "set_center_freq refused";
    return false;
  }
  frequency_hz_ = hz;
  return true;
}

bool Receiver::set_sample_rate(uint32_t sps) {
  if (device_ == nullptr) return false;
  if (rtlsdr_set_sample_rate(device_, sps) != 0) {
    error_ = "set_sample_rate refused";
    return false;
  }
  sample_rate_sps_ = sps;
  return true;
}

bool Receiver::set_ppm(int ppm) {
  if (device_ == nullptr) return false;
  if (ppm < kMinPpm || ppm > kMaxPpm) {
    error_ = "ppm outside +-200";
    return false;
  }
  if (rtlsdr_set_freq_correction(device_, ppm) != 0) {
    error_ = "set_freq_correction refused";
    return false;
  }
  ppm_ = ppm;
  return true;
}

bool Receiver::set_direct_sampling(int mode) {
  if (device_ == nullptr) return false;
  error_ = rtlsdr_set_direct_sampling(device_, mode) == 0 ? "" : "set_direct_sampling refused";
  return error_.empty();
}

bool Receiver::set_offset_tuning(bool on) {
  if (device_ == nullptr) return false;
  error_ = rtlsdr_set_offset_tuning(device_, on ? 1 : 0) == 0 ? "" : "set_offset_tuning refused";
  return error_.empty();
}

bool Receiver::set_agc(bool on) {
  if (device_ == nullptr) return false;
  if (rtlsdr_set_agc_mode(device_, on ? 1 : 0) != 0) {
    error_ = "set_agc_mode refused";
    return false;
  }
  agc_ = on;
  return true;
}

bool Receiver::set_gain_mode(bool manual) {
  if (device_ == nullptr) return false;
  if (rtlsdr_set_tuner_gain_mode(device_, manual ? 1 : 0) != 0) {
    error_ = "set_tuner_gain_mode refused";
    return false;
  }
  gain_manual_ = manual;
  return true;
}

bool Receiver::set_gain(int16_t tenths_db) {
  if (device_ == nullptr) return false;
  if (rtlsdr_set_tuner_gain(device_, tenths_db) != 0) {
    error_ = "set_tuner_gain refused";
    return false;
  }
  gain_tenths_db_ = tenths_db;
  return true;
}

bool Receiver::set_gain_by_index(uint32_t index) {
  if (device_ == nullptr) return false;
  int steps[kMaxGainSteps]{};
  const int count = rtlsdr_get_tuner_gains(device_, steps);
  if (count <= 0 || index >= static_cast<uint32_t>(count)) {
    error_ = "gain index out of range";
    return false;
  }
  return set_gain(static_cast<int16_t>(steps[index]));
}

bool Receiver::set_bias_tee(bool on) {
  if (device_ == nullptr) return false;
  if (rtlsdr_set_bias_tee(device_, on ? 1 : 0) != 0) {
    error_ = "set_bias_tee refused";
    return false;
  }
  bias_on_ = on;
  return true;
}

bool Receiver::start_streaming(void (*callback)(const uint8_t*, size_t, void*), void* user) {
  if (device_ == nullptr) return false;
  if (streaming_.load(std::memory_order_relaxed)) return true;
  callback_ = callback;
  callback_user_ = user;
  // Restart the demod's USB endpoint DMA before the first read_async. rtl_test
  // calls this "mandatory"; without it every bulk URB completes with a pipe
  // error and zero bytes on this HAT, and librtlsdr resubmits the empty
  // completions forever. The Blog V rtl_tcp does the same reset before its
  // own read_async.
  rtlsdr_reset_buffer(device_);
  // The library's own buffer geometry: buf_len 0 takes the default (16 * 32 *
  // 512 bytes), and the header requires buf_len to be a multiple of 512 and a
  // multiple of 16384 for the URB size. A hand-computed buf_len made
  // read_async allocate its buffers and then never return.
  //
  // read_async() blocks until cancelled, so the flag is set before the call
  // and cleared after it returns: stop_streaming() (and the signal handler
  // behind it) must see it true while the stream is alive, or the cancel is
  // skipped and the process holds the dongle forever.
  streaming_.store(true, std::memory_order_relaxed);
  const int rc = rtlsdr_read_async(device_, read_callback, this, kMaxAsyncBuffers, 0);
  streaming_.store(false, std::memory_order_relaxed);
  if (rc != 0) {
    error_ = "rtlsdr_read_async returned " + std::to_string(rc);
    return false;
  }
  return true;
}

void Receiver::stop_streaming() {
  if (device_ == nullptr) return;
  // No flag gate: this runs from a signal handler while read_async is still
  // blocking, and cancel_async is a no-op (returns -2) when nothing streams.
  rtlsdr_cancel_async(device_);
  streaming_.store(false, std::memory_order_relaxed);
  callback_ = nullptr;
}

void Receiver::set_iq_sink(void (*sink)(const uint8_t*, size_t, void*), void* user) {
  sink_ = sink;
  sink_user_ = user;
}

void Receiver::on_block(const uint8_t* data, size_t count) {
  transferred_.fetch_add(count, std::memory_order_relaxed);
  if (callback_ != nullptr) {
    callback_(data, count, callback_user_);
  } else if (sink_ != nullptr) {
    sink_(data, count, sink_user_);
  }
}

int16_t nearest_gain_step(const DeviceInfo& info, int16_t tenths_db) {
  if (!info.has_gain_table) return tenths_db;
  int best = info.gain_steps[0];
  int best_distance = std::abs(info.gain_steps[0] - tenths_db);
  for (int i = 1; i < info.gain_count; ++i) {
    const int distance = std::abs(info.gain_steps[i] - tenths_db);
    if (distance < best_distance) {
      best_distance = distance;
      best = info.gain_steps[i];
    }
  }
  return static_cast<int16_t>(best);
}

}  // namespace orcsdr::pi