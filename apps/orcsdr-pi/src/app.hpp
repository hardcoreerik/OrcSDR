#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "driver.hpp"
#include "server_backend.hpp"

namespace orcsdr::pi {

constexpr uint32_t kWebDefaultPort = 8080;

// The Pi build owns the dongle, the rtl_tcp server and the web server, and the
// hand-over between them. The protocol, the server loop and the IQ ring are the
// Tab5 app's own code, compiled in from apps/orcsdr-tab5/ui.
//
// The rtl_tcp server takes the receiver from the local owner while a client is
// connected, exactly as it does on the Tab5; the difference is that here the
// local owner is this process's own DSP thread.
class App {
 public:
  App();
  ~App();

  void shutdown();

  // Starting is in three parts: prepare() records the settings,
  // open_receiver() opens the dongle, and start_receiver() begins streaming
  // (which blocks in the library's event loop) and starts the rtl_tcp listen
  // thread. The caller binds its own socket between open_receiver() and
  // start_receiver(), because a blocked read_async never returns.
  void prepare(uint16_t rtl_tcp_port, bool rtl_tcp_enabled, int dongle_index,
               const std::string& bind = "127.0.0.1");
  bool open_receiver();
  void start_receiver();

  // Cancels the blocking stream so start_receiver() returns. SIGINT/SIGTERM
  // call this from the signal handler; rtlsdr_cancel_async() is two integer
  // writes, so it is signal-safe. Without it nothing ever wakes the thread
  // blocked in rtlsdr_read_async() and the process keeps the dongle forever.
  void cancel_receiver() { receiver_.stop_streaming(); }

  // Ends the listen loop; SIGINT/SIGTERM call this.
  void request_stop() { server_wants_stop_.store(true, std::memory_order_relaxed); }
  bool stop_requested() const;

  // --- Receiver, used by the DSP thread and by the web API -------------------
  Receiver& receiver() { return receiver_; }
  const Receiver& receiver() const { return receiver_; }
  DeviceInfo device_info();
  DeviceInfo device_info() const;
  bool set_frequency(uint32_t hz);
  bool set_sample_rate(uint32_t sps);
  bool set_gain_mode(bool manual);
  bool set_gain(int16_t tenths_db);
  bool set_ppm(int ppm);
  bool set_agc(bool on);
  bool set_bias_tee(bool on);

  // --- rtl_tcp server --------------------------------------------------------
  bool rtl_tcp_enabled() const { return rtl_tcp_enabled_.load(std::memory_order_relaxed); }
  void set_rtl_tcp_enabled(bool enabled);
  rtl_tcp::ServerState server_state() const {
    return static_cast<rtl_tcp::ServerState>(runtime_.state.load(std::memory_order_relaxed));
  }
  bool client_active() const { return backend_.client_active(); }
  const std::string& bind() const { return bind_; }
  uint16_t rtl_tcp_port() const { return rtl_tcp_port_; }

  // --- Status ----------------------------------------------------------------
  uint64_t samples_delivered() const { return receiver_.transferred_bytes(); }
  uint64_t bytes_sent() const { return runtime_.stats.bytes_sent.load(std::memory_order_relaxed); }
  uint64_t iq_overrun_bytes() const { return backend_.overrun_bytes(); }
  uint32_t clients_accepted() const { return runtime_.stats.clients_accepted.load(std::memory_order_relaxed); }
  uint32_t clients_refused() const { return runtime_.stats.clients_refused.load(std::memory_order_relaxed); }
  uint32_t commands_unsupported() const {
    return runtime_.commands_unsupported.load(std::memory_order_relaxed);
  }
  bool server_owns_receiver() const { return server_owns_.load(std::memory_order_relaxed); }
  std::string last_error() const {
    std::lock_guard<std::mutex> guard(error_mutex_);
    return last_error_;
  }
  void set_last_error(std::string text);

  // IQ for the local DSP thread. While a client is connected the ring belongs to
  // the server, so this returns 0 and the caller reports why.
  size_t read_local_iq(uint8_t* destination, size_t max_bytes);

  // Every received block arrives here. The ring is what the web side pulls from,
  // and what the rtl_tcp server sends while a client is connected.
  void push_local_iq(const uint8_t* data, size_t count);

  // The bridge installs this as the receiver's callback so IQ it has not sent yet
  // is kept for the web server to pull.
  void set_iq_sink(void (*sink)(const uint8_t*, size_t, void*), void* user);

  // True while the server holds the dongle for a connected client. The DSP thread
  // stops its own stream across this hand-over.
  bool server_acquire_impl();
  void server_release_impl();

 private:
  static bool server_acquire(void* user);
  static void server_release(void* user);
  // The receiver's sink when no Bridge has installed its own: blocks go to the ring.
  static void local_iq_sink(const uint8_t* data, size_t count, void* user);
  void server_thread_main();
  // Throws away IQ taken before a tune or rate change, so nothing read afterwards
  // belongs to the old setting.
  void discard_stale_iq();

  Receiver receiver_;
  ServerRuntime runtime_;
  uint8_t ring_storage_[kIqRingBytes]{};
  int skip_blocks_ = 0;  // guarded by backend_.iq_mutex()
  ServerBackend backend_;
  std::thread server_thread_;
  std::atomic<bool> server_owns_{false};
  std::atomic<bool> rtl_tcp_enabled_{false};
  std::atomic<bool> server_wants_stop_{false};
  std::string bind_;
  std::string last_error_;
  uint16_t rtl_tcp_port_ = kServerDefaultPort;
  int dongle_index_ = -1;
  mutable std::mutex error_mutex_;
};

}  // namespace orcsdr::pi