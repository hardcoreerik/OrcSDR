#!/usr/bin/env bash
# macOS/POSIX equivalent of tools/get_from_tab5_sd.ps1.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=orcsdr-env.sh
source "$script_dir/orcsdr-env.sh"

py="$(orcsdr_find_python)"
exec "$py" "$script_dir/orcsdr_serial.py" sd-get --no-verify-sha256 --overwrite "$@"
