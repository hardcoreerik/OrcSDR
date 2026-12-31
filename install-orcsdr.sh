#!/usr/bin/env bash
# macOS/POSIX equivalent of install-orcsdr.ps1.
# Installs final P4 without erasing NVS. --update-c6 is a recovery-only bridge route.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tools/orcsdr-env.sh
source "$root/tools/orcsdr-env.sh"

port=""
idf_path=""
c6_idf_path=""
board="Tab5"
check_hosted_only=0
update_c6=0
without_c6=0
dry_run=0
mock_hosted_line=""
hosted_wait_seconds=25
required_hosted="3.0.6"

usage() {
  cat <<'EOF'
Usage: install-orcsdr.sh [options]

Options:
  --port <device>                Serial port (e.g. /dev/cu.wchusbserial110; auto-detected if single)
  --board <Tab5|CoreP4X|WS4B|Guition10|CrowPanel9>  Target ESP32-P4 board (default: Tab5)
  --idf-path <path>              ESP-IDF 6.1 path for building/flashing P4 app
  --c6-idf-path <path>           ESP-IDF 5.5.4 path for C6 / bridge builds
  --without-c6                   Build P4 app without embedded C6 image
  --check-hosted-only            Only check ESP-Hosted host/slave pairing and exit (0=paired, 2=not)
  --update-c6                    Recovery-only: build & flash C6 bridge before final P4 app
  --dry-run                      Print plan without building or flashing
  --mock-hosted-line <line>      Mock RTL_WIFI_HOSTED line (allowed only with --dry-run)
  --hosted-wait-seconds <sec>    Seconds to wait for RTL_WIFI_HOSTED (default: 25)
  -h, --help                     Show this help
EOF
}

while [ $# -gt 0 ]; do
  case "$1" in
    --port|-p) port="$2"; shift 2 ;;
    --board) board="$2"; shift 2 ;;
    --idf-path) idf_path="$2"; shift 2 ;;
    --c6-idf-path) c6_idf_path="$2"; shift 2 ;;
    --without-c6) without_c6=1; shift ;;
    --check-hosted-only) check_hosted_only=1; shift ;;
    --update-c6) update_c6=1; shift ;;
    --dry-run) dry_run=1; shift ;;
    --mock-hosted-line) mock_hosted_line="$2"; shift 2 ;;
    --hosted-wait-seconds) hosted_wait_seconds="$2"; shift 2 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

if [ -n "$mock_hosted_line" ] && [ "$dry_run" -eq 0 ]; then
  echo "ERROR: --mock-hosted-line is allowed only with --dry-run." >&2
  exit 2
fi

build_dir="build-native-hosted3"
case "$board" in
  Tab5)       build_dir="build-native-hosted3" ;;
  CoreP4X)    build_dir="build-corep4x" ;;
  WS4B)       build_dir="build-ws4b" ;;
  Guition10)  build_dir="build-guition10" ;;
  CrowPanel9) build_dir="build-crowpanel9" ;;
  *) echo "ERROR: Unsupported --board '$board' for ESP32-P4 installer." >&2; exit 2 ;;
esac

if [ "$update_c6" -eq 1 ] && [ "$board" != "Tab5" ]; then
  echo "ERROR: --update-c6 flashes the Tab5 ESP32-C6 bridge (Tab5 SDIO/reset pins) and is supported only with --board Tab5." >&2
  exit 2
fi

if [ "$dry_run" -eq 1 ] && [ -z "$port" ]; then
  port="/dev/cu.usbmodem-dryrun"
else
  port="$(orcsdr_resolve_port "$port" "$dry_run")"
fi

py="$(orcsdr_find_python)"

test_hosted_pair() {
  local wait_sec="${1:-$hosted_wait_seconds}"
  local args=(check-hosted --port "$port" --required "$required_hosted" --wait "$wait_sec")
  if [ "$dry_run" -eq 1 ]; then args+=(--dry-run); fi
  if [ -n "$mock_hosted_line" ]; then args+=(--mock-line "$mock_hosted_line"); fi
  "$py" "$root/tools/orcsdr_serial.py" "${args[@]}"
}

