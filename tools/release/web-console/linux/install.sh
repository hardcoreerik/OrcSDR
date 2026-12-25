#!/bin/sh
# Installs the OrcSDR web console as a systemd service. Run from the unpacked folder:
#
#   sudo ./install.sh                         this computer only (127.0.0.1:3000)
#   sudo ./install.sh --bind 192.168.1.218    also answer on that LAN address
#   sudo ./install.sh --receiver rtltcp --rtltcp 192.168.1.218:1234
#   sudo ./install.sh --user pi --data-dir /home/pi/orcsdr   keep a Pi's existing data
#   sudo ./install.sh --no-start              install, but do not start it now
#   sudo ./install.sh --uninstall             remove the service and /opt/orcsdr-web
#                                             (recordings and /etc/orcsdr-web.env stay)
#
# Run again to update: the service user, the data folder and /etc/orcsdr-web.env stay
# as they are; only the options you pass change them.
set -eu

PREFIX=
ENV_FILE=/etc/orcsdr-web.env
UNIT=/etc/systemd/system/orcsdr-web.service
RUN_USER=
DATA_DIR=
BIND=
RECEIVER=
RTLTCP=
TAB5_PORT=
PORT=
START=1
UNINSTALL=0

die() { echo "install.sh: $*" >&2; exit 1; }
while [ $# -gt 0 ]; do
  case "$1" in
    --bind) BIND=${2:?}; shift 2 ;;
    --port) PORT=${2:?}; shift 2 ;;
    --receiver) RECEIVER=${2:?}; shift 2 ;;
    --rtltcp) RTLTCP=${2:?}; shift 2 ;;
    --tab5-port) TAB5_PORT=${2:?}; shift 2 ;;
    --user) RUN_USER=${2:?}; shift 2 ;;
    --data-dir) DATA_DIR=${2:?}; shift 2 ;;
    --prefix) PREFIX=${2:?}; shift 2 ;;
    --no-start) START=0; shift ;;
    --uninstall) UNINSTALL=1; shift ;;
    -h|--help) sed -n '2,13p' "$0"; exit 0 ;;
    *) die "unknown option $1 (see --help)" ;;
  esac
done
[ "$(id -u)" -eq 0 ] || die "run with sudo"
command -v systemctl >/dev/null || die "systemd is needed"

# What an earlier install chose stands, unless an option says otherwise.
installed() { [ ! -f "$2" ] || sed -n "s|^$1=||p" "$2" | tail -n 1 | tr -d '"\r'; }
[ -n "$PREFIX" ] || PREFIX=$(installed WorkingDirectory "$UNIT")
[ -n "$PREFIX" ] || PREFIX=/opt/orcsdr-web
[ -n "$RUN_USER" ] || RUN_USER=$(installed User "$UNIT")
[ -n "$RUN_USER" ] || RUN_USER=orcsdr
[ -n "$DATA_DIR" ] || DATA_DIR=$(installed ORCSDR_DATA_DIR "$ENV_FILE")

if [ "$UNINSTALL" -eq 1 ]; then
  systemctl disable --now orcsdr-web 2>/dev/null || true
  rm -f "$UNIT"
  systemctl daemon-reload
  rm -rf "$PREFIX"
  echo "Removed the service and $PREFIX. Kept $ENV_FILE and the recordings."
  exit 0
fi

here=$(cd "$(dirname "$0")" && pwd)
if [ ! -x "$here/runtime/node" ] || [ ! -f "$here/app/server.mjs" ]; then
  die "run this from the unpacked orcsdr-web folder"
fi
"$here/runtime/node" --version >/dev/null 2>&1 || die "the bundled node does not run on this CPU ($(uname -m)); use the matching package"

case "$RECEIVER" in ''|auto|bridge|rtltcp|tab5-serial|sim) ;; *) die "--receiver must be auto, bridge, rtltcp, tab5-serial or sim" ;; esac
case "$BIND" in ''|127.0.0.1|0.0.0.0) ;; *)
  ip -o -4 addr show 2>/dev/null | grep -q " inet $BIND/" || die "--bind $BIND is not an address of this machine" ;;
