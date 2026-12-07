#!/usr/bin/env bash
# macOS / Linux counterpart of build-tab5-idf.ps1: configure and build the Tab5 firmware with ESP-IDF 5.5.4.
#   tools/build-tab5-idf.sh [--idf PATH] [--c6-firmware FILE] [--world-map FILE]
# Without --c6-firmware the image is built without the bundled ESP32-C6 slave firmware (the -WithoutC6 build).
set -euo pipefail
idf="${IDF_PATH:-$HOME/esp/esp-idf-v5.5.4}"
c6=""
world_map=""
catalog_url="https://github.com/hardcoreerik/OrcMaps/releases/download/maps-catalog-v1"
while [ $# -gt 0 ]; do
  case "$1" in
    --idf) idf="$2"; shift 2 ;;
    --c6-firmware) c6="$2"; shift 2 ;;
    --world-map) world_map="$2"; shift 2 ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
done
here="$(cd "$(dirname "$0")" && pwd)"
app="$(cd "$here/.." && pwd)"
repo="$(git -C "$app" rev-parse --show-toplevel)"
prefix="$(git -C "$app" rev-parse --show-prefix)"; prefix="${prefix%/}"

# shellcheck disable=SC1091
. "$idf/export.sh" >/dev/null
cd "$app"
build=build-native-hosted3
mkdir -p "$build"
cp sdkconfig.defaults "$build/sdkconfig"
args=(-B "$build" -D "SDKCONFIG=$build/sdkconfig" -D "ORCSDR_WORLD_MAP=$world_map"
      -D "ORCSDR_MAP_CATALOG_BASE_URL=$catalog_url"
      -D "ORCSDR_MAP_CATALOG_PUBLIC_KEY_FILE=$app/main/maps_production_public.pem"
      -D SDKCONFIG_DEFAULTS=sdkconfig.defaults -D ORCSDR_NXDN_BENCH_VOICE=0 -D ORCSDR_DSP_AB=0
      -D ORCSDR_DSP_STAGE_TIMING=1 -D ORCSDR_DSP_LAB=0 -D ORCSDR_C6_FAULT_TEST=0 -D ORCSDR_WIFI_RX_DIAG=0
      -D ORCSDR_MAP_STARTUP_DIAG=0)
[ -n "$c6" ] && args+=(-D "C6_FIRMWARE_BIN=$(cd "$(dirname "$c6")" && pwd)/$(basename "$c6")")
idf.py "${args[@]}" reconfigure

# Local component patches, applied once (already-applied patches are left alone).
apply_patch() {
  local patch="$here/patches/$1"
  if git -C "$repo" apply --check --ignore-space-change --directory="$prefix" -- "$patch" 2>/dev/null; then
    git -C "$repo" apply --ignore-space-change --directory="$prefix" -- "$patch"
  elif ! git -C "$repo" apply --reverse --check --ignore-space-change --directory="$prefix" -- "$patch" 2>/dev/null; then
    echo "patch does not match the installed component: $1" >&2
    exit 1
  fi
}
apply_patch m5gfx-tab5-pageflip.patch
hosted="$(sed -n 's/^version:[[:space:]]*//p' managed_components/espressif__esp_hosted/idf_component.yml | head -1)"
case "$hosted" in
  3.0.6) hosted_patches=(esp-hosted-trampoline-null-delete.patch esp-hosted-detached-task-handle.patch
                         esp-hosted-sdio-unresponsive-failure.patch esp-hosted-sdio-credit-deadline.patch
                         esp-hosted-sdio-aligned-packet-buffers.patch) ;;
  3.1.0) hosted_patches=(esp-hosted-trampoline-null-delete.patch esp-hosted-sdio-unresponsive-failure.patch
                         esp-hosted-3.1.0-sdio-credit-deadline.patch esp-hosted-3.1.0-sdio-aligned-packet-buffers.patch) ;;
  *) echo "no local patch set for ESP-Hosted $hosted" >&2; exit 1 ;;
esac
for p in "${hosted_patches[@]}"; do apply_patch "$p"; done

for line in 'CONFIG_ESP32P4_TAB5_C6_BOARD=y' '# CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN is not set' \
            'CONFIG_ESP_HOSTED_HOST_RESET_GPIO=15' 'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384' 'CONFIG_ESP_TASK_WDT_PANIC=y'; do
  grep -qxF "$line" "$build/sdkconfig" || { echo "generated sdkconfig disagrees with defaults: $line" >&2; exit 1; }
done
idf.py -B "$build" build