flash_app() {
  local app_dir="$1"
  local build_dir="$2"
  local com_port="$3"
  if [ "$dry_run" -eq 1 ]; then
    echo "INSTALL_PLAN app=$app_dir bootloader=0x2000 partition_table=0x8000 offset=0x10000 public_safety_data=0x790000 preserve_nvs=1"
    return 0
  fi
  pushd "$app_dir" >/dev/null
  local name="orcsdr_c6_bridge.bin"
  if [ "$build_dir" != "build-release-bridge" ]; then
    name="orcsdr_tab5.bin"
  fi
  local bootloader="$build_dir/bootloader/bootloader.bin"
  local partition_table="$build_dir/partition_table/partition-table.bin"
  local application="$build_dir/$name"
  local extra=()
  if [ "$name" = "orcsdr_tab5.bin" ]; then
    extra=(0x790000 data/fcc_states.bin)
  fi
  for img in "$bootloader" "$partition_table" "$application"; do
    if [ ! -f "$img" ]; then
      popd >/dev/null
      echo "ERROR: Missing flash image: $img" >&2
      exit 1
    fi
  done
  if [ "${#extra[@]}" -gt 0 ] && [ ! -f "${extra[1]}" ]; then
    popd >/dev/null
    echo "ERROR: Missing flash image: ${extra[1]}" >&2
    exit 1
  fi
  local esptool_py="${IDF_PYTHON_ENV_PATH:+$IDF_PYTHON_ENV_PATH/bin/python}"
  if [ -z "$esptool_py" ] || [ ! -x "$esptool_py" ]; then
    esptool_py="$py"
  fi
  "$esptool_py" -m esptool --chip esp32p4 --port "$com_port" --baud 460800 \
    --before default-reset --after hard-reset write-flash \
    0x2000 "$bootloader" 0x8000 "$partition_table" 0x10000 "$application" ${extra[@]+"${extra[@]}"}
  popd >/dev/null
}

echo "OrcSDR installer (Hosted $required_hosted, board=$board, C6 update=$update_c6, dry_run=$dry_run)"

if [ "$check_hosted_only" -eq 1 ]; then
  if test_hosted_pair; then
    exit 0
  fi
  exit 2
fi

if [ "$dry_run" -eq 0 ]; then
  orcsdr_activate_idf "$idf_path" "6.1"
fi

if [ "$update_c6" -eq 1 ]; then
  stage="${TMPDIR:-/tmp}/OrcSDR-c6-update"
  if [ "$dry_run" -eq 0 ]; then
    c6_args=(--output-dir "$stage")
    [ -n "$c6_idf_path" ] && c6_args+=(--idf-path "$c6_idf_path")
    "$root/tools/release/build-hosted-c6.sh" "${c6_args[@]}"
    bridge_args=(--c6-firmware "$stage/esp_hosted_tab5_c6.bin" --output-dir "$stage")
    [ -n "$c6_idf_path" ] && bridge_args+=(--idf-path "$c6_idf_path")
    "$root/tools/release/build-c6-bridge.sh" "${bridge_args[@]}"
  fi
  flash_app "$root/apps/orcsdr-c6-bridge" "build-release-bridge" "$port"
  # Capture serial immediately after bridge reset so an already-current or fast OTA
  # RTL_WIFI_HOSTED log line is not missed while sleeping.
  bridge_wait="$hosted_wait_seconds"
  if [ "$bridge_wait" -lt 90 ]; then
    bridge_wait=90
  fi
  if ! test_hosted_pair "$bridge_wait"; then
    echo "ERROR: C6 bridge did not establish a matching Hosted link. Stop here; use the documented manual C6 recovery path." >&2
    exit 1
  fi
elif ! test_hosted_pair; then
  echo "Hosted pair is mismatched. Final P4 flash remains safe. Use Firmware & Updates after installing OrcSDR, or re-run with --update-c6 only for recovery."
fi

final_app="$root/apps/orcsdr-tab5"

if [ "$dry_run" -eq 0 ]; then
  build_args=(--board "$board")
  [ -n "$idf_path" ] && build_args+=(--idf-path "$idf_path")
  [ -n "$c6_idf_path" ] && build_args+=(--c6-idf-path "$c6_idf_path")
  [ "$without_c6" -eq 1 ] && build_args+=(--without-c6)
  "$final_app/tools/build-tab5-idf.sh" "${build_args[@]}"
fi

flash_app "$final_app" "$build_dir" "$port"
echo "INSTALL_COMPLETE preserve_nvs=1"
