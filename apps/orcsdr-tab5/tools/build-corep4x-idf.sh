#!/usr/bin/env bash
# OrcSDR CoreP4X build: thin wrapper over build-tab5-idf.sh --board CoreP4X.
set -euo pipefail
script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$script_dir/build-tab5-idf.sh" --board CoreP4X "$@"
