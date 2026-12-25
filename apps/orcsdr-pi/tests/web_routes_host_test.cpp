// Host test of the Pi web surface: the request parser, the routes, and the
// status JSON. A simulation — no dongle, no browser.

#include "web_server.hpp"

#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "status.hpp"

using namespace orcsdr::pi;

static int g_failures = 0;
#define CHECK(cond)                                          \
  do {                                                       \
    if (!(cond)) {                                           \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                          \
    }                                                        \
  } while (0)

static bool contains(const std::string& haystack, const std::string& needle) {
  return haystack.find(needle) != std::string::npos;
}

// Sends one request down a socketpair and reads the reply back.
static std::string request(int fd, const std::string& text) {
  ::write(fd, text.data(), text.size());
  std::string reply;
  char buffer[4096];
  while (true) {
    const ssize_t got = ::read(fd, buffer, sizeof(buffer));
    if (got <= 0) break;
    reply.append(buffer, static_cast<size_t>(got));
    if (reply.find("\r\n\r\n") != std::string::npos) {
      const size_t headers = reply.find("\r\n\r\n");
      const auto length_line = reply.find("Content-Length: ");
      if (length_line == std::string::npos) break;
      const size_t total = std::stoul(reply.substr(length_line + 16));
      if (reply.size() >= headers + 4 + total) break;
    }
  }
  return reply;
}

static void test_parse_query() {
  const auto pairs = web::parse_query("frequency=100000000&gain=-125&gain_mode=manual");
  CHECK(pairs.size() == 3);
  CHECK(pairs[0].first == "frequency" && pairs[0].second == "100000000");
  CHECK(pairs[1].first == "gain" && pairs[1].second == "-125");
  CHECK(pairs[2].first == "gain_mode" && pairs[2].second == "manual");

  const auto decoded = web::parse_query("product=RTL-SDR%20Blog%20V4&note=a+b");
  CHECK(decoded.size() == 2);
  CHECK(decoded[0].second == "RTL-SDR Blog V4");
  CHECK(decoded[1].second == "a b");

  const auto repeated = web::parse_query("gain=10&gain=20");
  CHECK(repeated.size() == 1);
  CHECK(repeated[0].second == "10");

  CHECK(web::parse_query("").empty());
}

static void test_html_escape() {
  CHECK(web::html_escape("a<b>&\"'") == "a&lt;b&gt;&amp;&quot;&#39;");
  CHECK(web::html_escape("") == "");
}

static void test_routes() {
  App app;
  WebServer web(&app);
  // One connection per request, as a browser sees it: the server answers and closes.
  const auto ask = [&web](const std::string& text) {
    int fds[2];
    CHECK(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
    std::thread server([&web, fd = fds[1]] {
      web.handle_connection(fd);
      ::close(fd);
    });
    const std::string reply = request(fds[0], text);
    server.join();
    ::close(fds[0]);
    return reply;
  };

  // GET / is the page, and the reply starts with a status line a browser accepts.
  std::string reply = ask("GET / HTTP/1.1\r\nHost: pi\r\n\r\n");
  CHECK(reply.rfind("HTTP/1.1 200 OK\r\n", 0) == 0);
  CHECK(contains(reply, "Content-Type: text/html"));
  CHECK(contains(reply, "OrcSDR Pi"));

  // GET /api/status is JSON.
  reply = ask("GET /api/status HTTP/1.1\r\nHost: pi\r\n\r\n");
  CHECK(contains(reply, "application/json"));
  CHECK(contains(reply, "\"rtl_tcp\""));

  // A POST form reaches the receiver. No dongle is open, so what can be seen is the
  // receiver's own refusal of a value outside its limits.
  reply = ask("POST /tune HTTP/1.1\r\nHost: pi\r\nContent-Type: "
              "application/x-www-form-urlencoded\r\nContent-Length: 20\r\n\r\n"
              "frequency=4000000000");
  CHECK(contains(reply, "200 OK"));
  CHECK(contains(app.last_error(), "3.8 GHz"));

  // The query string carries a form too.
  reply = ask("POST /tune?ppm=900 HTTP/1.1\r\nHost: pi\r\nContent-Length: 0\r\n\r\n");
  CHECK(contains(reply, "200 OK"));
  CHECK(contains(app.last_error(), "ppm"));

  // rtl_tcp on, then off again.
  ask("POST /rtltcp?rtl_tcp=on HTTP/1.1\r\nHost: pi\r\nContent-Length: 0\r\n\r\n");
  CHECK(app.rtl_tcp_enabled());
  ask("POST /rtltcp?rtl_tcp=off HTTP/1.1\r\nHost: pi\r\nContent-Length: 0\r\n\r\n");
  CHECK(!app.rtl_tcp_enabled());

  // An unknown path is a 404.
  reply = ask("GET /nope HTTP/1.1\r\nHost: pi\r\n\r\n");
  CHECK(reply.rfind("HTTP/1.1 404 Not Found\r\n", 0) == 0);
}

static void test_read_request() {
  App app;
  WebServer web(&app);
  int fds[2];
  CHECK(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
  const std::string text =
      "POST /api HTTP/1.1\r\nHost: pi\r\nContent-Length: 11\r\n\r\nfrequency=5";
  ::write(fds[0], text.data(), text.size());

  std::string method;
  std::string path;
  std::string query;
  std::string body;
  CHECK(web::read_request(fds[1], &method, &path, &query, &body));
  CHECK(method == "POST");
  CHECK(path == "/api");
  CHECK(query.empty());
  CHECK(body == "frequency=5");

  // A request split across two writes still reads as one.
  const std::string first = "GET /x?rate=240000 HTTP/1.1\r\nHo";
  const std::string second = "st: pi\r\n\r\n";
  ::write(fds[0], first.data(), first.size());
  ::write(fds[0], second.data(), second.size());
  CHECK(web::read_request(fds[1], &method, &path, &query, &body));
  CHECK(method == "GET");
  CHECK(path == "/x");
  CHECK(query == "rate=240000");
  CHECK(body.empty());

  ::close(fds[0]);
  ::close(fds[1]);
}

static void test_status_json() {
  App app;
  const std::string json = status::json(app);
  CHECK(contains(json, "\"present\":false"));
  CHECK(contains(json, "\"frequency_hz\":100000000"));
  CHECK(contains(json, "\"sample_rate_sps\":240000"));
  CHECK(contains(json, "\"rtl_tcp\":{"));
  CHECK(contains(json, "\"state\":\"stopped\""));
  CHECK(contains(json, "\"bytes_sent\":0"));

  CHECK(status::json_escape("a\"b\\c") == "a\\\"b\\\\c");
  CHECK(status::json_escape("plain") == "plain");
}

int main() {
  test_parse_query();
  test_html_escape();
  test_routes();
  test_read_request();
  test_status_json();
  if (g_failures == 0) {
    std::printf("web routes: ok\n");
    return 0;
  }
  std::printf("web routes: %d failure(s)\n", g_failures);
  return 1;
}
