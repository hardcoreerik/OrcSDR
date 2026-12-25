# OrcSDR web console (`orcsdr-web`)

The OrcSDR Mission Control web server and React console. One codebase for every
OrcSDR host: a Raspberry Pi, a Windows PC or a Linux PC. Install pages per device
are in [`docs/web-console/`](../../docs/web-console/README.md); the device plan
is [`docs/web-console-everywhere.md`](../../docs/web-console-everywhere.md).

## What is here

| Path | What it is |
|---|---|
| `server.ts` | Express + `ws` server: the console, `/api/status`, `/api/spectrum`, `/api/action`, `/api/receiver`, the preview endpoints and the WebSocket streams. |
| `receiver-backend.ts` | The one receiver interface the dashboards and the recorder use. |
| `receiver.ts` | Back end `bridge`: spawns the C++ `orcsdr-pi-bridge` (Pi, or any Linux box with librtlsdr). |
| `rtltcp-backend.ts` | Back end `rtltcp`: a client for any rtl_tcp server (a dongle on this PC, the Pi, a Tab5). |
| `tab5-serial-backend.ts` | Back end `tab5-serial`: a Tab5 over USB serial, **status only** (no IQ, no tuning, never pairs, never flashes). |
| `sim-backend.ts` | Back end `sim`: simulated IQ, so everything runs with no radio. |
| `backends.ts` | Picks the back end from `ORCSDR_RECEIVER`. |
| `live-spectrum.ts` | The live spectrum: pulls IQ while a page is open and shares one frame between all of them. |
| `web-guard.ts` | Which host names and origins the server answers. |
| `recorder.ts`, `recording-routes.ts` | IQ recording sessions (CU8 + JSON sidecar with sha256), `/api/record/*`, `/api/recordings`, the Pi rtl_tcp server setting. See [`apps/orcsdr-pi/docs/recording-sessions.md`](../../apps/orcsdr-pi/docs/recording-sessions.md). |
| `server-*-sim.ts` | The preview simulators (FM, AM, shortwave, FT8, LoRa, ADS-B, SSTV, ACARS, AIS, ...). |
| `web/` | The React console and the DSP engine it shares with the server. |
| `tools/bundle-server.mjs` | Bundles the server into one `server.mjs` for the release packages. |

## Settings (environment variables)

| Variable | Default | Meaning |
|---|---|---|
| `ORCSDR_WEB_BIND` (or `HOST`) | `127.0.0.1` | Address the console listens on. **This computer only** unless you set a LAN address on purpose. |
| `PORT` | `3000` | Console port. |
| `ORCSDR_WEB_HOSTS` | none | Other names the console answers to, comma-separated (a DNS name, a reverse proxy). Addresses, `localhost` and the machine's own name always work; any other name is refused, which stops DNS rebinding. |
| `ORCSDR_RECEIVER` | `auto` | `bridge`, `rtltcp`, `tab5-serial`, `sim` or `auto` (bridge if its binary is installed, else sim). |
| `ORCSDR_RTLTCP` | `127.0.0.1:1234` | rtl_tcp server for `rtltcp`. |
| `ORCSDR_TAB5_PORT` | none | Serial port for `tab5-serial` (`COM5`, `/dev/ttyACM0`). |
| `ORCSDR_PI_BRIDGE`, `ORCSDR_PI_BRIDGE_ARGS` | `bin/orcsdr-pi-bridge` next to the server, else `apps/orcsdr-pi/build/` | The bridge binary and extra flags. |
| `ORCSDR_DATA_DIR` | `%LOCALAPPDATA%\OrcSDR` (Windows), `~/.local/share/orcsdr` (Linux), `~/Library/Application Support/OrcSDR` (macOS) | Data folder. |
| `ORCSDR_RECORDINGS_DIR` | `<data>/captures` | Recordings. |
| `ORCSDR_SETTINGS_FILE` | `<data>/settings.json` | Server settings (the Pi rtl_tcp server bind). |
| `ORCSDR_ROOT` | `./assets` in a package, the repository root in a checkout | Where the Tab5 assets are read from. |

With a radio attached the console shows only what the radio gives: the spectrum and
level come from its IQ, and audio, RDS and decoded text stay empty until there is a
decoder for them. The simulators run only with no radio, or when a radio that was set
up isn't there, and are labelled as simulated.

Receive-only everywhere: every back end refuses to turn the bias tee on, and the
recorder refuses to record if a receiver reports it on.

## Develop

```bash
cd components/orcsdr-web
npm ci
npm test            # node --test: recorder, back ends, bridge, the whole server
npm run build       # vite build + tsc --noEmit
npm run dev         # server with the Vite dev middleware, on 127.0.0.1:3000
```

## Build the release packages

From the repository root (this is what CI runs):

```bash
python3 tools/release/build_web_console.py --version v0.0.0-dev --out dist/web-console
```

It writes `orcsdr-web-<ver>-windows-x64.zip`, `orcsdr-web-<ver>-linux-x64.tar.gz`
and `orcsdr-web-<ver>-linux-arm64.tar.gz`, each with a pinned Node runtime
(`tools/release/web-console-release.json`), plus `SHA256SUMS-web-console.txt`.

## The bridge protocol (Pi)

`orcsdr-pi-bridge --bridge-port N` listens on loopback. One line out, one line in:

- **Out:** a JSON status line, then `IQ <base64>` lines when asked. Lines end in a
  newline or a NUL; the reader splits on both.
- **In:** `STATUS?`, `IQ? [max_bytes]`, or one command per line:
  `tune=<hz>`, `rate=<sps>`, `gain=<tenths>`, `ppm=<n>`, `agc=on|off`,
  `gain_mode=manual|auto`, `rtl_tcp=on|off`. A value outside these is refused. The
  console never sends `bias=on`.

The bridge's rtl_tcp server is off by default and binds 127.0.0.1 unless the IQ
Recorder page sets a LAN address. It is plaintext and unauthenticated: never
port-forward 1234.
