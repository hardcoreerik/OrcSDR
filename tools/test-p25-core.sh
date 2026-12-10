#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_root"
python3 tests/test_data_catalog.py
build_dir="$(mktemp -d)"
trap 'rm -rf "$build_dir"' EXIT

for source in components/mbelib/mbelib.c components/mbelib/imbe7200x4400.c components/mbelib/ecc.c; do
  name="$(basename "$source" .c)"
  cc -std=gnu11 -O2 -w -Icomponents/mbelib -c "$source" -o "$build_dir/$name.o"
  cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -fno-omit-frame-pointer \
    -Icomponents/mbelib -c "$source" -o "$build_dir/$name.san.o"
done

sources=(tests/p25_core_tests.cpp tests/p25_config_tests.cpp apps/orcsdr-tab5/ui/p25_decoder_core.cpp apps/orcsdr-tab5/ui/p25_voice.cpp apps/orcsdr-tab5/ui/p25_config.cpp)
objects=("$build_dir/mbelib.o" "$build_dir/imbe7200x4400.o" "$build_dir/ecc.o")
san_objects=("$build_dir/mbelib.san.o" "$build_dir/imbe7200x4400.san.o" "$build_dir/ecc.san.o")
common=(-std=c++17 -Wall -Wextra -Werror -pedantic -ffunction-sections -fdata-sections -Iapps/orcsdr-tab5/ui -Icomponents/mbelib)

g++ "${common[@]}" -O2 "${sources[@]}" "${objects[@]}" -Wl,--gc-sections -lm -o "$build_dir/p25_core_tests"
"$build_dir/p25_core_tests" tests/fixtures/p25_control_lane_453925.orciq

g++ "${common[@]}" -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  "${sources[@]}" "${san_objects[@]}" -Wl,--gc-sections -lm -o "$build_dir/p25_core_tests_sanitized"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  "$build_dir/p25_core_tests_sanitized" tests/fixtures/p25_control_lane_453925.orciq

# Phase II: message layer and call gate, demodulator against an independent waveform, and voice into the vocoder.
phase2=(g++ "${common[@]}" -Icomponents/orcsdr_vocoder -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer)
"${phase2[@]}" tests/p25p2_tests.cpp -o "$build_dir/p25p2_tests"
"$build_dir/p25p2_tests"
g++ "${common[@]}" -O2 tests/p25p2_demod_tests.cpp -lm -o "$build_dir/p25p2_demod_tests"
"$build_dir/p25p2_demod_tests"
for source in components/orcsdr_vocoder/orcsdr_vocoder.c components/mbelib/ambe3600x2450.c components/mbelib/ambe3600x2400.c; do
  cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -fno-omit-frame-pointer -Icomponents/mbelib -Icomponents/orcsdr_vocoder     -c "$source" -o "$build_dir/$(basename "$source" .c).san.o"
done
"${phase2[@]}" tests/p25p2_voice_tests.cpp "${san_objects[@]}" "$build_dir/orcsdr_vocoder.san.o"   "$build_dir/ambe3600x2450.san.o" "$build_dir/ambe3600x2400.san.o" -lm -o "$build_dir/p25p2_voice_tests"
"$build_dir/p25p2_voice_tests"
