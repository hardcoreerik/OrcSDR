#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_root"
build_dir="$(mktemp -d)"
trap 'rm -rf "$build_dir"' EXIT
# The built-in list converted to the SD pack block format: the SD pack check compares the two.
python3 tools/fcc_database/sd_pack_format.py apps/orcsdr-tab5/main/orcsdr_us_fcc.ordb.z \
  "$build_dir/orcsdr_us_fcc.orpk"

for mode in "-O2" "-g -fsanitize=address,undefined -fno-omit-frame-pointer"; do
  echo "Building and running pocsag_verifier_tests ($mode)..."
  g++ -std=c++17 -Wall -Wextra -Werror $mode \
    -Iapps/orcsdr-tab5/core -Iapps/orcsdr-tab5/ui -Iapps/orcsdr-tab5/storage \
    tests/pocsag_verifier_tests.cpp \
    apps/orcsdr-tab5/core/pocsag_verifier.cpp \
    apps/orcsdr-tab5/core/rf_database.cpp \
    apps/orcsdr-tab5/core/rf_sd_pack.cpp \
    apps/orcsdr-tab5/ui/pocsag_store.cpp \
    apps/orcsdr-tab5/ui/p25_config.cpp \
    -pthread -o "$build_dir/pocsag_verifier_tests"
  "$build_dir/pocsag_verifier_tests" apps/orcsdr-tab5/main/orcsdr_us_fcc.ordb.z \
    "$build_dir/orcsdr_us_fcc.orpk"
done
