#!/usr/bin/env bash
# Builds and runs the Phase II replay report. Arguments are passed to tools/p25p2_replay.cpp.
set -euo pipefail
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build="$(mktemp -d)"
trap 'rm -rf "$build"' EXIT
inc=(-I"$repo/components/mbelib" -I"$repo/components/orcsdr_vocoder")
for source in "$repo"/components/mbelib/*.c "$repo"/components/orcsdr_vocoder/orcsdr_vocoder.c; do
  cc -std=gnu11 -O2 -w "${inc[@]}" -c "$source" -o "$build/$(basename "$source" .c).o"
done
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$repo/apps/orcsdr-tab5/ui" "${inc[@]}" "$repo/tools/p25p2_replay.cpp" "$build"/*.o -lm -o "$build/p25p2_replay"
"$build/p25p2_replay" "$@"
