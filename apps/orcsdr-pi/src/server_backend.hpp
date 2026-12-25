#pragma once

// The rtl_tcp server side of the Pi port: a ServerBackend over the local
// librtlsdr receiver, plus the queue that carries IQ from the library's transfer
// thread to the socket.
//
// It reuses the Tab5 app's own protocol and server loop (rtl_tcp_protocol,
// rtl_tcp_server_session, rtl_tcp_iq_ring) unchanged. What it adds is the driver
// port underneath and one rule the Tab5 does not need: the bias tee is never
// switched by a remote client, because on a Pi it powers the hat's own
// upconverter and a client that cannot read it back would leave it stuck.

#include <rtl-sdr.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

#include "driver.hpp"
#include "rtl_tcp_iq_ring.hpp"
#include "rtl_tcp_server_session.hpp"

namespace orcsdr::pi {

constexpr size_t kIqRingBytes = 1024 * 1024;  // about 0.43 s at 2.4 MS/s
constexpr uint32_t kServerDefaultPort = 1234;

// The tuner state the local owner had before a client arrived. A client's gain,
// AGC and ppm are not its own: they change the shared dongle, so they are put
// back when it leaves.
struct SavedTuner {
  bool valid = false;
  bool manual = false;
  int16_t gain = 0;
  bool agc = false;
  int ppm = 0;
};

struct ServerRuntime {
  rtl_tcp::ServerStats stats;
  rtl_tcp::IqRing ring;
  std::atomic<uint8_t> state{static_cast<uint8_t>(rtl_tcp::ServerState::stopped)};
  std::atomic<uint32_t> commands_unsupported{0};
};

// Serves one Receiver. `ring` and `stats` are the caller's so the status page can
// read them without touching the server. `acquire` and `release` move the dongle
// between the local owner and a connected client; both may be null when nothing
// else uses the receiver.
class ServerBackend final : public rtl_tcp::ServerBackend {
 public:
  struct Owner {
    bool (*acquire)(void* user);
    void (*release)(void* user);
    void* user;
    Owner() : acquire(nullptr), release(nullptr), user(nullptr) {}
  };

  ServerBackend(Receiver& receiver, ServerRuntime& runtime, const Owner& owner = Owner());

  // The owner is set after construction because it names the App that owns this
  // backend, and that App is still being built when the constructor runs.
  void set_owner(const Owner& owner) { owner_ = owner; }

  rtl_tcp::Greeting greeting() override;
  bool client_connected() override;
  void client_disconnected() override;
  void apply(const rtl_tcp::RawCommand& command) override;
  size_t read_iq(uint8_t* destination, size_t max_bytes) override;
  bool session_alive() override;
  bool stop_requested() override;
  uint32_t now_ms() override;
  void sleep_ms(uint32_t ms) override;
  void on_state(rtl_tcp::ServerState state) override;

  // Called from the driver's transfer thread with each block.
  void push_iq(const uint8_t* data, size_t count);

  // The stats the status page reads. run_server() fills them.
  rtl_tcp::ServerStats& stats() { return runtime_.stats; }
  uint64_t overrun_bytes() const { return runtime_.ring.overrun_bytes(); }

  // A client is connected and holds the receiver.
  bool client_active() const { return client_active_.load(std::memory_order_relaxed); }

  // The mutex both the library's transfer thread and the socket thread take
  // before touching the ring. The local DSP thread takes it to drain IQ while
  // nothing is connected.
  std::mutex& iq_mutex() { return iq_mutex_; }

  // Ends the current run_server call; the App arms it again for the next listen.
  void request_stop() { stop_.store(true, std::memory_order_relaxed); }
  // run_server() checks the flag every 100 ms and never clears it, so a stop
  // latched between sessions would make the next run exit the moment it bound.
  void clear_stop() { stop_.store(false, std::memory_order_relaxed); }

 private:
  static void iq_callback(const uint8_t* data, size_t count, void* user);

  Receiver& receiver_;
  ServerRuntime& runtime_;
  Owner owner_;
  SavedTuner saved_tuner_;
  std::atomic<bool> stop_{false};
  std::atomic<bool> client_active_{false};
  std::mutex iq_mutex_;  // the library thread and the socket thread both touch the ring
};

// Binds and serves until stop_requested(). Returns the final state, or failed
// when the port could not be bound.
rtl_tcp::ServerState run_server(ServerBackend& backend, const char* bind, uint16_t port);

}  // namespace orcsdr::pi