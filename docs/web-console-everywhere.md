# OrcSDR web console on every device: plan

Status: **approved by Erik ("yes ship", 2026-12-19) with the suggested answers to all four questions; implemented on this branch.** The APK is not in the release files: question 3 left that to a separate OK.
Branch `claude/web-console-everywhere`, started from `f90205d8` (the Pi recorder work on
`claude/pi4-rsdr-hat`, not merged to main yet).

## In short

- The web console becomes one shared piece, `components/orcsdr-web`.
- **Hosts** run it: the Pi, Windows PCs and Linux PCs.
- **Sources** feed it radio data: the Pi's own dongle, any rtl_tcp server (a dongle on a PC, the Pi, a
  Tab5 over Wi-Fi), and the Tab5 over USB (status only).
- **The Android TV** only shows it. It doesn't run the server.
- **The C6** has nothing to do with the console. It is the Tab5's Wi-Fi chip.
- Every release gets a Windows zip, a Linux/Pi tarball for each CPU type, checksums and a build-info
  file.

## Each device's role (checked against the code)

| Device | Role | Back end it uses | What the code shows |
|---|---|---|---|
| Pi 4 + PI AIO V1 HAT | **Host** | C++ bridge (`orcsdr-pi-bridge`). Owns the dongle. | Already works that way (`receiver.ts`). Guess right. |
| Windows PC | **Host** | rtl_tcp client: a dongle on the PC (stock `rtl_tcp.exe`), the Pi, or a Tab5. Also Tab5 over USB (status only), or simulation. | There is no Windows build of the C++ bridge, and it isn't needed: rtl_tcp covers a local dongle. Guess right. |
| Linux PC | **Host** | Same as Windows. The C++ bridge also builds there, as on the Pi. | Guess right. |
| Android TV | **Client** (shows the console). Not a host. | none | **Guess partly wrong.** The TV app is a WebView fixed to the Tab5's own small page at `192.168.1.75`. The TV runs Android 9, and running Node there isn't practical. Plan: let the TV app open any OrcSDR host (Pi or PC). |
| Tab5 (ESP32-P4) | **Source** | rtl_tcp over Wi-Fi gives IQ. USB serial gives status only. | **Guess partly wrong.** Over serial without pairing, the Tab5 only answers status questions (`RTL_FREQ`, `RTL_SIGNAL`, `RTL_STATUS`, `RTL_UI STATUS`). Tuning needs the PAIR/AUTH handshake, and serial has no live IQ stream, only short fixed captures. So **serial can't feed the recorder.** For recording from a Tab5, use its rtl_tcp server. Its own small web page (`RTL_WEB`) stays as it is. |
| C6 (ESP32-C6) | **Neither** | none | **Guess wrong.** `apps/orcsdr-c6-bridge` only updates the Tab5's Wi-Fi coprocessor firmware. It has no radio and no protocol of its own. |

## What each release will contain (new assets)

| Asset | For | Inside |
|---|---|---|
| `orcsdr-web-<ver>-windows-x64.zip` | Windows PCs | Pinned `node.exe` (Node 24 LTS), the server as one bundled file, the built UI, `Start OrcSDR Web.cmd`, and `install-autostart.ps1` (optional start at logon, no admin needed). |
| `orcsdr-web-<ver>-linux-x64.tar.gz` | Linux PCs | Pinned `node`, the server, the UI, `orcsdr-web.service` (systemd) and `install.sh`. |
| `orcsdr-web-<ver>-linux-arm64.tar.gz` | Pi 4 (64-bit Pi OS) and other ARM boards | Same, plus `orcsdr-pi-bridge` built on an ARM runner. It needs `librtlsdr` from apt. |
| `orcsdr-tv-<ver>.apk` | Android TV | The TV app, now with a "console address" setting. **Only if you OK it** (see question 3). |
| `SHA256SUMS.txt`, `build-info.json` | all | The existing nightly files, extended with the new assets. |

Nothing needs a separate Node install. `tools/release/web-console-release.json` pins the Node version
and its download checksums, the same way `esptool-release.json` pins esptool.

If the Pi turns out to run 32-bit Pi OS, I add a `linux-armhf` tarball. I'll check before building.

## Safety defaults

- **The server listens on 127.0.0.1 (this computer only) by default.** Today the Pi code defaults
  to `0.0.0.0`, which means the whole network. For the LAN, the install script needs an explicit
  `--bind <address>`.
- The rtl_tcp client never sends the bias-tee command. If asked to turn the bias tee on, it refuses.
- The rtl_tcp server setting on the Pi stays as it is: off, and loopback-only unless set.
- The Tab5 back end only sends commands that need no pairing. It never flashes, never pairs and never
  writes settings. The proposed `RTL_IQREC_*` commands stay a proposal only.

## How the code moves (steps 2 and 3 of the brief)

