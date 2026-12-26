# OrcSDR Pi

A native receiver on a Raspberry Pi 4 with an RTL-SDR.com (Blog V4) hat, served
to a browser by the OrcSDR Mission Control console in [`components/orcsdr-web`](../../components/orcsdr-web/README.md), the web console shared by every OrcSDR host.

## Two binaries

| Binary | What it is |
|---|---|
| `orcsdr-pi` | The receiver plus its own small HTTP server: the status page, `/api/status`, a bounded `/api/iq` stream and POST forms that tune. Runs standalone, with nothing else installed. |
| `orcsdr-pi-bridge` | The same receiver and rtl_tcp server behind a line-oriented loopback socket, driven by the shared web server (`components/orcsdr-web`). This is the one the console uses. |

Only one of them runs at a time: whichever holds the dongle owns it.

## What is shared with the Tab5

`src/server_backend.cpp` is a `ServerBackend` over librtlsdr, and it reuses the
Tab5 app's own `rtl_tcp_protocol`, `rtl_tcp_server_session` and `rtl_tcp_iq_ring`
compiled straight from `apps/orcsdr-tab5/ui` — not copied, not forked. The Pi
gets the same rtl_tcp server the Tab5 has, with one rule the Tab5 does not need:
a remote client never switches the bias tee, because on a Pi that powers the
hat's own upconverter.

`src/driver.cpp` is the librtlsdr port. It applies the library's own limits; the
rate ladder and the gain clamp are choices, not a second rule.

## Build

```bash
sudo apt install librtlsdr-dev cmake g++ pkg-config
cmake -S apps/orcsdr-pi -B apps/orcsdr-pi/build
cmake --build apps/orcsdr-pi/build -j4
ctest --test-dir apps/orcsdr-pi/build --output-on-failure
```

The host tests compile the Tab5's three rtl_tcp tests from the same sources, plus
the driver port, the web routes and the bridge's commands. They are simulations: they say nothing about
Pi throughput or how the console looks.

## Run

```bash
./apps/orcsdr-pi/build/orcsdr-pi-bridge --bridge-port 47800 --rtl-tcp-port 1234 --rtl-tcp on
./apps/orcsdr-pi/build/orcsdr-pi --bind 0.0.0.0 --web-port 8080 --rtl-tcp on --rtl-tcp-bind <LAN address>
```

The rtl_tcp server listens on 127.0.0.1 unless `--rtl-tcp-bind` names one LAN
address; `0.0.0.0` is refused. The bridge exits when the dongle goes away, and the
console starts it again every 10 seconds until it is back.

[`components/orcsdr-web/README.md`](../../components/orcsdr-web/README.md) covers the console, which spawns the bridge itself. Release packages: [docs/web-console/install-pi.md](../../docs/web-console/install-pi.md).

## Status

Runs on the Pi 4B with the PI AIO V1 HAT: live spectrum, tuning, and IQ recording
sessions through the web console (10 s at 162.475 MHz, sha256 of the download
matching the sidecar, 2026-12-18). Host tests: see the build section; all six pass.
The fixes from the review of the web console have not been run on the Pi yet.