esac
case "$PORT" in ''|*[!0-9]*) [ -z "$PORT" ] || die "--port must be a number" ;; esac

# The service user. A new one is a system user with no login.
if ! id "$RUN_USER" >/dev/null 2>&1; then
  useradd --system --home-dir /var/lib/orcsdr-web --shell /usr/sbin/nologin "$RUN_USER"
fi
for g in plugdev dialout; do getent group "$g" >/dev/null || groupadd --system "$g"; done
usermod -aG plugdev,dialout "$RUN_USER"
RUN_GROUP=$(id -gn "$RUN_USER")
if [ -z "$DATA_DIR" ]; then
  if [ "$RUN_USER" = orcsdr ]; then
    DATA_DIR=/var/lib/orcsdr-web
  else
    DATA_DIR="$(getent passwd "$RUN_USER" | cut -d: -f6)/orcsdr"
  fi
fi

if systemctl is-active --quiet orcsdr-pi 2>/dev/null; then
  echo "Note: orcsdr-pi.service is running and holds the dongle and port 3000."
  echo "      Stop it first (sudo systemctl disable --now orcsdr-pi) or use --no-start."
  [ "$START" -eq 0 ] || die "refusing to start next to orcsdr-pi.service"
fi

# Files.
systemctl stop orcsdr-web 2>/dev/null || true
mkdir -p "$PREFIX"
rm -rf "$PREFIX/app" "$PREFIX/runtime"
cp -R "$here/app" "$here/runtime" "$PREFIX/"
cp "$here/build-info.json" "$here/LICENSE.txt" "$PREFIX/" 2>/dev/null || true
chmod 755 "$PREFIX/runtime/node"
[ ! -f "$PREFIX/app/bin/orcsdr-pi-bridge" ] || chmod 755 "$PREFIX/app/bin/orcsdr-pi-bridge"
mkdir -p "$DATA_DIR/captures"
chown -R "$RUN_USER:$RUN_GROUP" "$DATA_DIR"

# Settings: keep an existing file, change only what was asked.
[ -f "$ENV_FILE" ] || cp "$here/orcsdr-web.env" "$ENV_FILE"
setkey() {
  if grep -q "^$1=" "$ENV_FILE"; then
    sed -i "s|^$1=.*|$1=$2|" "$ENV_FILE"
  elif grep -q "^# *$1=" "$ENV_FILE"; then
    sed -i "s|^# *$1=.*|$1=$2|" "$ENV_FILE"
  else
    echo "$1=$2" >> "$ENV_FILE"
  fi
}
setkey ORCSDR_DATA_DIR "$DATA_DIR"
[ -z "$BIND" ] || setkey ORCSDR_WEB_BIND "$BIND"
[ -z "$PORT" ] || setkey PORT "$PORT"
[ -z "$RECEIVER" ] || setkey ORCSDR_RECEIVER "$RECEIVER"
[ -z "$RTLTCP" ] || setkey ORCSDR_RTLTCP "$RTLTCP"
[ -z "$TAB5_PORT" ] || setkey ORCSDR_TAB5_PORT "$TAB5_PORT"
chmod 644 "$ENV_FILE"

sed -e "s|@USER@|$RUN_USER|g" -e "s|@GROUP@|$RUN_GROUP|g" -e "s|@PREFIX@|$PREFIX|g" \
  "$here/orcsdr-web.service" > "$UNIT"
# ProtectSystem=full leaves /home and /var writable, which is where the data lives.
systemctl daemon-reload
systemctl enable orcsdr-web >/dev/null
if [ "$START" -eq 1 ]; then
  systemctl restart orcsdr-web
  sleep 2
  systemctl --no-pager --lines=5 status orcsdr-web || true
fi
bind=$(grep '^ORCSDR_WEB_BIND=' "$ENV_FILE" | cut -d= -f2)
port=$(grep '^PORT=' "$ENV_FILE" | cut -d= -f2)
echo
echo "OrcSDR web console installed: http://${bind:-127.0.0.1}:${port:-3000}/"
echo "Settings: $ENV_FILE   Recordings: $DATA_DIR/captures"
