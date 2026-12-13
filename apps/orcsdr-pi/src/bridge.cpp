#include "bridge.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "status.hpp"

namespace orcsdr::pi {

namespace {

void bridge_iq_sink(const uint8_t* data, size_t count, void* user) {
  static_cast<Bridge*>(user)->route_iq(data, count);
}

constexpr size_t kMaxLine = 256;
// IQ is sent base64 so a line stays printable on the socket; 3 KiB of IQ is 4 KiB
// of text, which is a comfortable read for the web side.
constexpr size_t kIqPerLine = 3072;

void write_all(int fd, const char* data, size_t size) {
  size_t sent = 0;
  while (sent < size) {
    const ssize_t wrote = ::write(fd, data + sent, size - sent);
    if (wrote <= 0) return;
    sent += static_cast<size_t>(wrote);
  }
}

void write_line(int fd, const std::string& line) {
  write_all(fd, line.data(), line.size() + 1);
}

// IQ as base64, one line, no padding split across lines.
std::string base64_line(const uint8_t* data, size_t size) {
  static const char* kTable =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((size + 2) / 3) * 4 + 4);
  size_t i = 0;
  while (i + 2 < size) {
    const uint32_t v = (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8) |
                      data[i + 2];
    out.push_back(kTable[(v >> 18) & 0x3f]);
    out.push_back(kTable[(v >> 12) & 0x3f]);
    out.push_back(kTable[(v >> 6) & 0x3f]);
    out.push_back(kTable[v & 0x3f]);
    i += 3;
  }
  const size_t left = size - i;
  if (left == 1) {
    const uint32_t v = static_cast<uint32_t>(data[i]) << 16;
    out.push_back(kTable[(v >> 18) & 0x3f]);
    out.push_back(kTable[(v >> 12) & 0x3f]);
    out.push_back('=');
    out.push_back('=');
  } else if (left == 2) {
    const uint32_t v = (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8);
    out.push_back(kTable[(v >> 18) & 0x3f]);
    out.push_back(kTable[(v >> 12) & 0x3f]);
    out.push_back(kTable[(v >> 6) & 0x3f]);
    out.push_back('=');
  }
  // No trailing newline here: write_line() appends it. base64_line() used to
  // end with one too, which framed every IQ line with a doubled newline.
  return out;
}

}  // namespace

bool Bridge::start(uint16_t port) {
  port_ = port;
  client_iq_.resize(kIqCapacity);
  // The stream runs from open (the main thread, blocked in rtlsdr_read_async)
  // and every block arrives here; the sink routes it to the App ring and, while
  // an rtl_tcp client holds the receiver, to the client copy as well.
  app_.set_iq_sink(&bridge_iq_sink, this);
  listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
  if (listen_fd_ < 0) return false;
  int one = 1;
  ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // the bridge is for the local web server
  address.sin_port = htons(port);
  if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
      ::listen(listen_fd_, 4) != 0) {
    ::close(listen_fd_);
    listen_fd_ = -1;
    return false;
  }
  running_.store(true, std::memory_order_relaxed);
  accept_thread_ = std::thread(&Bridge::accept_loop, this);
  return true;
}

void Bridge::stop() {
  if (!running_.exchange(false, std::memory_order_relaxed)) return;
  if (listen_fd_ >= 0) {
    ::shutdown(listen_fd_, SHUT_RDWR);
    ::close(listen_fd_);
    listen_fd_ = -1;
  }
  if (accept_thread_.joinable()) accept_thread_.join();
}

