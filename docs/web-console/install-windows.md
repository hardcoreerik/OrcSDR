# OrcSDR web console on Windows

## Install

1. Download `orcsdr-web-<version>-windows-x64.zip` from the release (or the
   `nightly` prerelease) and check its sha256 (see [README](README.md)).
2. Right-click the zip, **Extract All**, and pick a folder you keep, for example
   `C:\OrcSDR\web`.
3. Double-click **Start OrcSDR Web.cmd**. A window opens and your browser shows
   `http://127.0.0.1:3000/`. Close the window to stop the console.

The first start uses a simulated signal. Nothing is installed in Windows itself.

## Use a real radio

Open `settings.env` in Notepad, change it, save, and start the console again.

- **A dongle on this PC:** run `rtl_tcp.exe -a 127.0.0.1` (from the rtl-sdr
  tools), then set `ORCSDR_RECEIVER=rtltcp` and `ORCSDR_RTLTCP=127.0.0.1:1234`.
- **The Pi's rtl_tcp server:** `ORCSDR_RECEIVER=rtltcp` and
  `ORCSDR_RTLTCP=192.168.1.218:1234`. Only one program can use it at a time.
- **A Tab5 over Wi-Fi:** turn on the Tab5's rtl_tcp server, then use its address
  the same way.
- **A Tab5 on USB (status only):** `ORCSDR_RECEIVER=tab5-serial` and
  `ORCSDR_TAB5_PORT=COM5` (Device Manager shows the port). This never flashes or
  changes the Tab5.

## Start when you log in (optional)

In the folder, right-click, **Open in Terminal**, and run:

```powershell
powershell -ExecutionPolicy Bypass -File .\install-autostart.ps1
```

It adds a Windows scheduled task for your user (no admin) that starts the console
hidden at login. To undo it:

```powershell
powershell -ExecutionPolicy Bypass -File .\install-autostart.ps1 -Remove
```

## Recordings

Open the **IQ Recorder** page (`http://127.0.0.1:3000/#/recorder`). Files are in
`%LOCALAPPDATA%\OrcSDR\captures` (change it with `ORCSDR_DATA_DIR` in
`settings.env`). Each download carries its sha256 in the `X-Content-SHA256`
header and in its `.json` sidecar. To check one:

```powershell
Get-FileHash .\<file>.cu8 -Algorithm SHA256
```

## Other devices on your network

By default only this PC can open the console. To let a TV or phone open it, set
`ORCSDR_WEB_BIND` to this PC's LAN address (for example `192.168.1.50`), allow the
port in Windows Firewall when asked, and restart. Don't open it to the internet.

## Update or remove

Stop the console, delete the folder, and extract the new zip in its place (keep
your `settings.env`). Your recordings stay in `%LOCALAPPDATA%\OrcSDR`. If you
used the logon task, run `install-autostart.ps1 -Remove` first.
