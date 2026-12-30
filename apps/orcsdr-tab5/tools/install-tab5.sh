#!/usr/bin/env bash
# macOS/POSIX equivalent of apps/orcsdr-tab5/tools/install-tab5.ps1.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
app_dir="$(cd "$script_dir/.." && pwd)"
repo_root="$(cd "$script_dir/../../.." && pwd)"
# shellcheck source=../../../tools/orcsdr-env.sh
source "$repo_root/tools/orcsdr-env.sh"

port=""
board="Tab5"
idf_path=""
c6_idf_path=""
without_c6=0
app_only=0
no_build=0
dsp_ab=0
no_dsp_stage_timing=0
dsp_lab=0

usage() {
  cat <<'EOF'
Usage: install-tab5.sh [options]

Options:
  --port <device>                  Serial port (e.g. /dev/cu.wchusbserial110; auto-detected if single)
  --board <Tab5|CoreP4X|WS4B|Guition10|Guition7|CrowPanel9>  Target board (default: Tab5)
  --idf-path <path>                ESP-IDF 6.1 path
  --c6-idf-path <path>             ESP-IDF 5.5.4 path for optional Tab5 embedded C6 image
  --without-c6                     Build without embedded C6 image
  --app-only                       Run idf.py app-flash (preserves NVS, bootloader, partition table)
  --no-build                       Skip building and flash the existing build directory
  --dsp-ab                         Enable Stage-1 DSP A/B harness (test builds only)
  --no-dsp-stage-timing            Compile out per-stage DSP timing
  --dsp-lab                        Enable Stage-2 frontend benchmark lab (test builds only)
  -h, --help                       Show this help
EOF
}

while [ $# -gt 0 ]; do
  case "$1" in
    --port|-p) port="$2"; shift 2 ;;
    --board) board="$2"; shift 2 ;;
    --idf-path) idf_path="$2"; shift 2 ;;
    --c6-idf-path) c6_idf_path="$2"; shift 2 ;;
    --without-c6) without_c6=1; shift ;;
    --app-only) app_only=1; shift ;;
    --no-build) no_build=1; shift ;;
    --dsp-ab) dsp_ab=1; shift ;;
    --no-dsp-stage-timing) no_dsp_stage_timing=1; shift ;;
    --dsp-lab) dsp_lab=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

port="$(orcsdr_resolve_port "$port")"

build_dir="build-native-hosted3"
preview_args=()
case "$board" in
  Tab5)      build_dir="build-native-hosted3" ;;
  CoreP4X)   build_dir="build-corep4x" ;;
  WS4B)      build_dir="build-ws4b" ;;
  Guition10) build_dir="build-guition10" ;;
  Guition7)   build_dir="build-guition7"; preview_args+=(--preview) ;;
  CrowPanel9) build_dir="build-crowpanel9" ;;
  *) echo "ERROR: Invalid --board '$board'." >&2; exit 2 ;;
esac

if [ "$no_build" -eq 0 ]; then
  echo "Building OrcSDR ($board) with native ESP-IDF 6.1..."
  build_args=(--board "$board")
  [ -n "$idf_path" ] && build_args+=(--idf-path "$idf_path")
  [ -n "$c6_idf_path" ] && build_args+=(--c6-idf-path "$c6_idf_path")
  [ "$without_c6" -eq 1 ] && build_args+=(--without-c6)
  [ "$dsp_ab" -eq 1 ] && build_args+=(--dsp-ab)
  [ "$no_dsp_stage_timing" -eq 1 ] && build_args+=(--no-dsp-stage-timing)
  [ "$dsp_lab" -eq 1 ] && build_args+=(--dsp-lab)
  "$script_dir/build-tab5-idf.sh" "${build_args[@]}"
fi

orcsdr_activate_idf "$idf_path" "6.1"
cd "$app_dir"

flash_cmd="flash"
if [ "$app_only" -eq 1 ]; then
  flash_cmd="app-flash"
fi

echo "Flashing OrcSDR ($board, $flash_cmd) to $port. Saved settings and Wi-Fi profiles are preserved."
idf.py ${preview_args[@]+"${preview_args[@]}"} -B "$build_dir" -p "$port" "$flash_cmd"

echo "Install complete. Connect the RTL-SDR to the board's USB Host port and reset the board."
