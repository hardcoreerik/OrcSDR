#!/usr/bin/env bash
# OrcSDR Guition JC1060F570C 7" (1024x600, ESP32-S31) build: thin wrapper over build-tab5-idf.sh --board Guition7.
set -euo pipefail
script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$script_dir/build-tab5-idf.sh" --board Guition7 "$@"
