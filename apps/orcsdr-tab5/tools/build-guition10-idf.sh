#!/usr/bin/env bash
# OrcSDR Guition JC8012P4A1 10.1" (1280x800) build: thin wrapper over build-tab5-idf.sh --board Guition10.
set -euo pipefail
script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$script_dir/build-tab5-idf.sh" --board Guition10 "$@"
