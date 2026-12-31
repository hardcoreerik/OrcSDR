#!/usr/bin/env bash
# macOS/POSIX equivalent of apps/orcsdr-tab5/tools/run-shortwave-ui-regression.ps1.
# Runs the focused host C++ checks natively (instead of WSL), shared harness self-check,
# optional native ESP-IDF build, and optional on-device UI regression.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$script_dir/../../.." && pwd)"
# shellcheck source=../../../tools/orcsdr-env.sh
source "$repo/tools/orcsdr-env.sh"

self_check=0
do_build=0
do_device=0
reset_device=0
port=""
capture_path=""
idf_path=""
build_dir="build-native-shortwave"
pairing_key_path="$repo/.orclink/ui-doc.key"

usage() {
  cat <<'EOF'
Usage: run-shortwave-ui-regression.sh [options]

Options:
  --self-check                   Validate inputs and exit
  --build                        Also run native ESP-IDF firmware build
  --device                       Also run on-device UI regression via run-tab5-ui-regression.sh
  --reset-device                 Reset device before on-device UI regression
  --port <device>                Serial port (e.g. /dev/cu.wchusbserial110)
  --capture-path <path>          Optional recorded-audio capture for audio_dsp test
  --idf-path <path>              ESP-IDF 6.1 path
  --build-dir <dir>              Build directory for --build (default: build-native-shortwave)
  --pairing-key <path>           Pairing key file (default: .orclink/ui-doc.key)
  -h, --help                     Show this help
EOF
}

while [ $# -gt 0 ]; do
  case "$1" in
    --self-check) self_check=1; shift ;;
    --build) do_build=1; shift ;;
    --device) do_device=1; shift ;;
    --reset-device) reset_device=1; shift ;;
    --port|-p) port="$2"; shift 2 ;;
    --capture-path) capture_path="$2"; shift 2 ;;
    --idf-path) idf_path="$2"; shift 2 ;;
    --build-dir) build_dir="$2"; shift 2 ;;
    --pairing-key) pairing_key_path="$2"; shift 2 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

shared_runner="$script_dir/run-tab5-ui-regression.sh"
required=(
  "$shared_runner"
  "$repo/apps/orcsdr-tab5/tests/shortwave_model_host_test.cpp"
  "$repo/tests/shortwave_dashboard_state_tests.cpp"
  "$repo/tests/shortwave_library_tests.cpp"
  "$repo/tests/shortwave_library_io_tests.cpp"
  "$repo/tests/shortwave_hunt_tests.cpp"
  "$repo/tests/shortwave_audio_dsp_tests.cpp"
  "$repo/tests/shortwave_ssb_tests.cpp"
)
for path in "${required[@]}"; do
  if [ ! -f "$path" ]; then
    echo "ERROR: Required Shortwave regression input is missing: $path" >&2
    exit 1
  fi
done

if [ "$self_check" -eq 1 ]; then
  echo "SHORTWAVE_UI_RUNNER_SELF_CHECK pass=1"
  exit 0
fi

cxx="${CXX:-c++}"
test_dir="$(mktemp -d "${TMPDIR:-/tmp}/orcsdr-shortwave-tests.XXXXXX")"
trap 'rm -rf "$test_dir"' EXIT

run_check() {
  local name="$1"
  shift
  echo "SHORTWAVE_UI_TEST begin=$name"
  "$@"
  echo "SHORTWAVE_UI_TEST pass=$name"
}

if [ -n "$capture_path" ]; then
  capture_path="$(python3 -c 'import os, sys; print(os.path.abspath(sys.argv[1]))' "$capture_path")"
fi

cd "$repo"
inc="-Iapps/orcsdr-tab5/ui"

