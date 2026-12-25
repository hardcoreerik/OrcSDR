#pragma once

// The bridge: the receiver and the rtl_tcp server behind a line-oriented socket
// that the web server in web/ talks to. One JSON status line out, one command per
// line in, and IQ blocks the web server pulls when it wants a spectrum or audio.
//
// It is a separate binary from orcsdr-pi (which carries its own HTTP page) so the
// two never fight over the dongle: whichever one is running owns it.

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "app.hpp"

namespace orcsdr::pi {

// Reads the whole of `text` as a switch: "on"/"1" or "off"/"0". Anything else is
// refused, so a misspelt value never switches something on.
bool parse_switch(const std::string& text, bool* on);
// Reads the whole of `text` as a decimal number inside [low, high].
bool parse_number(const std::string& text, long long low, long long high, long long* value);

class Bridge {
 public:
  explicit Bridge(App& app) : app_(app) {}
  ~Bridge() { stop(); }

  // Listens on `port` and serves until stop(). False when the port is taken.
  bool start(uint16_t port);
  void stop();

  uint16_t port() const { return port_; }

  // The receiver's IQ sink: every block from the always-on stream arrives here.
  // It goes to the App ring (the web side pulls from it) and, while an rtl_tcp
  // client holds the receiver, to the client copy as well, because the ring then
  // belongs to the server and read_local_iq() returns nothing.
  void route_iq(const uint8_t* data, size_t count);

  void pump_client_iq(const uint8_t* data, size_t count);

 private:
  void accept_loop();
  void serve_client(int fd);
  // One command line from the web server, applied to the receiver.
  void apply_command(const std::string& line);
  void send_status(int fd);
  void send_iq(int fd, size_t max_bytes);

  App& app_;
  int listen_fd_ = -1;
  uint16_t port_ = 0;
  std::atomic<bool> running_{false};
  std::thread accept_thread_;
  std::mutex client_fd_mutex_;
  int client_fd_ = -1;  // the connected web server, so stop() can end its blocking read

  // IQ comes from the App's own ring, which the library's transfer thread fills
  // and which read_local_iq() drains. A client that is connected holds that ring
  // for the server, so the bridge serves it from its own copy while that lasts.
  std::vector<uint8_t> client_iq_;
  size_t client_head_ = 0;
  size_t client_tail_ = 0;
  size_t client_pending_ = 0;
  std::mutex client_mutex_;
  static constexpr size_t kIqCapacity = 4u * 1024u * 1024u;  // about 1.7 s at 2.4 MS/s
};

}  // namespace orcsdr::pi