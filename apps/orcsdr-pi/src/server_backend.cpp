#include "server_backend.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

namespace orcsdr::pi {

using rtl_tcp::Command;
using rtl_tcp::RawCommand;
using rtl_tcp::ServerState;

namespace {
constexpr const char* kTag = "orcsdr-pi";

// Named apart from ServerBackend::now_ms on purpose: an unqualified now_ms()
// inside the member would resolve to the member itself (class scope hides the
// anonymous namespace) and compile to infinite self-recursion.
uint32_t monotonic_ms() {
  using namespace std::chrono;
  return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

}  // namespace

ServerBackend::ServerBackend(Receiver& receiver, ServerRuntime& runtime, const Owner& owner)
    : receiver_(receiver), runtime_(runtime), owner_(owner) {}

void ServerBackend::iq_callback(const uint8_t* data, size_t count, void* user) {
  static_cast<ServerBackend*>(user)->push_iq(data, count);
}

void ServerBackend::push_iq(const uint8_t* data, size_t count) {
  std::lock_guard<std::mutex> guard(iq_mutex_);
  // The ring counts a lost block itself; all-or-nothing keeps IQ pairs intact.
  (void)runtime_.ring.write_block(data, count);
}

rtl_tcp::Greeting ServerBackend::greeting() {
  rtl_tcp::Greeting greeting;
  const DeviceInfo info = receiver_.info();
  greeting.tuner_type_raw = info.tuner_type;
  // librtlsdr reports 29 for most R820T/R828D dongles. With no table there is
  // nothing honest to send, and a 0 gain count makes clients refuse the server.
  greeting.gain_count = info.has_gain_table ? static_cast<uint32_t>(info.gain_count) : 29u;
  return greeting;
}

bool ServerBackend::client_connected() {
  if (!receiver_.open_p()) return false;
  if (owner_.acquire != nullptr && !owner_.acquire(owner_.user)) return false;

  SavedTuner saved;
  saved.valid = true;
  saved.manual = receiver_.gain_is_manual();
  saved.gain = receiver_.gain();
  saved.agc = receiver_.agc();
  saved.ppm = receiver_.ppm();
  saved_tuner_ = saved;

  {
    // The always-on stream is still writing the ring.
    std::lock_guard<std::mutex> guard(iq_mutex_);
    runtime_.ring.reset();
  }
  if (!receiver_.start_streaming(&ServerBackend::iq_callback, this)) {
    if (owner_.release != nullptr) owner_.release(owner_.user);
    return false;
  }
  client_active_.store(true, std::memory_order_release);
  return true;
}

void ServerBackend::client_disconnected() {
  // No stop_streaming() here the way the Tab5 hand-over has it: on the Pi the
  // stream is the always-on one the main thread blocks in, started at open and
  // cancelled only at shutdown. Cancelling it here would leave the receiver
  // silent after the first rtl_tcp client disconnects.
  if (saved_tuner_.valid) {
    (void)receiver_.set_ppm(saved_tuner_.ppm);
    (void)receiver_.set_agc(saved_tuner_.agc);
    if (saved_tuner_.manual) (void)receiver_.set_gain(saved_tuner_.gain);
    (void)receiver_.set_gain_mode(saved_tuner_.manual);
    saved_tuner_.valid = false;
  }
  client_active_.store(false, std::memory_order_release);
  if (owner_.release != nullptr) owner_.release(owner_.user);
}

void ServerBackend::apply(const RawCommand& command) {
  switch (command.id) {
    case static_cast<uint8_t>(Command::set_frequency):
      if (!receiver_.set_frequency(command.parameter))
        runtime_.stats.last_errno.store(1, std::memory_order_relaxed);
      break;
    case static_cast<uint8_t>(Command::set_sample_rate):
      // librtlsdr changes the rate live; no restart is needed the way the Tab5's
      // driver needs one.
      if (!receiver_.set_sample_rate(command.parameter))
        runtime_.commands_unsupported.fetch_add(1, std::memory_order_relaxed);
      break;
    case static_cast<uint8_t>(Command::set_gain_mode):
      if (!receiver_.set_gain_mode(command.parameter != 0))
        runtime_.stats.last_errno.store(1, std::memory_order_relaxed);
      break;
    case static_cast<uint8_t>(Command::set_gain):
      if (!receiver_.set_gain(static_cast<int16_t>(command.parameter)))
        runtime_.stats.last_errno.store(1, std::memory_order_relaxed);
      break;
    case static_cast<uint8_t>(Command::set_freq_correction):
      if (!receiver_.set_ppm(static_cast<int32_t>(command.parameter)))
        runtime_.stats.last_errno.store(1, std::memory_order_relaxed);
      break;
    case static_cast<uint8_t>(Command::set_agc_mode):
      if (!receiver_.set_agc(command.parameter != 0))
        runtime_.stats.last_errno.store(1, std::memory_order_relaxed);
      break;
    case static_cast<uint8_t>(Command::set_direct_sampling):
      if (!receiver_.set_direct_sampling(static_cast<int>(command.parameter)))
        runtime_.stats.last_errno.store(1, std::memory_order_relaxed);
      break;
    case static_cast<uint8_t>(Command::set_offset_tuning):
      if (!receiver_.set_offset_tuning(command.parameter != 0))
        runtime_.stats.last_errno.store(1, std::memory_order_relaxed);
      break;
    case static_cast<uint8_t>(Command::set_gain_by_index):
      if (!receiver_.set_gain_by_index(command.parameter))
        runtime_.commands_unsupported.fetch_add(1, std::memory_order_relaxed);
      break;
    default:
      // IF gain, test mode, crystal trims and the bias tee. The bias tee powers
      // the hat's own upconverter and is never switched by a remote client.
      runtime_.commands_unsupported.fetch_add(1, std::memory_order_relaxed);
      break;
  }
}

size_t ServerBackend::read_iq(uint8_t* destination, size_t max_bytes) {
  std::lock_guard<std::mutex> guard(iq_mutex_);
  return runtime_.ring.read(destination, max_bytes);
}

bool ServerBackend::session_alive() { return receiver_.open_p(); }
bool ServerBackend::stop_requested() { return stop_.load(std::memory_order_relaxed); }
uint32_t ServerBackend::now_ms() { return monotonic_ms(); }
void ServerBackend::sleep_ms(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

void ServerBackend::on_state(ServerState state) {
  runtime_.state.store(static_cast<uint8_t>(state), std::memory_order_release);
  std::fprintf(stderr, "%s: rtl_tcp state=%s\n", kTag, rtl_tcp::server_state_name(state));
}

rtl_tcp::ServerState run_server(ServerBackend& backend, const char* bind, uint16_t port) {
  rtl_tcp::ServerConfig config;
  std::strncpy(config.bind_host, bind, sizeof(config.bind_host) - 1);
  config.port = port;
  // The loop keeps its own counters; the status page reads the ring's.
  return rtl_tcp::run_server(config, backend, backend.stats());
}

}  // namespace orcsdr::pi