run_check model bash -c "$cxx -std=c++17 $inc apps/orcsdr-tab5/ui/shortwave_model.cpp apps/orcsdr-tab5/tests/shortwave_model_host_test.cpp -o '$test_dir/model' && '$test_dir/model'"
run_check dashboard_state bash -c "$cxx -std=c++17 $inc apps/orcsdr-tab5/ui/shortwave_dashboard_state.cpp tests/shortwave_dashboard_state_tests.cpp -o '$test_dir/state' && '$test_dir/state'"
run_check library bash -c "$cxx -std=c++17 $inc apps/orcsdr-tab5/ui/shortwave_model.cpp apps/orcsdr-tab5/ui/shortwave_library.cpp tests/shortwave_library_tests.cpp -o '$test_dir/library' && '$test_dir/library'"
run_check library_io bash -c "$cxx -std=c++17 $inc apps/orcsdr-tab5/ui/shortwave_model.cpp apps/orcsdr-tab5/ui/shortwave_library.cpp apps/orcsdr-tab5/ui/shortwave_library_io.cpp tests/shortwave_library_io_tests.cpp -o '$test_dir/library_io' && '$test_dir/library_io'"
run_check hunt bash -c "$cxx -std=c++17 $inc apps/orcsdr-tab5/ui/shortwave_model.cpp apps/orcsdr-tab5/ui/scan_engine.cpp apps/orcsdr-tab5/ui/shortwave_hunt.cpp tests/shortwave_hunt_tests.cpp -o '$test_dir/hunt' && '$test_dir/hunt'"
run_check ssb bash -c "$cxx -std=c++17 $inc -O2 apps/orcsdr-tab5/ui/shortwave_ssb.cpp tests/shortwave_ssb_tests.cpp -o '$test_dir/ssb' && '$test_dir/ssb'"

if [ -n "$capture_path" ] && [ ! -f "$capture_path" ]; then
  echo "ERROR: Shortwave capture does not exist: $capture_path" >&2
  exit 1
fi
echo "SHORTWAVE_UI_TEST begin=audio_dsp"
if [ "$(uname -s)" = "Darwin" ]; then
  # macOS clang supports -fsanitize=thread without Linux's -no-pie / setarch.
  "$cxx" -std=c++17 "$inc" -pthread -fsanitize=thread \
    apps/orcsdr-tab5/ui/shortwave_audio_dsp.cpp tests/shortwave_audio_dsp_tests.cpp \
    -o "$test_dir/dsp"
  if [ -n "$capture_path" ]; then
    "$test_dir/dsp" "$capture_path"
  else
    "$test_dir/dsp"
  fi
else
  "$cxx" -std=c++17 "$inc" -pthread -fsanitize=thread -no-pie \
    apps/orcsdr-tab5/ui/shortwave_audio_dsp.cpp tests/shortwave_audio_dsp_tests.cpp \
    -o "$test_dir/dsp"
  if [ -n "$capture_path" ]; then
    setarch "$(uname -m)" -R "$test_dir/dsp" "$capture_path"
  else
    setarch "$(uname -m)" -R "$test_dir/dsp"
  fi
fi
echo "SHORTWAVE_UI_TEST pass=audio_dsp"

"$shared_runner" --self-check
echo "SHORTWAVE_UI_TEST pass=shared_harness"

if [ "$do_build" -eq 1 ]; then
  orcsdr_activate_idf "$idf_path" "6.1"
  export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=true
  case "$build_dir" in
    /*) abs_build_dir="$build_dir" ;;
    *)  abs_build_dir="$repo/apps/orcsdr-tab5/$build_dir" ;;
  esac
  pushd "$repo/apps/orcsdr-tab5" >/dev/null
  idf.py -B "$abs_build_dir" reconfigure
  "$script_dir/apply-m5gfx-tab5-pageflip.sh"
  "$script_dir/apply-esp-hosted-trampoline-fix.sh"
  idf.py -B "$abs_build_dir" build
  bin="$abs_build_dir/orcsdr_tab5.bin"
  bytes="$(wc -c < "$bin" | tr -d ' ')"
  sha="$(orcsdr_sha256 "$bin")"
  echo "SHORTWAVE_UI_BUILD pass=1 bytes=$bytes sha256=$sha artifact=$bin"
  popd >/dev/null
fi

if [ "$do_device" -eq 1 ]; then
  dev_args=(--run --pairing-key "$pairing_key_path")
  [ -n "$port" ] && dev_args+=(--port "$port")
  [ "$reset_device" -eq 1 ] && dev_args+=(--reset-device)
  "$shared_runner" "${dev_args[@]}"
  echo "SHORTWAVE_UI_DEVICE pass=1 port=${port:-auto}"
fi

echo "SHORTWAVE_UI_REGRESSION pass=1"
