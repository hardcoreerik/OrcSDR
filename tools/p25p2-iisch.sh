#!/usr/bin/env bash
# Builds and runs tools/p25p2_iisch.cpp. Arguments are passed through (learn | verify ...).
set -euo pipefail
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build="$(mktemp -d)"
trap 'rm -rf "$build"' EXIT
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$repo/apps/orcsdr-tab5/ui" "$repo/tools/p25p2_iisch.cpp" -o "$build/p25p2_iisch"
"$build/p25p2_iisch" "$@"
