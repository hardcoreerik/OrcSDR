#!/usr/bin/env bash
# OrcSDR Elecrow CrowPanel Advanced 9.0" (1024x600, ESP32-P4 rev v1.3) build:
# thin wrapper over build-tab5-idf.sh --board CrowPanel9.
set -euo pipefail
script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$script_dir/build-tab5-idf.sh" --board CrowPanel9 "$@"