void Bridge::serve_until_stopped() {
  while (running_.load(std::memory_order_relaxed)) std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

void Bridge::accept_loop() {
  while (running_.load(std::memory_order_relaxed)) {
    pollfd watch{listen_fd_, POLLIN, 0};
    const int ready = ::poll(&watch, 1, 200);
    if (ready <= 0) continue;
    const int fd = ::accept(listen_fd_, nullptr, nullptr);
    if (fd < 0) continue;
    int one = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    serve_client(fd);
    ::close(fd);
  }
}

void Bridge::serve_client(int fd) {
  std::string buffer;
  char chunk[1024];
  // The first line out is the status, so the web server knows the bridge is alive
  // before it sends anything.
  send_status(fd);

  while (running_.load(std::memory_order_relaxed)) {
    // Commands first; a client that asks for IQ gets it between commands.
    const ssize_t got = ::read(fd, chunk, sizeof(chunk));
    if (got <= 0) return;  // the web server went away
    buffer.append(chunk, static_cast<size_t>(got));

    size_t newline = buffer.find('\n');
    while (newline != std::string::npos) {
      const std::string line = buffer.substr(0, newline);
      buffer.erase(0, newline + 1);
      newline = buffer.find('\n');
      if (line.empty()) continue;
      if (line == "IQ?" || line.rfind("IQ? ", 0) == 0) {
        size_t max_bytes = kIqPerLine;
        if (line.size() > 3) max_bytes = static_cast<size_t>(::strtoul(line.c_str() + 3, nullptr, 10));
        send_iq(fd, max_bytes);
        continue;
      }
      if (line == "STATUS?") {
        send_status(fd);
        continue;
      }
      apply_command(line);
    }
    if (buffer.size() > kMaxLine * 4) buffer.erase(0, buffer.size() - kMaxLine * 2);
  }
}

void Bridge::apply_command(const std::string& line) {
  const std::string text = line;
  if (text.rfind("tune=", 0) == 0) {
    app_.set_frequency(static_cast<uint32_t>(::strtoul(text.c_str() + 5, nullptr, 10)));
  } else if (text.rfind("rate=", 0) == 0) {
    app_.set_sample_rate(static_cast<uint32_t>(::strtoul(text.c_str() + 5, nullptr, 10)));
  } else if (text.rfind("gain=", 0) == 0) {
    app_.set_gain(static_cast<int16_t>(::strtol(text.c_str() + 5, nullptr, 10)));
  } else if (text.rfind("ppm=", 0) == 0) {
    app_.set_ppm(static_cast<int>(::strtol(text.c_str() + 4, nullptr, 10)));
  } else if (text.rfind("agc=", 0) == 0) {
    app_.set_agc(text[4] == '1' || text[4] == 'o');
  } else if (text.rfind("bias=", 0) == 0) {
    app_.set_bias_tee(text[5] == '1' || text[5] == 'o');
  } else if (text.rfind("gain_mode=", 0) == 0) {
    app_.set_gain_mode(text[10] == '1' || text[10] == 'm');
  } else if (text.rfind("rtl_tcp=", 0) == 0) {
    app_.set_rtl_tcp_enabled(text[8] == '1' || text[8] == 'o');
  }
  // An unrecognised line is ignored: the Tab5's own action contract rejects the
  // whole command, but here one bad line must not drop the connection.
}

void Bridge::send_status(int fd) {
  write_line(fd, status::json(app_) + "\n");
}

void Bridge::send_iq(int fd, size_t max_bytes) {
  // While no rtl_tcp client holds the receiver, IQ comes from the App's ring:
  // the library's transfer thread fills it and this drains it. A client that is
  // connected owns the ring for the server, and the blocks it delivers go into
  // the bridge's own copy instead.
  std::vector<uint8_t> data;
  if (!app_.server_owns_receiver()) {
    data.resize(max_bytes);
    const size_t got = app_.read_local_iq(data.data(), max_bytes);
    data.resize(got);
  } else {
    std::lock_guard<std::mutex> guard(client_mutex_);
    const size_t take = client_pending_ < max_bytes ? client_pending_ : max_bytes;
    if (take == 0) return;
    if (client_tail_ + take <= kIqCapacity) {
      data.assign(client_iq_.data() + client_tail_, client_iq_.data() + client_tail_ + take);
    } else {
      const size_t first = kIqCapacity - client_tail_;
      data.insert(data.end(), client_iq_.data() + client_tail_, client_iq_.data() + kIqCapacity);
      data.insert(data.end(), client_iq_.data(), client_iq_.data() + (take - first));
    }
    client_tail_ = (client_tail_ + take) % kIqCapacity;
    client_pending_ -= take;
  }
  if (data.empty()) return;
  write_line(fd, "IQ " + base64_line(data.data(), data.size()));
}

void Bridge::route_iq(const uint8_t* data, size_t count) {
  app_.push_local_iq(data, count);
  if (app_.server_owns_receiver()) pump_client_iq(data, count);
}

void Bridge::pump_client_iq(const uint8_t* data, size_t count) {
  std::lock_guard<std::mutex> guard(client_mutex_);
  // Drop whole blocks when the copy is full: a stale spectrum is worse than a
  // gap, and the copy is only a couple of seconds deep anyway.
  const size_t available = kIqCapacity - client_pending_ - 1;
  if (count > available) return;
  for (size_t i = 0; i < count; ++i) {
    client_iq_[client_head_] = data[i];
    client_head_ = (client_head_ + 1) % kIqCapacity;
  }
  client_pending_ += count;
}

}  // namespace orcsdr::pi