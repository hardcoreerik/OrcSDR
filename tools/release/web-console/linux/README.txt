OrcSDR web console for Linux and the Raspberry Pi
=================================================

Nothing else to install: Node is included (runtime/node).

Try it:    ./start.sh             then open http://127.0.0.1:3000/  (Ctrl-C stops)
Install:   sudo ./install.sh      a systemd service, orcsdr-web
           sudo ./install.sh --bind <this machine's LAN address>   to reach it from the LAN
           sudo ./install.sh --help                                 all options
Radio:     ORCSDR_RECEIVER in orcsdr-web.env (/etc/orcsdr-web.env once installed):
           auto (the Pi bridge in app/bin if present, otherwise simulated), bridge,
           rtltcp (any rtl_tcp server), tab5-serial (status only), sim.
           The Pi bridge needs librtlsdr:  sudo apt install librtlsdr0
Recordings: <data folder>/captures, each with a .json sidecar holding its sha256.

Safety:    answers this computer only unless you pass --bind.
           Receive-only: it never turns a bias tee on.

Full guide: docs/web-console/install-linux.md and install-pi.md in the OrcSDR repository.
