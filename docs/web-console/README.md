# OrcSDR web console

The OrcSDR web console is the Mission Control page in a browser: live spectrum,
tuning, the dashboards, and the **IQ Recorder** (timed recordings you can
download, each with a sha256 checksum). One version runs on every computer that
can host it, and every OrcSDR release and nightly includes it.

## What each device does

| Device | Role | Install page |
|---|---|---|
| Windows PC | Runs the console. Gets the radio over rtl_tcp (a dongle on the PC, the Pi, or a Tab5), or a Tab5 on USB for status only. | [install-windows.md](install-windows.md) |
| Linux PC | Runs the console, same radio choices as Windows. | [install-linux.md](install-linux.md) |
| Raspberry Pi 4/5 (64-bit Pi OS) | Runs the console and drives its own dongle (for example the PI AIO V1 HAT) through the included bridge. | [install-pi.md](install-pi.md) |
| Android TV | Shows a console from a Pi, a PC or a Tab5. It doesn't run the server. | [install-android-tv.md](install-android-tv.md) |
| Tab5 | A radio source: rtl_tcp over Wi-Fi gives IQ, USB serial gives status only. Its own small read-only web page stays as it is. | [docs/API_SERIAL_CLI.md](../API_SERIAL_CLI.md) |
| C6 | Not involved: it is the Tab5's Wi-Fi chip. | n/a |

## Release files

From the [Releases page](https://github.com/hardcoreerik/OrcSDR/releases) (the
`nightly` prerelease has the same files, named `orcsdr-web-nightly-<commit>-...`):

| File | For |
|---|---|
| `orcsdr-web-<version>-windows-x64.zip` | Windows 10/11 |
| `orcsdr-web-<version>-linux-x64.tar.gz` | Linux PCs (x86-64) |
| `orcsdr-web-<version>-linux-arm64.tar.gz` | Raspberry Pi 4/5 with 64-bit Pi OS, other 64-bit ARM boards |
| `SHA256SUMS-web-console.txt` (release) or `SHA256SUMS.txt` (nightly) | Checksums of the files above |

Each package includes its own Node runtime, so there is nothing else to install.

Check a download before you use it:

```powershell
Get-FileHash .\orcsdr-web-v0.8.0-windows-x64.zip -Algorithm SHA256
```

```bash
sha256sum -c SHA256SUMS-web-console.txt --ignore-missing
```

## Safety defaults

- The console answers **only the computer it runs on** (127.0.0.1) until you set
  a LAN address on purpose.
- Receive-only: no back end ever turns a bias tee on, and the recorder refuses to
  record if a receiver reports one on.
- The Tab5 back end only asks status questions. It never pairs, tunes, changes
  settings or flashes.
- An rtl_tcp server is plaintext and has no password. Keep it on your LAN and
  never forward port 1234 through your router.

## Choosing the radio

Set `ORCSDR_RECEIVER` in the settings file (`settings.env` on Windows,
`/etc/orcsdr-web.env` on Linux):

| Value | Radio |
|---|---|
| `sim` | No radio: a simulated signal. Good for a first look. |
| `rtltcp` | Any rtl_tcp server, set by `ORCSDR_RTLTCP=address:port`: `rtl_tcp` with a dongle on this computer (`127.0.0.1:1234`), the Pi, or a Tab5 over Wi-Fi. Only one program can use an rtl_tcp server at a time. |
| `tab5-serial` | A Tab5 on USB (`ORCSDR_TAB5_PORT=COM5` or `/dev/ttyACM0`): frequency, band, signal level. No spectrum from the radio and no recording. |
| `bridge` | The Pi's own dongle through `orcsdr-pi-bridge` (Pi package). |
| `auto` | `bridge` when the bridge is installed, otherwise `sim`. |

All settings: [components/orcsdr-web/README.md](../../components/orcsdr-web/README.md).
Recording API and file format: [apps/orcsdr-pi/docs/recording-sessions.md](../../apps/orcsdr-pi/docs/recording-sessions.md).
