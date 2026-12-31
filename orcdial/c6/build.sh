#!/usr/bin/env bash
# macOS/POSIX equivalent of orcdial/c6/build.ps1.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$script_dir/../.." && pwd)"
# shellcheck source=../../tools/orcsdr-env.sh
source "$repo/tools/orcsdr-env.sh"

idf_path=""
while [ $# -gt 0 ]; do
  case "$1" in
    --idf-path) idf_path="$2"; shift 2 ;;
    -h|--help) echo "Usage: build.sh [--idf-path <esp-idf-5.5.4>]"; exit 0 ;;
    *) echo "ERROR: Unknown option: $1" >&2; exit 2 ;;
  esac
done

common_git_dir="$(git -C "$repo" rev-parse --path-format=absolute --git-common-dir)"
source_dir="$(dirname "$common_git_dir")/.orcsdr-cache/hosted-c6/src"
lock_rev="$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["source_revision"])' "$repo/tools/release/hosted-c6-release.json")"

if [ ! -e "$source_dir/.orcsdr-components/esp_hosted" ]; then
  echo "ERROR: Pinned ESP-Hosted source cache is unavailable at $source_dir" >&2
  exit 1
fi
if [ "$(git -C "$source_dir" rev-parse HEAD)" != "$lock_rev" ]; then
  echo "ERROR: ESP-Hosted source revision mismatch." >&2
  exit 1
fi

orcsdr_activate_idf "$idf_path" "5.5"

cd "$script_dir"
component_root="$source_dir/.orcsdr-components"
if [ ! -f sdkconfig ]; then
  idf.py -B build -D "EXTRA_COMPONENT_DIRS=$component_root" set-target esp32c6
fi
idf.py -B build -D "EXTRA_COMPONENT_DIRS=$component_root" build
