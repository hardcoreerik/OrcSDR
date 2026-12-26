# OrcSDR web console on Linux

For x86-64 PCs with systemd. On a Raspberry Pi, see [install-pi.md](install-pi.md).

## Try it

```bash
tar xzf orcsdr-web-<version>-linux-x64.tar.gz
cd orcsdr-web-<version>-linux-x64
./start.sh
```

Open `http://127.0.0.1:3000/`. Ctrl-C stops it. Settings are in
`orcsdr-web.env` next to `start.sh`.

## Install as a service

```bash
sudo ./install.sh
```

This copies the console to `/opt/orcsdr-web`, makes a system user `orcsdr`
(in the `plugdev` and `dialout` groups for USB radios), keeps recordings in
`/var/lib/orcsdr-web/captures`, writes `/etc/orcsdr-web.env`, and starts the
`orcsdr-web` service. Useful options (`sudo ./install.sh --help` lists all):

| Option | What it does |
|---|---|
| `--bind 192.168.1.50` | Also answer on this LAN address (default: this computer only). |
| `--port 3000` | Console port. |
| `--receiver rtltcp --rtltcp 192.168.1.218:1234` | Use an rtl_tcp server. |
| `--receiver tab5-serial --tab5-port /dev/ttyACM0` | A Tab5 on USB, status only. |
| `--user NAME --data-dir DIR` | Run as an existing user and keep data there. |
| `--no-start` | Install but don't start. |
| `--uninstall` | Remove the service and `/opt/orcsdr-web` (recordings and settings stay). |

Running `install.sh` again (for an update) keeps the service user, the data
folder and `/etc/orcsdr-web.env`, and changes only the options you pass.

The console answers to its addresses, `localhost` and this machine's own name. To
reach it by another DNS name or through a reverse proxy, list that name in
`ORCSDR_WEB_HOSTS` in `/etc/orcsdr-web.env`.

```bash
systemctl status orcsdr-web
journalctl -u orcsdr-web -f
sudo systemctl restart orcsdr-web     # after editing /etc/orcsdr-web.env
```

## A dongle on this PC

Either run `rtl_tcp -a 127.0.0.1` and use `--receiver rtltcp`, or build the Pi
bridge for this PC (`apps/orcsdr-pi/README.md`) and point `ORCSDR_PI_BRIDGE` at
it with `ORCSDR_RECEIVER=bridge`.
