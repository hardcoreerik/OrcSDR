#include "web_server.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>


namespace orcsdr::pi {

namespace {
constexpr int kClientTimeoutMs = 10000;
}  // namespace

namespace web {

namespace {
constexpr size_t kMaxRequestBytes = 8192;
constexpr size_t kMaxBodyBytes = 4096;
}  // namespace

void url_decode(std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size()) {
      const int high = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10;
      }(text[i + 1]);
      const int low = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10;
      }(text[i + 2]);
      out.push_back(static_cast<char>((high << 4) | low));
      i += 2;
    } else if (text[i] == '+') {
      out.push_back(' ');
    } else {
      out.push_back(text[i]);
    }
  }
  text.swap(out);
}

std::vector<std::pair<std::string, std::string>> parse_query(const std::string& query) {
  std::vector<std::pair<std::string, std::string>> pairs;
  size_t start = 0;
  while (start <= query.size()) {
    const size_t amp = query.find('&', start);
    const std::string item = query.substr(start, amp == std::string::npos ? std::string::npos : amp - start);
    if (!item.empty()) {
      const size_t eq = item.find('=');
      std::string key = item.substr(0, eq);
      std::string value = eq == std::string::npos ? std::string() : item.substr(eq + 1);
      url_decode(key);
      url_decode(value);
      bool seen = false;
      for (const auto& pair : pairs) {
        if (pair.first == key) {
          seen = true;
          break;
        }
      }
      if (!seen) pairs.emplace_back(std::move(key), std::move(value));
    }
    if (amp == std::string::npos) break;
    start = amp + 1;
  }
  return pairs;
}

bool read_request(int fd, std::string* method, std::string* path, std::string* query, std::string* body) {
  std::string head;
  char buffer[1024];
  size_t header_end = std::string::npos;
  while (head.size() < kMaxRequestBytes) {
    const ssize_t got = ::read(fd, buffer, sizeof(buffer));
    if (got <= 0) break;
    head.append(buffer, static_cast<size_t>(got));
    header_end = head.find("\r\n\r\n");
    if (header_end != std::string::npos) break;
  }
  if (header_end == std::string::npos) return false;

  const std::string head_text = head.substr(0, header_end);
  const std::string rest = head.substr(header_end + 4);

  const size_t line_end = head_text.find("\r\n");
  const std::string request_line =
      line_end == std::string::npos ? head_text : head_text.substr(0, line_end);
  const size_t sp1 = request_line.find(' ');
  const size_t sp2 = sp1 == std::string::npos ? std::string::npos : request_line.find(' ', sp1 + 1);
  if (sp1 == std::string::npos || sp2 == std::string::npos) return false;
  *method = request_line.substr(0, sp1);
  const std::string target = request_line.substr(sp1 + 1, sp2 - sp1 - 1);
  const size_t qmark = target.find('?');
  if (qmark == std::string::npos) {
    *path = target;
    query->clear();
  } else {
    *path = target.substr(0, qmark);
    *query = target.substr(qmark + 1);
  }

  // Content-Length, if the request carried a body.
  size_t content_length = 0;
  size_t scan = line_end == std::string::npos ? 0 : line_end + 2;
  while (scan < head_text.size()) {
    const size_t eol = head_text.find("\r\n", scan);
    const std::string line =
        eol == std::string::npos ? head_text.substr(scan) : head_text.substr(scan, eol - scan);
    if (line.size() > 14 && ::strncasecmp(line.c_str(), "content-length:", 15) == 0) {
      content_length = static_cast<size_t>(::strtoul(line.c_str() + 15, nullptr, 10));
      if (content_length > kMaxBodyBytes) content_length = kMaxBodyBytes;
    }
    if (eol == std::string::npos) break;
    scan = eol + 2;
  }

  body->assign(rest);
  while (body->size() < content_length) {
    const ssize_t got = ::read(fd, buffer, sizeof(buffer));
    if (got <= 0) break;
    body->append(buffer, static_cast<size_t>(got));
  }
  if (body->size() > content_length) body->resize(content_length);
  return true;
}

std::string html_escape(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out.push_back(c); break;
    }
  }
  return out;
}

}  // namespace web

bool WebServer::start(const std::string& bind, uint16_t port) {
  port_ = port;
  listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
  if (listen_fd_ < 0) return false;
  int one = 1;
  ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  if (bind.empty() || bind == "0.0.0.0") {
    address.sin_addr.s_addr = htonl(INADDR_ANY);
  } else if (::inet_pton(AF_INET, bind.c_str(), &address.sin_addr) != 1) {
    ::close(listen_fd_);
    listen_fd_ = -1;
    return false;
  }
  if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
      ::listen(listen_fd_, 8) != 0) {
    ::close(listen_fd_);
    listen_fd_ = -1;
    return false;
  }
  running_.store(true, std::memory_order_relaxed);
  accept_thread_ = std::thread(&WebServer::accept_loop, this);
  return true;
}

void WebServer::stop() {
  if (!running_.exchange(false, std::memory_order_relaxed)) {
    if (accept_thread_.joinable()) accept_thread_.join();
    return;
  }
  if (listen_fd_ >= 0) {
    ::shutdown(listen_fd_, SHUT_RDWR);
    ::close(listen_fd_);
    listen_fd_ = -1;
  }
  if (accept_thread_.joinable()) accept_thread_.join();
}

void WebServer::accept_loop() {
  while (running_.load(std::memory_order_relaxed)) {
    pollfd watch{listen_fd_, POLLIN, 0};
    const int ready = ::poll(&watch, 1, 200);
    if (ready <= 0) continue;
    const int fd = ::accept(listen_fd_, nullptr, nullptr);
    if (fd < 0) continue;
    int one = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    // One connection is served at a time, so a silent one must not hold the rest.
    timeval limit{kClientTimeoutMs / 1000, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
    handle_connection(fd);
    ::close(fd);
  }
}

void WebServer::handle_connection(int fd) {
  std::string method;
  std::string path;
  std::string query;
  std::string body;
  if (!web::read_request(fd, &method, &path, &query, &body)) return;

  if (method == "GET" && path == "/api/iq") {
    size_t chunk = 64 * 1024;
    uint64_t budget_ms = 60000;
    for (const auto& pair : web::parse_query(query)) {
      if (pair.first == "chunk") {
        const long value = ::strtol(pair.second.c_str(), nullptr, 10);
        if (value > 0 && value <= 512 * 1024) chunk = static_cast<size_t>(value);
      } else if (pair.first == "ms") {
        const long value = ::strtol(pair.second.c_str(), nullptr, 10);
        if (value > 0 && value <= 600000) budget_ms = static_cast<uint64_t>(value);
      }
    }
    stream_iq(fd, chunk, budget_ms);
    return;
  }

  const Response response = route(method, path, query, body);
  std::string head;
  head += "HTTP/1.1 ";
  head += response.status;
  head += "\r\n";
  head += "Content-Type: ";
  head += response.content_type;
  head += "\r\n";
  head += "Content-Length: ";
  head += std::to_string(response.body.size());
  head += "\r\n";
  head += "Connection: close\r\n";  // one request per connection: accept_loop() closes it
  head += "\r\n";
  head += response.body;

  size_t sent = 0;
  while (sent < head.size()) {
    const ssize_t wrote = ::send(fd, head.data() + sent, head.size() - sent, MSG_NOSIGNAL);
    if (wrote <= 0) break;
    sent += static_cast<size_t>(wrote);
  }
}

}  // namespace orcsdr::pi
