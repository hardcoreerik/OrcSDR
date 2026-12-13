#pragma once

// The web surface: a small threaded HTTP/1.1 server, no framework. It answers a
// status GET, a set of POST forms and an IQ stream, and serves the page.
//
// Nothing here is authenticated: rtl_tcp and this server are both plaintext, so
// the bind address is the security decision (a LAN port, or a tunnel). That is
// the same rule the Tab5's rtl_tcp server follows.

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "app.hpp"

namespace orcsdr::pi {

class WebServer {
 public:
  explicit WebServer(App* app) : app_(app) {}
  ~WebServer() { stop(); }

  // Binds and starts the accept thread. `bind` is the address to listen on
  // ("0.0.0.0" for every interface, or one IPv4 address). False when the port is
  // taken or the address is unusable.
  bool start(const std::string& bind, uint16_t port);
  void stop();
  // Blocks until stop() (or a signal handler that calls it).
  void serve_until_stopped();

  uint16_t port() const { return port_; }

 private:
  void accept_loop();
  void handle_connection(int fd);
  // Answers one request. Public so a host test can drive it through a socketpair
  // without binding a port.
  struct Response {
    std::string status = "200 OK";
    std::string content_type = "text/html; charset=utf-8";
    std::string body;
    bool keep_alive = true;
  };
  Response route(const std::string& method, const std::string& path, const std::string& query,
                 const std::string& body);
  // Applies a urlencoded form (query string and body together) to the receiver.
  void apply_form(const std::string& query, const std::string& body);
  // Streams IQ to a client until it goes away or `budget_ms` runs out, so a page
  // left open costs a bounded amount of thread time.
  void stream_iq(int fd, size_t chunk_bytes, uint64_t budget_ms);

  Response status_json();
  Response page();

  App* app_;
  int listen_fd_ = -1;
  uint16_t port_ = kWebDefaultPort;
  std::atomic<bool> running_{false};
  std::thread accept_thread_;
  std::vector<int> clients_;
};

// --- helpers shared with the tests -------------------------------------------
namespace web {

// Percent-decodes `text` into `out`, in place.
void url_decode(std::string& text);
// Parses "a=1&b=2" into a map. A key repeated keeps its first value.
std::vector<std::pair<std::string, std::string>> parse_query(const std::string& query);
// Reads one request from `fd`: the request line plus headers, returning method,
// path, query and body. False on a read error or an empty line.
bool read_request(int fd, std::string* method, std::string* path, std::string* query, std::string* body);
std::string html_escape(const std::string& text);

}  // namespace web

}  // namespace orcsdr::pi