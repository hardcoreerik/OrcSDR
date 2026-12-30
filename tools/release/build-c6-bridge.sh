#!/usr/bin/env bash
# macOS/POSIX equivalent of tools/release/build-c6-bridge.ps1.
# Builds the temporary P4 bridge around a reproducibly built C6 image.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$script_dir/../.." && pwd)"
# shellcheck source=../../tools/orcsdr-env.sh
source "$repo/tools/orcsdr-env.sh"

c6_firmware=""
output_dir=""
idf_path=""

usage() {
  cat <<'EOF'
Usage: build-c6-bridge.sh --c6-firmware <bin> --output-dir <dir> [--idf-path <esp-idf-5.5.4>]
EOF
}

while [ $# -gt 0 ]; do
  case "$1" in
    --c6-firmware) c6_firmware="$2"; shift 2 ;;
    --output-dir|-o) output_dir="$2"; shift 2 ;;
    --idf-path) idf_path="$2"; shift 2 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

if [ -z "$c6_firmware" ] || [ -z "$output_dir" ]; then
  echo "ERROR: --c6-firmware and --output-dir are required." >&2
  usage >&2
  exit 2
fi
if [ ! -f "$c6_firmware" ]; then
  echo "ERROR: Missing C6 firmware: $c6_firmware" >&2
  exit 1
fi

c6_firmware="$(cd "$(dirname "$c6_firmware")" && pwd)/$(basename "$c6_firmware")"
mkdir -p "$output_dir"
output_dir="$(cd "$output_dir" && pwd)"

orcsdr_activate_idf "$idf_path" "5.5"

app="$repo/apps/orcsdr-c6-bridge"
build="build-release-bridge"

pushd "$app" >/dev/null
trap 'popd >/dev/null' EXIT
mkdir -p "$build"
cp -f sdkconfig.defaults "$build/sdkconfig"
idf.py -B "$build" -D "SDKCONFIG=$build/sdkconfig" -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults' -D "C6_FIRMWARE_BIN=$c6_firmware" reconfigure
idf.py -B "$build" build
idf.py -B "$build" merge-bin --format raw --output "$output_dir/OrcSDR-Hosted-Bridge.bin"
cp -f "$build/orcsdr_c6_bridge.bin" "$output_dir/orcsdr_c6_bridge.bin"
cp -f "$build/bootloader/bootloader.bin" "$output_dir/bootloader_0x2000.bin"
cp -f "$build/partition_table/partition-table.bin" "$output_dir/partition-table_0x8000.bin"

echo "C6_BRIDGE_BUILD_OK output=$output_dir"
