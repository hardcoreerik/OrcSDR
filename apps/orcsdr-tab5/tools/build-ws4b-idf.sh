#!/usr/bin/env bash
# OrcSDR Waveshare ESP32-P4-WIFI6-Touch-LCD-4B (720x720) build: thin wrapper over build-tab5-idf.sh --board WS4B.
set -euo pipefail
script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$script_dir/build-tab5-idf.sh" --board WS4B "$@"
