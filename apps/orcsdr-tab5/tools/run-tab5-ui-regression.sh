#!/usr/bin/env bash
# macOS/POSIX equivalent of apps/orcsdr-tab5/tools/run-tab5-ui-regression.ps1.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "$script_dir/../../.." && pwd)"
# shellcheck source=../../../tools/orcsdr-env.sh
source "$repo_root/tools/orcsdr-env.sh"

py="$(orcsdr_find_python)"
exec "$py" "$script_dir/run-tab5-ui-regression.py" "$@"
