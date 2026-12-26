// Host test of the bridge over its real socket, with the fake dongle: what each
// command line switches, that a bad line can do no harm, that a tune leaves no old
// samples behind, and that rtl_tcp and the bridge itself really stop.

#include "bridge.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "fake_rtlsdr.hpp"

using namespace orcsdr::pi;

static int g_failures = 0;
#define CHECK(cond)                                          \
  do {                                                       \
    if (!(cond)) {                                           \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                          \
    }                                                        \
  } while (0)

constexpr uint16_t kBridgePort = 47911;
constexpr uint16_t kRtlTcpPort = 47912;

static void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

template <typename F>
static bool eventually(F done, int budget_ms = 3000) {
  for (int waited = 0; waited < budget_ms; waited += 10) {
    if (done()) return true;
    sleep_ms(10);
  }
  return done();
}

static int connect_to(uint16_t port) {
  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = htons(port);
  if (::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
    ::close(fd);
    return -1;
  }
  timeval limit{3, 0};
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
  return fd;
}

// The web server's end of the line socket.
struct Client {
  int fd = connect_to(kBridgePort);
  std::string pending;

  ~Client() { ::close(fd); }
  void send(const std::string& line) { (void)::send(fd, (line + "\n").data(), line.size() + 1, MSG_NOSIGNAL); }
  // The next line, or "" when the bridge went away. Lines end in "\n" or NUL.
  std::string line() {
    while (true) {
      const size_t end = pending.find_first_of(std::string("\n\0", 2));
      if (end != std::string::npos) {
        const std::string out = pending.substr(0, end);
        pending.erase(0, end + 1);
        if (out.empty()) continue;
        return out;
      }
      char chunk[4096];
      const ssize_t got = ::recv(fd, chunk, sizeof(chunk), 0);
      if (got <= 0) return "";
      pending.append(chunk, static_cast<size_t>(got));
    }
  }
  // Commands are applied in order, so a status answer means the ones before it ran.
  std::string status() {
    send("STATUS?");
    std::string text = line();
    while (text.rfind("IQ ", 0) == 0) text = line();
    return text;
  }
};

static std::string base64_decode(const std::string& text) {
  static const std::string kTable = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  uint32_t value = 0;
  int bits = 0;
  for (const char c : text) {
    const size_t digit = kTable.find(c);
    if (digit == std::string::npos) break;
    value = (value << 6) | static_cast<uint32_t>(digit);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<char>((value >> bits) & 0xff));
    }
  }
  return out;
}

static void test_parsers() {
  bool on = false;
  CHECK(parse_switch("on", &on) && on);
  CHECK(parse_switch("off", &on) && !on);
  CHECK(parse_switch("1", &on) && on);
  CHECK(parse_switch("0", &on) && !on);
  for (const char* bad : {"", "o", "ON", "off ", "offline", "10", "true"}) CHECK(!parse_switch(bad, &on));
  long long value = 0;
  CHECK(parse_number("162475000", 0, 4000000000LL, &value) && value == 162475000);
  CHECK(parse_number("-12", -200, 200, &value) && value == -12);
  for (const char* bad : {"", " 5", "5x", "x", "1e6", "99999999999999999999"}) {
    CHECK(!parse_number(bad, 0, 4000000000LL, &value));
  }
}

static void test_commands(Client& client) {
  // "off" starts with the same letter as "on".
  client.send("bias=off");
  client.send("agc=off");
  client.status();
  CHECK(fake_rtlsdr::bias == 0);
  CHECK(fake_rtlsdr::agc == 0);
  for (const char* bad : {"bias=10", "bias=o", "bias=offline", "bias=", "bias=ON"}) client.send(bad);
  client.status();
  CHECK(fake_rtlsdr::bias == 0);
  client.send("agc=on");
  client.status();
  CHECK(fake_rtlsdr::agc == 1);

  client.send("tune=162475000");
  client.send("tune=nonsense");
  client.send("tune=");
  client.send("rate=960000");
  client.send("rate=600000");  // librtlsdr refuses this one, and the status must not claim it
  const std::string status = client.status();
  CHECK(status.find("\"frequency_hz\":162475000") != std::string::npos);
  CHECK(status.find("\"sample_rate_sps\":960000") != std::string::npos);
  CHECK(status.find("set_sample_rate refused") != std::string::npos);
}

