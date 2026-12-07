#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_root"
build_dir="$(mktemp -d)"
trap 'rm -rf "$build_dir"' EXIT

python3 tools/generate_crypto_vectors.py "$build_dir/generated_crypto_vectors.inc"

sources=(tests/pocsag_crypto_tests.cpp apps/orcsdr-tab5/core/pager_app_layer.cpp)
common=(-std=c++17 -Wall -Wextra -Werror -pedantic -ffunction-sections -fdata-sections -I"$build_dir" -Iapps/orcsdr-tab5/core -Iapps/orcsdr-tab5/ui -Itests)

g++ "${common[@]}" -O2 "${sources[@]}" -Wl,--gc-sections -lm -o "$build_dir/pocsag_crypto_tests"
"$build_dir/pocsag_crypto_tests"

g++ "${common[@]}" -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  "${sources[@]}" -Wl,--gc-sections -lm -o "$build_dir/pocsag_crypto_tests_sanitized"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  "$build_dir/pocsag_crypto_tests_sanitized"
