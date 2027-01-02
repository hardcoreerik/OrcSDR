#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$repo_root"
capture="${1:-/mnt/f/AI/OrcSDR-data/captures/flex-931862500-20261206-080147-189s.cu8}"
if [[ ! -f "$capture" ]]; then
  echo "Capture not found: $capture" >&2
  exit 1
fi

build_dir="$(mktemp -d)"
trap 'rm -rf "$build_dir"' EXIT

g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic \
  -Iapps/orcsdr-tab5/ui -Iapps/orcsdr-tab5/core \
  tools/flex_capture_replay/replay_flex_cu8.cpp \
  apps/orcsdr-tab5/ui/flex_decoder_core.cpp \
  apps/orcsdr-tab5/ui/ermes_decoder_core.cpp \
  apps/orcsdr-tab5/ui/pocsag_decoder_core.cpp \
  apps/orcsdr-tab5/core/pager_app_layer.cpp \
  -lm -o "$build_dir/replay_flex_cu8"

"$build_dir/replay_flex_cu8" "$capture" 250000
