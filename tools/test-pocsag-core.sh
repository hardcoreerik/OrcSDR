#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_root"
build_dir="$(mktemp -d)"
trap 'rm -rf "$build_dir"' EXIT

sources=(tests/pocsag_core_tests.cpp apps/orcsdr-tab5/ui/pocsag_decoder_core.cpp apps/orcsdr-tab5/ui/flex_decoder_core.cpp apps/orcsdr-tab5/ui/ermes_decoder_core.cpp apps/orcsdr-tab5/core/pager_app_layer.cpp)
common=(-std=c++17 -Wall -Wextra -Werror -pedantic -ffunction-sections -fdata-sections -Iapps/orcsdr-tab5/ui -Iapps/orcsdr-tab5/core -Itests)

g++ "${common[@]}" -O2 "${sources[@]}" -Wl,--gc-sections -lm -o "$build_dir/pocsag_core_tests"
"$build_dir/pocsag_core_tests"

g++ "${common[@]}" -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  "${sources[@]}" -Wl,--gc-sections -lm -o "$build_dir/pocsag_core_tests_sanitized"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  "$build_dir/pocsag_core_tests_sanitized"

g++ -std=c++17 -Wall -Wextra -Werror -Iapps/orcsdr-tab5/core tests/pager_charset_tests.cpp \
  apps/orcsdr-tab5/core/pager_charset.cpp -o "$build_dir/pager_charset_tests"
"$build_dir/pager_charset_tests"