1. Move `apps/orcsdr-pi/web/*` to `components/orcsdr-web/` with `git mv`, so history follows.
   `apps/orcsdr-pi/web` keeps a short README pointing at the new home, and the Pi build and README
   use the new path.
2. Remove the Pi assumptions:
   - Data, recordings and settings folders come from env vars (`ORCSDR_DATA_DIR`,
     `ORCSDR_RECORDINGS_DIR`, `ORCSDR_SETTINGS_FILE`), with per-OS defaults:
     `%LOCALAPPDATA%\OrcSDR` on Windows, `~/.local/share/orcsdr` on Linux. The Pi keeps `~/orcsdr`
     through its unit file, so nothing moves on your Pi.
   - The Tab5 assets the server serves (`web_console.html`, `web_audio.js`, the badge, the FT8 world
     data, the SSTV test pattern) are copied into the package at build time instead of being read
     from the checkout.
3. Add one receiver interface, `ReceiverBackend` (status, tune, rate, gain, IQ stream). The
   recorder's existing `IqSource` already has this shape. The dashboards (`/api/status`,
   `/api/spectrum`, `/api/action`) and the recorder go through it only. Back ends:
   - `bridge`: today's `receiver.ts`, unchanged in behaviour.
   - `rtltcp`: a TCP client using the standard rtl_tcp commands (frequency, rate, gain mode, gain,
     ppm, AGC). Bias tee is blocked.
   - `tab5-serial`: read-only status over the serial port. It reports "no IQ", and the recorder
     says so plainly.
   - `sim`: today's simulated state.
   - The back end is picked with `ORCSDR_RECEIVER=bridge|rtltcp|tab5-serial|sim` (plus
     `ORCSDR_RTLTCP=host:port` and `ORCSDR_TAB5_PORT=COM5`). Default: `bridge` on Linux if the
     binary is there, otherwise `sim`.
4. Tests:
   - The existing 14 recorder tests.
   - New tests for each back end: rtl_tcp against a fake server in the test, the serial line parser,
     and sim.
   - A route test that records through each back end that has IQ.

## Release pipeline

- New `.github/workflows/web-console-tests.yml`, run on every PR that touches
  `components/orcsdr-web/**`. It runs `node --test`, `vite build` and `tsc --noEmit`, plus the package
  build as a dry run.
- `firmware-nightly.yml` gets a `web-console` job. It builds the packages and adds them to the
  `nightly` upload, the `SHA256SUMS.txt` and the "keep" list. Firmware steps don't change.
- `v*` releases: **no tag workflow exists today.** Releases are built by hand with
  `tools/release/build-installer.ps1` and `gh`. Plan: a new `web-console-release.yml` on `v*` tags.
  It attaches the packages plus `SHA256SUMS-web-console.txt`, so it never overwrites the hand-made
  firmware checksums.
- `tools/release/build-web-console.ps1` and `.sh` build the same packages on this PC, so I can check
  everything locally without pushing.

## Docs

- `docs/web-console/install-windows.md`, `install-linux.md`, `install-pi.md` and
  `install-android-tv.md`.
- README links and a CHANGELOG entry.
- `tools/check_documentation_truth.py` must pass.

## Proof on real devices (step 7)

1. **Windows first, no Pi services touched.** Run the Windows package on this PC with
   `ORCSDR_RECEIVER=rtltcp` pointed at the Pi's running `rtl-tcp.service` (192.168.1.218:1234).
   Record 10 s at 162.475 MHz, download it, and compare the sha256 with `Get-FileHash`.
2. **Pi second.** This needs your OK at that moment, for three things:
   - stop `rtl-tcp.service`,
   - put the new server on the Pi and restart `orcsdr-pi`,
   - start `rtl-tcp.service` again afterwards.

   Then the same 10 s test through the bridge. `theorc-warband.service` is not touched.

## Questions for Erik before I start

1. **Windows install.** Today's "installer" zip only flashes the Tab5. I suggest a **separate
   Windows zip** for the web console, with an optional "start when I log in". Then the flasher never
   mixes with a background server. OK, or do you want it inside the flasher zip?
2. **Pi network access.** The new default is "this computer only". Your Pi serves the LAN today.
   I'll keep your Pi on the LAN by setting its address explicitly (`192.168.1.218`). OK?
3. **Android TV.** Change the TV app so it can open the Pi or a PC console, not only the Tab5? And
   should the APK go into releases? It would be debug-signed, because there's no release signing
   key, and I won't make one without you.
4. **Tag releases.** OK to add a new workflow that runs when a `v*` tag is pushed?

## Not in this task

- `RTL_IQREC_*` serial commands in the Tab5 firmware (proposal only).
- Real demodulated audio from the dongle in the console (today it is still simulated).
- A Windows tray app (the logon task covers "starts by itself" for now).
