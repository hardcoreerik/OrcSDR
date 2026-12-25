#include "web_server.hpp"

#include <sys/socket.h>

#include <cstdlib>
#include <string>

#include "http_pages.hpp"
#include "status.hpp"

namespace orcsdr::pi {

// What each route answers. The socket code above stays about sockets; this file
// is about what the Pi serves.

WebServer::Response WebServer::route(const std::string& method, const std::string& path,
                                     const std::string& query, const std::string& body) {
  if (method == "GET" && (path == "/" || path == "/index.html")) return page();
  if (method == "GET" && path == "/api/status") return status_json();
  // A form posts urlencoded key=value pairs, in the query string or in the body.
  if (method == "POST") {
    std::string form = query;
    if (!form.empty() && !body.empty()) form += "&";
    form += body;
    for (const auto& pair : web::parse_query(form)) {
      const std::string& key = pair.first;
      const std::string& value = pair.second;
      if (key == "frequency") {
        app_->set_frequency(static_cast<uint32_t>(::strtoul(value.c_str(), nullptr, 10)));
      } else if (key == "rate") {
        app_->set_sample_rate(static_cast<uint32_t>(::strtoul(value.c_str(), nullptr, 10)));
      } else if (key == "gain_mode") {
        app_->set_gain_mode(value == "manual");
      } else if (key == "gain") {
        app_->set_gain(static_cast<int16_t>(::strtol(value.c_str(), nullptr, 10)));
      } else if (key == "ppm") {
        app_->set_ppm(static_cast<int>(::strtol(value.c_str(), nullptr, 10)));
      } else if (key == "agc") {
        app_->set_agc(value == "on");
      } else if (key == "bias") {
        app_->set_bias_tee(value == "on");
      } else if (key == "rtl_tcp") {
        app_->set_rtl_tcp_enabled(value == "on");
      }
    }
    Response response;
    response.content_type = "application/json";
    response.body = "{\"ok\":true}";
    return response;
  }

  Response response;
  response.status = "404 Not Found";
  response.content_type = "text/plain; charset=utf-8";
  response.body = "not found\n";
  return response;
}

WebServer::Response WebServer::status_json() {
  Response response;
  response.content_type = "application/json";
  response.body = status::json(*app_);
  return response;
}

WebServer::Response WebServer::page() {
  Response response;
  response.body = http::index_page();
  return response;
}

void WebServer::stream_iq(int fd, size_t chunk_bytes, uint64_t budget_ms) {
  static const char kHead[] =
      "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
      "Cache-Control: no-store\r\nConnection: close\r\n\r\n";
  if (::send(fd, kHead, sizeof(kHead) - 1, MSG_NOSIGNAL) != static_cast<ssize_t>(sizeof(kHead) - 1)) return;
  std::vector<uint8_t> buffer(chunk_bytes);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(budget_ms);
  while (running_.load(std::memory_order_relaxed) && std::chrono::steady_clock::now() < deadline) {
    const size_t got = app_->read_local_iq(buffer.data(), buffer.size());
    if (got == 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      continue;
    }
    size_t sent = 0;
    while (sent < got) {
      const ssize_t wrote = ::send(fd, buffer.data() + sent, got - sent, MSG_NOSIGNAL);
      if (wrote <= 0) return;  // the client went away
      sent += static_cast<size_t>(wrote);
    }
  }
}

}  // namespace orcsdr::pi
