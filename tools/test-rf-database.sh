#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
app="$root/apps/orcsdr-tab5"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

echo "Running FCC firmware DB privacy & schema tests..."
python3 "$root/tests/test_firmware_db_privacy.py"

# The built-in list converted to the SD pack block format: the SD pack tests compare the two.
python3 "$root/tools/fcc_database/sd_pack_format.py" "$app/main/orcsdr_us_fcc.ordb.z" "$tmp/orcsdr_us_fcc.orpk"
# The same list in 4 KB blocks: a different file of the same name, for the replaced-pack test.
python3 "$root/tools/fcc_database/sd_pack_format.py" --block-bytes 4096 "$app/main/orcsdr_us_fcc.ordb.z" "$tmp/orcsdr_us_fcc_4k.orpk"

common_inc=(
  "-I$app/core"
  "-I$app/ui"
  "-I$app/storage"
)

echo "Building and running rf_database_tests (-O2)..."
g++ -std=c++17 -O2 -Wall -Wextra -Werror \
  "${common_inc[@]}" \
  "$root/tests/rf_database_tests.cpp" \
  "$app/core/rf_database.cpp" \
  "$app/core/rf_sd_pack.cpp" \
  "$app/ui/p25_config.cpp" \
  -pthread -o "$tmp/rf_database_tests"
"$tmp/rf_database_tests" "$app/main/orcsdr_us_fcc.ordb.z"

echo "Building and running rf_database_tests (ASan/UBSan)..."
g++ -std=c++17 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
  "${common_inc[@]}" \
  "$root/tests/rf_database_tests.cpp" \
  "$app/core/rf_database.cpp" \
  "$app/core/rf_sd_pack.cpp" \
  "$app/ui/p25_config.cpp" \
  -pthread -o "$tmp/rf_database_tests_san"
"$tmp/rf_database_tests_san" "$app/main/orcsdr_us_fcc.ordb.z"

for flags in "-O2" "-g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer"; do
  echo "Building and running freq_match_tests ($flags)..."
  # shellcheck disable=SC2086
  g++ -std=c++17 $flags -Wall -Wextra -Werror     "${common_inc[@]}"     "$root/tests/freq_match_tests.cpp"     "$app/core/freq_match.cpp"     "$app/core/picked_names.cpp"     "$app/core/fcc_state_db.cpp"     "$app/core/rf_database.cpp"     "$app/core/rf_sd_pack.cpp"     "$app/ui/p25_config.cpp"     -pthread -o "$tmp/freq_match_tests"
  "$tmp/freq_match_tests" "$app/main/orcsdr_us_fcc.ordb.z" "$app/data/fcc_states.bin" "$tmp/orcsdr_us_fcc.orpk" "$tmp/orcsdr_us_fcc_4k.orpk"
done

echo "Building and running wizard_autopop_tests (-O2)..."
g++ -std=c++17 -O2 -Wall -Wextra -Werror \
  "${common_inc[@]}" \
  "$root/tests/wizard_autopop_tests.cpp" \
  "$app/core/rf_autopop.cpp" \
  "$app/core/rf_database.cpp" \
  "$app/core/rf_sd_pack.cpp" \
  "$app/ui/p25_config.cpp" \
  -pthread -o "$tmp/wizard_autopop_tests"
"$tmp/wizard_autopop_tests" "$app/main/orcsdr_us_fcc.ordb.z"

echo "Building and running wizard_autopop_tests (ASan/UBSan)..."
g++ -std=c++17 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
  "${common_inc[@]}" \
  "$root/tests/wizard_autopop_tests.cpp" \
  "$app/core/rf_autopop.cpp" \
  "$app/core/rf_database.cpp" \
  "$app/core/rf_sd_pack.cpp" \
  "$app/ui/p25_config.cpp" \
  -pthread -o "$tmp/wizard_autopop_tests_san"
"$tmp/wizard_autopop_tests_san" "$app/main/orcsdr_us_fcc.ordb.z"

if g++ -m32 -std=c++17 -O2 -Wall -Wextra -Werror \
  "${common_inc[@]}" \
  "$root/tests/rf_database_tests.cpp" \
  "$app/core/rf_database.cpp" \
  "$app/core/rf_sd_pack.cpp" \
  "$app/ui/p25_config.cpp" \
  -pthread -o "$tmp/rf_database_tests_m32" 2>/dev/null; then
  echo "Running rf_database_tests (32-bit -m32)..."
  "$tmp/rf_database_tests_m32" "$app/main/orcsdr_us_fcc.ordb.z"
else
  if [ "${RF_DB_REQUIRE_M32:-0}" = "1" ]; then
    echo "ERROR: -m32 build required (RF_DB_REQUIRE_M32=1) but g++-multilib is unavailable." >&2
    exit 1
  fi
  echo "SKIP: -m32 build skipped (g++-multilib not installed locally)."
fi
