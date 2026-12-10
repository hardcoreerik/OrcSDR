#!/usr/bin/env bash
# Weak-signal benchmark: replays each noise level made by tools/p25p2_degrade.py and prints one TOTAL line per level.
# usage: p25p2-bench.sh <wacn> <system> <nac[,nac]> <bench_dir>
set -euo pipefail
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build="$(mktemp -d)"
trap 'rm -rf "$build"' EXIT
inc=(-I"$repo/components/mbelib" -I"$repo/components/orcsdr_vocoder")
for source in "$repo"/components/mbelib/*.c "$repo"/components/orcsdr_vocoder/orcsdr_vocoder.c; do
  cc -std=gnu11 -O2 -w "${inc[@]}" -c "$source" -o "$build/$(basename "$source" .c).o"
done
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I"${UI_DIR:-$repo/apps/orcsdr-tab5/ui}" "${inc[@]}" "$repo/tools/p25p2_replay.cpp" "$build"/*.o -lm -o "$build/p25p2_replay"
for level in "$4"/snr_*; do
  printf '%s ' "$(basename "$level")"
  "$build/p25p2_replay" "$1" "$2" "$3" "$level"/*.f32 | grep '^TOTAL'
done
