# OrcSDR on Android TV

The TV app shows an OrcSDR console full screen. It doesn't run the server
itself: the console comes from a Pi or PC running the OrcSDR web console, or from
a Tab5's own small web page.

## Set up the console host first

The Pi or PC must answer on the LAN, not only on itself:

- Pi or Linux: `sudo ./install.sh --bind <its LAN address>`
- Windows: `ORCSDR_WEB_BIND=<its LAN address>` in `settings.env`, and allow the
  port in Windows Firewall

## Install the app

Build it and sideload it with adb (USB debugging on the TV): see
[apps/orcsdr-tv/README.md](../../apps/orcsdr-tv/README.md). The APK isn't part of
the release files yet.

## Use

1. Open OrcSDR on the TV. Before an address is chosen it opens the bench Tab5
   (`192.168.1.75`).
2. Press **MENU** or hold **BACK** to open the connect screen. It also opens by
   itself if the console can't be reached.
3. Type the address with the on-screen pad: a Tab5 as `192.168.1.75`, a Pi or PC
   console with its port, for example `192.168.1.218:3000`. Choose
   **Open console**. The TV remembers it.