static void test_huge_iq_request(Client& client) {
  for (const char* line : {"IQ? 18446744073709551615", "IQ? 99999999999999999999999", "IQ? -1", "IQ? x", "IQ? 0"}) {
    client.send(line);
    CHECK(client.status().rfind("{\"present\":true", 0) == 0);
  }
}

static void test_tune_drops_old_samples(Client& client) {
  client.send("tune=100000000");
  sleep_ms(200);
  for (const int mhz : {110, 120, 130}) {
    client.send("tune=" + std::to_string(mhz) + "000000");
    std::string iq;
    const bool got = eventually([&] {
      client.send("IQ? 65536");
      client.send("STATUS?");
      const std::string line = client.line();
      if (line.rfind("IQ ", 0) != 0) return false;  // that was the status: no IQ yet
      iq = base64_decode(line.substr(3));
      client.line();
      return true;
    });
    CHECK(got);
    CHECK(iq.size() >= fake_rtlsdr::kBlockBytes);
    CHECK(iq.find_first_not_of(static_cast<char>(mhz)) == std::string::npos);
    sleep_ms(50);
  }
}

static void test_rtl_tcp_switch(App& app, Client& client) {
  CHECK(connect_to(kRtlTcpPort) < 0);
  client.send("rtl_tcp=on");
  CHECK(eventually([&] { return app.server_state() == orcsdr::rtl_tcp::ServerState::listening; }));
  const int listener = connect_to(kRtlTcpPort);
  CHECK(listener >= 0);
  char hello[12];
  CHECK(::recv(listener, hello, sizeof(hello), MSG_WAITALL) == 12);
  CHECK(std::string(hello, 4) == "RTL0");
  CHECK(eventually([&] { return app.client_active(); }));

  // Saying "on" again must not drop the client.
  client.send("rtl_tcp=on");
  sleep_ms(300);
  CHECK(app.client_active());

  // Off ends the session and closes the port.
  client.send("rtl_tcp=off");
  CHECK(eventually([&] { return !app.client_active(); }));
  CHECK(eventually([&] { return app.server_state() == orcsdr::rtl_tcp::ServerState::stopped; }));
  char byte;
  timeval limit{0, 0};
  ::setsockopt(listener, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
  while (::recv(listener, &byte, 1, 0) > 0) {
  }
  ::close(listener);
  CHECK(connect_to(kRtlTcpPort) < 0);
}

int main() {
  test_parsers();
  {
    App app;
    app.prepare(kRtlTcpPort, false, -1);
    CHECK(app.open_receiver());
    Bridge bridge(app);
    CHECK(bridge.start(kBridgePort));
    std::atomic<bool> stream_ended{false};
    std::thread stream([&] {
      app.start_receiver();
      stream_ended = true;
    });
    {
      Client client;
      CHECK(client.line().rfind("{\"present\":true", 0) == 0);  // the greeting status
      test_commands(client);
      test_huge_iq_request(client);
      test_tune_drops_old_samples(client);
      test_rtl_tcp_switch(app, client);
    }
    // Unplugging ends the stream, and the bridge stops with a web server still connected.
    Client client;
    client.line();
    fake_rtlsdr::unplugged = true;
    CHECK(eventually([&] { return stream_ended.load(); }));
    stream.join();
    CHECK(!app.stop_requested());
    bridge.stop();
    CHECK(client.line().empty());
    app.shutdown();
  }
  if (g_failures == 0) {
    std::printf("bridge: ok\n");
    return 0;
  }
  std::printf("bridge: %d failure(s)\n", g_failures);
  return 1;
}
