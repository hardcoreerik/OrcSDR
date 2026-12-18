# OrcSDR Pi web server

The OrcSDR Mission Control web server and React console, running on a Raspberry Pi
4 with an RTL-SDR.com (Blog V4) hat, serving a native librtlsdr receiver.

This tree is the web workspace (`server.ts`, the `web/` React client, the Vite
build) copied from `hardcoreerik/OrcSDR-Web-AI-Studio` at commit `6551788`, with
the asset paths repointed and the live receiver wired in. It is **not yet
validated on hardware** — the receiver path is designed and compiles, but no Pi
has run it end to end.

## What is here

| Path | What it is |
|---|---|
| `server.ts` | Express + `ws` server. Serves the console, `/api/status`, `/api/spectrum`, `/api/action`, `/api/receiver`, the preview endpoints, and the WebSocket streams. |
| `server-*-sim.ts` | The preview simulators (FM, AM, shortwave, FT8, LoRa, ADS-B, SSTV, ACARS, AIS). |
| `recorder.ts`, `recording-routes.ts` | IQ recording sessions: the scheduler, the CU8 + JSON sidecar writer, `/api/record/*`, `/api/recordings` and the rtl_tcp LAN setting. See `../docs/recording-sessions.md`. Tests: `node --test recorder.test.ts`. |
| `receiver.ts` | The live receiver: spawns `orcsdr-pi-bridge`, reads its status lines, sends commands, pulls IQ, and turns IQ into spectrum bins. |
| `web/` | The React console (25 dashboards) and the DSP engine it shares with the server. |
| `vite.config.ts` | Builds `web/` into `dist/`. |

Two levels up, `../src`, is the C++ side: the librtlsdr driver port, the rtl_tcp
server backend (reusing the Tab5 app's own protocol and server loop), and the
bridge.

## Build

On the Pi (Debian, `librtlsdr-dev`, Node 20+):

```bash
sudo apt install librtlsdr-dev cmake g++ pkg-config nodejs npm
cmake -S apps/orcsdr-pi -B apps/orcsdr-pi/build
cmake --build apps/orcsdr-pi/build -j4
cd apps/orcsdr-pi/web && npm install && npm run build
```

## Run

```bash
NODE_ENV=production ORCSDR_ROOT=/home/pi/OrcSDR PORT=3000 \
  node apps/orcsdr-pi/web/server.ts
```

`ORCSDR_ROOT` is the OrcSDR checkout the server reads its legacy assets from
(`web_console.html`, `web_audio.js`, the badge, the FT8 world data, the SSTV test
pattern). Without it the server assumes it is two levels inside the checkout.

The server spawns `../build/orcsdr-pi-bridge` itself. To point it elsewhere:

```bash
ORCSDR_PI_BRIDGE=/usr/local/bin/orcsdr-pi-bridge NODE_ENV=production node server.ts
```

With no bridge (no dongle, or the binary missing) every route answers from the
simulated state and `/api/receiver` returns 404 — the same behaviour the preview
has, so the console is usable before any hardware is attached.

## The bridge protocol

`orcsdr-pi-bridge --bridge-port N` listens on loopback. One line out, one line in:

- **Out:** a JSON status line (the receiver, the tuner state, the rtl_tcp server
  and the counters), then `IQ <base64>` lines when asked.
- **In:** `STATUS?`, `IQ? [max_bytes]`, or one command per line:
  `tune=<hz>`, `rate=<sps>`, `gain=<tenths>`, `ppm=<n>`, `agc=on|off`,
  `bias=on|off`, `gain_mode=manual|auto`, `rtl_tcp=on|off`.
- `IQ? <n>` can return several hundred KiB in one line while a recording pulls;
  the client only drops a line with no newline after 8 MiB.
- The Tab5's own action literals (`volume_up`, `span_down`, `open=fm`, …) are
  accepted by `/api/action` and forwarded when a bridge is connected.

rtl_tcp is off by default and binds 127.0.0.1 unless `--rtl-tcp-bind` says
otherwise. The console's IQ Recorder page holds that choice as a setting
(`~/orcsdr/settings.json`) and restarts the bridge with it. It is plaintext and unauthenticated: bind it to a LAN address or
a tunnel, never port-forward 1234.

## Status

Designed and compiling, not hardware-validated:

- The console, the preview simulators and the build are the studio's, unchanged
  apart from the asset paths.
- `/api/status`, `/api/spectrum` and `/api/action` prefer the live receiver when
  the bridge is up, and fall back to the simulated state when it is not.
- `/api/receiver` is new: the bridge's own document.
- The audio WebSocket still synthesises; real ORCA audio from the dongle is not
  wired yet. Neither is the per-dashboard `/api/dashboard/*` contract from
  `FIRMWARE_INTEGRATION_HANDOFF.md`.