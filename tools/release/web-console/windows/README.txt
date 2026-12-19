OrcSDR web console for Windows
==============================

Nothing else to install: Node is included (runtime\node.exe).

Start:   double-click "Start OrcSDR Web.cmd". The browser opens http://127.0.0.1:3000/.
Stop:    close that window.
Radio:   edit settings.env (ORCSDR_RECEIVER). Default is a simulated signal.
         - rtltcp: a dongle on this PC with rtl_tcp.exe, or the Pi, or a Tab5 over Wi-Fi.
         - tab5-serial: a Tab5 on USB, status only. It never flashes or changes the Tab5.
Start at login (optional):
         powershell -ExecutionPolicy Bypass -File .\install-autostart.ps1
         (remove with -Remove)
Recordings: %LOCALAPPDATA%\OrcSDR\captures. Each download has its sha256 in the
         X-Content-SHA256 header and in the .json sidecar.

Safety:  the console answers this PC only unless you set ORCSDR_WEB_BIND.
         Receive-only: it never turns a bias tee on.

Full guide: docs/web-console/install-windows.md in the OrcSDR repository.
