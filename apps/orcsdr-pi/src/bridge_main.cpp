// orcsdr-pi-bridge: the receiver and rtl_tcp server behind a line socket for the
// web server in web/ to drive.
//
//   cmake -S apps/orcsdr-pi -B build && cmake --build build
//   ./build/orcsdr-pi-bridge --bridge-port 47800 --rtl-tcp-port 1234 --rtl-tcp on
//
// The web server spawns this, connects to the port, and reads one JSON status
// line per poll. See web/receiver.ts for the other side.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <arpa/inet.h>
#include <signal.h>
#include <unistd.h>

#include "bridge.hpp"

namespace {

orcsdr::pi::App* g_app = nullptr;

void on_signal(int) {
  // Main is blocked in rtlsdr_read_async() and the cancel is what wakes it; it then
  // stops the bridge and releases the dongle. Nothing here may take a lock or join
  // a thread. request_stop() covers a signal that lands before the stream starts.
  if (g_app == nullptr) return;
  g_app->request_stop();
  g_app->cancel_receiver();
}

void usage(const char* argv0) {
  std::fprintf(stderr,
               "usage: %s [options]\n"
               "  --bridge-port N    line-socket port for the web server\n"
               "  --rtl-tcp-port N   rtl_tcp port (default 1234)\n"
               "  --rtl-tcp on|off   serve the dongle over rtl_tcp (default off)\n"
               "  --rtl-tcp-bind A   rtl_tcp listen address (default 127.0.0.1; one of this\n"
               "                     computer's LAN addresses opens it to the network,\n"
               "                     unauthenticated; 0.0.0.0 is refused)\n"
               "  --device N         dongle index (default the first)\n"
               "  --frequency HZ     starting centre frequency\n"
               "  --rate SPS         starting sample rate\n",
               argv0);
}

}  // namespace

int main(int argc, char** argv) {
  uint16_t bridge_port = 47800;
  uint16_t rtl_tcp_port = orcsdr::pi::kServerDefaultPort;
  bool rtl_tcp_enabled = false;
  std::string rtl_tcp_bind = "127.0.0.1";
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
    if (std::strcmp(arg, "--bridge-port") == 0) {
      bridge_port = static_cast<uint16_t>(std::atoi(next("--bridge-port")));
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
  // The dongle is opened here, but start_receiver() also starts the blocking
  // stream and the rtl_tcp listen thread; those run after the bridge socket is
  // bound, because rtlsdr_read_async() never returns while the stream is alive.
  app.prepare(rtl_tcp_port, rtl_tcp_enabled, dongle_index, rtl_tcp_bind);
  if (!app.open_receiver()) {
    std::fprintf(stderr, "orcsdr-pi-bridge: %s\n", app.last_error().c_str());
    return 1;
  }
  app.set_frequency(frequency);
  app.set_sample_rate(rate);

  orcsdr::pi::Bridge bridge(app);
  ::signal(SIGINT, on_signal);
  ::signal(SIGTERM, on_signal);

  // Bind the web socket before the dongle streams: start_receiver() calls
  // rtlsdr_read_async(), which blocks in the library's event loop until the
  // stream is cancelled, so anything after it in main() never runs. The accept
  // thread starts here and the web server's first connection is answered from
  // the ring the transfer thread is already filling.
  if (!bridge.start(bridge_port)) {
    std::fprintf(stderr, "orcsdr-pi-bridge: bridge port %u is taken\n", bridge_port);
    app.shutdown();
    return 1;
  }
  std::fprintf(stderr, "orcsdr-pi-bridge: bridge on 127.0.0.1:%u  rtl_tcp=%s %s:%u\n", bridge_port,
               rtl_tcp_enabled ? "on" : "off", rtl_tcp_bind.c_str(), rtl_tcp_port);

  // Start streaming and the rtl_tcp listen thread now that the socket is up:
  // start_receiver() blocks in the library's event loop, so it is the last
  // thing main() does.
  app.start_receiver();

  // It came back: either a signal cancelled it, or the dongle went away. Exit in
  // both cases, so the web server sees the bridge is gone and starts a new one.
  const bool asked = app.stop_requested();
  if (!asked) std::fprintf(stderr, "orcsdr-pi-bridge: the receiver stopped streaming\n");
  bridge.stop();
  ::signal(SIGINT, SIG_DFL);
  ::signal(SIGTERM, SIG_DFL);
  g_app = nullptr;
  app.shutdown();
  return asked ? 0 : 1;
}