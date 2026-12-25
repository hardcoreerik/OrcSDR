#include "app.hpp"

#include <cstdarg>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace orcsdr::pi {

namespace {
constexpr const char* kTag = "orcsdr-pi";

void log(const char* format, ...) {
  char text[256];
  va_list args;
  va_start(args, format);
  std::vsnprintf(text, sizeof(text), format, args);
  va_end(args);
  std::fprintf(stderr, "%s: %s\n", kTag, text);
}
}  // namespace

App::App() : backend_(receiver_, runtime_) {
  runtime_.ring.init(ring_storage_, kIqRingBytes);
  ServerBackend::Owner owner;
  owner.acquire = &App::server_acquire;
  owner.release = &App::server_release;
  owner.user = this;
  backend_.set_owner(owner);
  receiver_.set_iq_sink(&App::local_iq_sink, this);
}

void App::local_iq_sink(const uint8_t* data, size_t count, void* user) {
  static_cast<App*>(user)->push_local_iq(data, count);
}

App::~App() {
  shutdown();
}

bool App::server_acquire(void* user) {
  return static_cast<App*>(user)->server_acquire_impl();
}

void App::server_release(void* user) {
  static_cast<App*>(user)->server_release_impl();
}

void App::prepare(uint16_t rtl_tcp_port, bool rtl_tcp_enabled, int dongle_index, const std::string& bind) {
  bind_ = bind;
  rtl_tcp_port_ = rtl_tcp_port;
  rtl_tcp_enabled_.store(rtl_tcp_enabled, std::memory_order_relaxed);
  dongle_index_ = dongle_index;
}

bool App::open_receiver() {
  if (!receiver_.open(dongle_index_)) {
    set_last_error(receiver_.last_error());
    log("open failed: %s", receiver_.last_error().c_str());
    return false;
  }
  const DeviceInfo info = receiver_.info();
  log("dongle: %s %s tuner=%s gains=%d", info.manufacturer.c_str(), info.product.c_str(),
      rtl_tcp::tuner_type_name(info.tuner_type), info.gain_count);
  (void)receiver_.set_frequency(kDefaultFrequency);
  (void)receiver_.set_sample_rate(kDefaultRate);
  return true;
}

void App::start_receiver() {
  // The rtl_tcp listen thread starts first: start_streaming() blocks in the
  // library's event loop until the stream is cancelled, so a thread started
  // after it never runs and port 1234 is never bound.
  server_thread_ = std::thread(&App::server_thread_main, this);
  if (stop_requested()) return;  // a signal came in before there was a stream to cancel
  // Stream from open: the blocks feed the ring the bridge and the server both
  // pull from, and an rtl_tcp client takes the receiver over while connected.
  if (!receiver_.start_streaming(nullptr, nullptr)) {
    log("initial stream failed: %s", receiver_.last_error().c_str());
  }
}

void App::shutdown() {
  server_wants_stop_.store(true, std::memory_order_relaxed);
  backend_.request_stop();
  if (server_thread_.joinable()) server_thread_.join();
  receiver_.close();
}

DeviceInfo App::device_info() {
  return receiver_.info();
}

DeviceInfo App::device_info() const {
  return receiver_.info();
}

bool App::set_frequency(uint32_t hz) {
  const bool ok = receiver_.set_frequency(hz);
  if (ok) {
    discard_stale_iq();
  } else {
    set_last_error(receiver_.last_error());
  }
  return ok;
}

bool App::set_sample_rate(uint32_t sps) {
  const bool ok = receiver_.set_sample_rate(sps);
  if (ok) {
    discard_stale_iq();
  } else {
    set_last_error(receiver_.last_error());
  }
  return ok;
}

bool App::set_gain_mode(bool manual) {
  const bool ok = receiver_.set_gain_mode(manual);
  if (!ok) set_last_error(receiver_.last_error());
  return ok;
}

bool App::set_gain(int16_t tenths_db) {
  const bool ok = receiver_.set_gain(tenths_db);
  if (!ok) set_last_error(receiver_.last_error());
  return ok;
}

