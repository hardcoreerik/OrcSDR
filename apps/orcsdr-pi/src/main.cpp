// OrcSDR Pi: a native receiver on a Raspberry Pi 4 with an RTL-SDR.com (Blog V4)
// hat, served to a browser.
//
//   cmake -S apps/orcsdr-pi -B build && cmake --build build
//   ./build/orcsdr-pi --bind 0.0.0.0 --web-port 8080 --rtl-tcp on --rtl-tcp-bind 192.168.1.20
//
// The dongle is opened by this process and owned by it: the local thread drains
// IQ, and an rtl_tcp client takes the receiver over for as long as it is
// connected. rtl_tcp is off by default and binds only the one address given with
// --rtl-tcp-bind (loopback unless changed), as on the Tab5.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <arpa/inet.h>
#include <signal.h>
#include <unistd.h>

#include "app.hpp"
#include "web_server.hpp"

namespace {

orcsdr::pi::App* g_app = nullptr;

void on_signal(int) {
  if (g_app == nullptr) return;
  g_app->request_stop();
  g_app->cancel_receiver();  // wakes main out of rtlsdr_read_async()
}

void usage(const char* argv0) {
  std::fprintf(stderr,
               "usage: %s [options]\n"
               "  --bind ADDR         address the web page listens on (default 0.0.0.0)\n"
               "  --web-port N        web port (default 8080)\n"
               "  --rtl-tcp-port N    rtl_tcp port (default 1234)\n"
               "  --rtl-tcp on|off    serve the dongle over rtl_tcp (default off)\n"
               "  --rtl-tcp-bind A    rtl_tcp listen address (default 127.0.0.1; one address,\n"
               "                      0.0.0.0 is refused)\n"
               "  --device N          dongle index (default the first)\n"
               "  --frequency HZ      starting centre frequency\n"
               "  --rate SPS          starting sample rate\n",
               argv0);
}

}  // namespace

int main(int argc, char** argv) {
  std::string bind = "0.0.0.0";
  std::string rtl_tcp_bind = "127.0.0.1";
  uint16_t web_port = orcsdr::pi::kWebDefaultPort;
  uint16_t rtl_tcp_port = orcsdr::pi::kServerDefaultPort;
  bool rtl_tcp_enabled = false;
  int dongle_index = -1;
  uint32_t frequency = orcsdr::pi::kDefaultFrequency;
  uint32_t rate = orcsdr::pi::kDefaultRate;

  for (int i = 1; i < argc; ++i) {
    const char* arg = argv[i];
    auto next = [&](const char* what) -> const char* {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "%s needs a value\n", what);
        std::exit(2);
      }
      return argv[++i];
    };
    if (std::strcmp(arg, "--bind") == 0) {
      bind = next("--bind");
    } else if (std::strcmp(arg, "--web-port") == 0) {
      web_port = static_cast<uint16_t>(std::atoi(next("--web-port")));
    } else if (std::strcmp(arg, "--rtl-tcp-port") == 0) {
      rtl_tcp_port = static_cast<uint16_t>(std::atoi(next("--rtl-tcp-port")));
    } else if (std::strcmp(arg, "--rtl-tcp") == 0) {
      rtl_tcp_enabled = std::strcmp(next("--rtl-tcp"), "on") == 0;
    } else if (std::strcmp(arg, "--rtl-tcp-bind") == 0) {
      rtl_tcp_bind = next("--rtl-tcp-bind");
      in_addr probe{};
      if (::inet_pton(AF_INET, rtl_tcp_bind.c_str(), &probe) != 1 || probe.s_addr == 0) {
        std::fprintf(stderr, "--rtl-tcp-bind needs one IPv4 address, not 0.0.0.0\n");
        return 2;
      }
    } else if (std::strcmp(arg, "--device") == 0) {
      dongle_index = std::atoi(next("--device"));
    } else if (std::strcmp(arg, "--frequency") == 0) {
      frequency = static_cast<uint32_t>(std::strtoul(next("--frequency"), nullptr, 10));
    } else if (std::strcmp(arg, "--rate") == 0) {
      rate = static_cast<uint32_t>(std::strtoul(next("--rate"), nullptr, 10));
    } else if (std::strcmp(arg, "--help") == 0 || std::strcmp(arg, "-h") == 0) {
      usage(argv[0]);
      return 0;
    } else {
      std::fprintf(stderr, "unknown option: %s\n", arg);
      usage(argv[0]);
      return 2;
    }
  }

  orcsdr::pi::App app;
  g_app = &app;
  ::signal(SIGINT, on_signal);
  ::signal(SIGTERM, on_signal);

  app.prepare(rtl_tcp_port, rtl_tcp_enabled, dongle_index, rtl_tcp_bind);
  if (!app.open_receiver()) {
    std::fprintf(stderr, "orcsdr-pi: %s\n", app.last_error().c_str());
    return 1;
  }
  app.set_frequency(frequency);
  app.set_sample_rate(rate);

  orcsdr::pi::WebServer web(&app);
  if (!web.start(bind, web_port)) {
    std::fprintf(stderr, "orcsdr-pi: web server: port %u\n", web_port);
    app.shutdown();
    return 1;
  }
  std::fprintf(stderr, "orcsdr-pi: http://%s:%u  rtl_tcp=%s %s:%u\n", bind.c_str(), web_port,
               rtl_tcp_enabled ? "on" : "off", rtl_tcp_bind.c_str(), rtl_tcp_port);

  // Last, because it blocks for as long as the dongle streams: the page above is
  // served from its own thread. It comes back on a signal or when the dongle goes.
  app.start_receiver();

  const bool asked = app.stop_requested();
  if (!asked) std::fprintf(stderr, "orcsdr-pi: the receiver stopped streaming\n");
  web.stop();
  ::signal(SIGINT, SIG_DFL);
  ::signal(SIGTERM, SIG_DFL);
  g_app = nullptr;
  app.shutdown();
  return asked ? 0 : 1;
}
