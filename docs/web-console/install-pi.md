# OrcSDR web console on a Raspberry Pi

For a Raspberry Pi 4 or 5 with **64-bit** Raspberry Pi OS (bookworm or later) and
an RTL-SDR, for example the PI AIO V1 HAT. Check with `uname -m`: it must say
`aarch64`. (32-bit Pi OS is not supported by the packaged Node runtime.)

## Install

```bash
sudo apt install librtlsdr0
tar xzf orcsdr-web-<version>-linux-arm64.tar.gz
cd orcsdr-web-<version>-linux-arm64
sudo ./install.sh --bind <the Pi's LAN address>
```

The package includes `orcsdr-pi-bridge` (built for Debian bookworm), so the
console drives the dongle directly (`ORCSDR_RECEIVER=auto` picks it). Leave out
`--bind` to keep the console on the Pi only.

To keep the recordings and settings of an older manual setup in `~/orcsdr`:

```bash
sudo ./install.sh --bind 192.168.1.218 --user pi --data-dir /home/pi/orcsdr
```

## One program per dongle

Only one program can hold the dongle. If `rtl-tcp.service` or an older
`orcsdr-pi.service` is running, the console can't open it and falls back to the
simulated signal. Stop the other one first, for example:

```bash
sudo systemctl stop rtl-tcp
sudo systemctl restart orcsdr-web
```

`install.sh` refuses to start next to a running `orcsdr-pi.service`; disable that
one first (`sudo systemctl disable --now orcsdr-pi`) or install with `--no-start`.

The console can also share the dongle over the network: the IQ Recorder page has
an rtl_tcp server setting (off by default, this Pi only unless you pick a LAN
address). The Pi's own kernel setup for the HAT (DVB driver blacklist, udev rule)
is in [apps/orcsdr-pi/README.md](../../apps/orcsdr-pi/README.md).

## Check a recording

On the IQ Recorder page, run the preset "10 s test @ 162.475", then from a PC:

```powershell
curl.exe --noproxy '*' -D - -o test.cu8 http://<pi>:3000/api/recordings/<file>.cu8
Get-FileHash .\test.cu8 -Algorithm SHA256
```

The hash must equal the `X-Content-SHA256` header.

Everything else (options, update, uninstall) is as on [Linux](install-linux.md).