bool App::set_ppm(int ppm) {
  const bool ok = receiver_.set_ppm(ppm);
  if (!ok) set_last_error(receiver_.last_error());
  return ok;
}

bool App::set_agc(bool on) {
  const bool ok = receiver_.set_agc(on);
  if (!ok) set_last_error(receiver_.last_error());
  return ok;
}

bool App::set_bias_tee(bool on) {
  const bool ok = receiver_.set_bias_tee(on);
  if (!ok) set_last_error(receiver_.last_error());
  return ok;
}

void App::set_rtl_tcp_enabled(bool enabled) {
  rtl_tcp_enabled_.store(enabled, std::memory_order_relaxed);
  // Off must close the port and drop a connected client now. On needs no wake-up:
  // the loop looks every 500 ms, and a stop here would drop a client already served.
  if (!enabled) backend_.request_stop();
}

void App::set_last_error(std::string text) {
  std::lock_guard<std::mutex> guard(error_mutex_);
  last_error_ = std::move(text);
}

size_t App::read_local_iq(uint8_t* destination, size_t max_bytes) {
  if (server_owns_.load(std::memory_order_relaxed)) return 0;  // the server holds the ring
  std::lock_guard<std::mutex> guard(backend_.iq_mutex());
  return runtime_.ring.read(destination, max_bytes);
}

void App::push_local_iq(const uint8_t* data, size_t count) {
  // A stop that arrived before the stream was running had nothing to cancel.
  if (stop_requested()) receiver_.stop_streaming();
  std::lock_guard<std::mutex> guard(backend_.iq_mutex());
  if (skip_blocks_ > 0) {
    --skip_blocks_;
    return;
  }
  (void)runtime_.ring.write_block(data, count);
}

void App::discard_stale_iq() {
  if (server_owns_.load(std::memory_order_relaxed)) return;  // the client's samples, not ours
  uint8_t scratch[4096];
  std::lock_guard<std::mutex> guard(backend_.iq_mutex());
  // Read the ring empty instead of resetting it: reset() also clears the overrun
  // count, which a recording in progress compares before and after.
  while (runtime_.ring.read(scratch, sizeof(scratch)) > 0) {
  }
  // The USB block being filled right now began before the change.
  skip_blocks_ = 1;
}

bool App::server_acquire_impl() {
  std::lock_guard<std::mutex> guard(error_mutex_);
  server_owns_.store(true, std::memory_order_release);
  return true;
}

void App::server_release_impl() {
  std::lock_guard<std::mutex> guard(error_mutex_);
  server_owns_.store(false, std::memory_order_release);
}

bool App::stop_requested() const {
  return server_wants_stop_.load(std::memory_order_relaxed);
}

void App::set_iq_sink(void (*sink)(const uint8_t*, size_t, void*), void* user) {
  receiver_.set_iq_sink(sink, user);
}

void App::server_thread_main() {
  while (!stop_requested()) {
    if (!rtl_tcp_enabled_.load(std::memory_order_relaxed)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(500));
      continue;
    }
    if (backend_.client_active()) {
      // A client still holds the dongle; the loop is inside run_server already.
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      continue;
    }
    // Clear a stop latched between sessions on the way in: run_server checks
    // the flag every 100 ms and would exit the moment it bound. The disable
    // path re-arms it to wake a serving session.
    backend_.clear_stop();
    // A disable or a shutdown between the checks above and clear_stop() would be lost.
    if (stop_requested() || !rtl_tcp_enabled_.load(std::memory_order_relaxed)) continue;
    const rtl_tcp::ServerState result = run_server(backend_, bind_.c_str(), rtl_tcp_port_);
    log("rtl_tcp state=%s port=%u", rtl_tcp::server_state_name(result), rtl_tcp_port_);
    if (result == rtl_tcp::ServerState::failed) std::this_thread::sleep_for(std::chrono::seconds(3));
  }
}

}  // namespace orcsdr::pi