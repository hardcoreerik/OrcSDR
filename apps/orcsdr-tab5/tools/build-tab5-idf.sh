#!/usr/bin/env bash
# macOS/POSIX equivalent of apps/orcsdr-tab5/tools/build-tab5-idf.ps1.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
app_dir="$(cd "$script_dir/.." && pwd)"
repo_root="$(cd "$script_dir/../../.." && pwd)"
# shellcheck source=../../../tools/orcsdr-env.sh
source "$repo_root/tools/orcsdr-env.sh"

board="Tab5"
idf_path=""
c6_idf_path=""
c6_firmware=""
without_c6=0
dsp_ab=0
nxdn_bench_voice=0
no_dsp_stage_timing=0
dsp_lab=0
c6_fault_test=0
wifi_rx_diag=0
map_startup_diag=0
world_map=""
map_catalog_base_url="https://github.com/hardcoreerik/OrcMaps/releases/download/maps-catalog-v1"
map_catalog_public_key_file="$app_dir/main/maps_production_public.pem"

usage() {
  cat <<'EOF'
Usage: build-tab5-idf.sh [options]

Options:
  --board <Tab5|CoreP4X|WS4B|Guition10|Guition7|CrowPanel9>  Target board (default: Tab5)
  --idf-path <path>                ESP-IDF 6.1 path (auto-detected via EIM / IDF_PATH if omitted)
  --c6-idf-path <path>             ESP-IDF 5.5.4 path for building the embedded Tab5 C6 image
  --c6-firmware <path>             Prebuilt C6 firmware binary to embed (Tab5 only)
  --without-c6                     Build without an embedded C6 image
  --dsp-ab                         Enable Stage-1 DSP A/B harness (test builds only)
  --nxdn-bench-voice               Enable NXDN voice benchmark (test builds only)
  --no-dsp-stage-timing            Compile out per-stage DSP timing
  --dsp-lab                        Enable Stage-2 frontend benchmark lab (test builds only)
  --c6-fault-test                  Enable authenticated C6 fault injection (test builds only)
  --wifi-rx-diag                   Enable Wi-Fi receive callback diagnostics
  --map-startup-diag               Log pre-app DMA reservation budget
  --world-map <path>               Optional world map artifact path
  --map-catalog-base-url <url>     Override OrcMaps catalog base URL
  --map-catalog-public-key-file <path>  Override OrcMaps catalog public key PEM
  -h, --help                       Show this help
EOF
}

while [ $# -gt 0 ]; do
  case "$1" in
    --board) board="$2"; shift 2 ;;
    --idf-path) idf_path="$2"; shift 2 ;;
    --c6-idf-path) c6_idf_path="$2"; shift 2 ;;
    --c6-firmware) c6_firmware="$2"; shift 2 ;;
    --without-c6) without_c6=1; shift ;;
    --dsp-ab) dsp_ab=1; shift ;;
    --nxdn-bench-voice) nxdn_bench_voice=1; shift ;;
    --no-dsp-stage-timing) no_dsp_stage_timing=1; shift ;;
    --dsp-lab) dsp_lab=1; shift ;;
    --c6-fault-test) c6_fault_test=1; shift ;;
    --wifi-rx-diag) wifi_rx_diag=1; shift ;;
    --map-startup-diag) map_startup_diag=1; shift ;;
    --world-map) world_map="$2"; shift 2 ;;
    --map-catalog-base-url) map_catalog_base_url="$2"; shift 2 ;;
    --map-catalog-public-key-file) map_catalog_public_key_file="$2"; shift 2 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

case "$board" in
  Tab5|CoreP4X|WS4B|Guition10|Guition7|CrowPanel9) ;;
  *)
    echo "ERROR: Invalid --board '$board'. Expected Tab5, CoreP4X, WS4B, Guition10, Guition7, or CrowPanel9." >&2
    exit 2
    ;;
esac

if [ "$without_c6" -eq 1 ] && [ -n "$c6_firmware" ]; then
  echo "ERROR: Use either --c6-firmware or --without-c6, not both." >&2
  exit 2
fi

if [ "$board" != "Tab5" ]; then
  if [ -n "$c6_firmware" ]; then
    echo "ERROR: $board builds do not embed a C6 image; --c6-firmware is Tab5-only." >&2
    exit 2
  fi
  without_c6=1
fi

resolved_c6_firmware=""
if [ "$without_c6" -eq 0 ] && [ -z "$c6_firmware" ]; then
  resolve_args=()
  if [ -n "$c6_idf_path" ]; then
    resolve_args+=(--idf-path "$c6_idf_path")
  fi
  if ! c6_firmware="$("$script_dir/resolve-hosted-c6.sh" ${resolve_args[@]+"${resolve_args[@]}"})"; then
    echo "HINT: To build without the optional embedded C6 update image (e.g. if ESP-IDF 5.5.4 is not installed on this Mac), re-run with --without-c6." >&2
    exit 1
  fi
fi

if [ -n "$c6_firmware" ]; then
  if [ ! -f "$c6_firmware" ]; then
    echo "ERROR: C6 firmware does not exist: $c6_firmware" >&2
    exit 1
  fi
  resolved_c6_firmware="$(cd "$(dirname "$c6_firmware")" && pwd)/$(basename "$c6_firmware")"
fi

orcsdr_activate_idf "$idf_path" "6.1"

# dependencies.lock pins git components (esp_rtl_sdr, orcmaps) with component_hash
# values computed on Windows with core.autocrlf=true (CRLF). Match that checkout
# mode for this build only so idf-component-manager verifies the pinned hashes.
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=true

cd "$app_dir"

chip="esp32p4"
build_dir="build-native-hosted3"
overlay=""
case "$board" in
  CoreP4X)    build_dir="build-corep4x";    overlay="sdkconfig.defaults.corep4x" ;;
  WS4B)       build_dir="build-ws4b";       overlay="sdkconfig.defaults.ws4b" ;;
  Guition10)  build_dir="build-guition10";  overlay="sdkconfig.defaults.guition10" ;;
  Guition7)   build_dir="build-guition7";   overlay="sdkconfig.defaults.guition7"; chip="esp32s31" ;;
  CrowPanel9) build_dir="build-crowpanel9"; overlay="sdkconfig.defaults.crowpanel9" ;;
esac

if [ -n "$overlay" ]; then
  sdkconfig_defaults="sdkconfig.defaults;$overlay"
else
  sdkconfig_defaults="sdkconfig.defaults"
fi

# Regenerate the per-build Kconfig seed so prior choices cannot silently leak.
mkdir -p "$build_dir"
if [ -n "$overlay" ]; then
  python3 - "$chip" "$build_dir/sdkconfig" sdkconfig.defaults "$overlay" <<'PY'
import sys
chip, out_path = sys.argv[1], sys.argv[2]
keep_target = f'CONFIG_IDF_TARGET="{chip}"'
lines = []
for src in sys.argv[3:]:
    with open(src, encoding="utf-8") as fh:
        for raw in fh:
            line = raw.rstrip("\r\n")
            if not line.startswith("CONFIG_IDF_TARGET=") or line == keep_target:
                lines.append(line)
with open(out_path, "w", encoding="utf-8") as out:
    out.write("\n".join(lines) + "\n")
PY
else
  cp -f sdkconfig.defaults "$build_dir/sdkconfig"
fi

board_lower="$(printf '%s' "$board" | tr '[:upper:]' '[:lower:]')"
dsp_stage_timing=1
if [ "$no_dsp_stage_timing" -eq 1 ]; then dsp_stage_timing=0; fi

preview_args=()
if [ "$board" = "Guition7" ]; then
  preview_args+=(--preview)
fi

configure_args=(
  -B "$build_dir"
  -D "SDKCONFIG=$build_dir/sdkconfig"
  -D "IDF_TARGET=$chip"
  -D "ORCSDR_WORLD_MAP=$world_map"
  -D "ORCSDR_MAP_CATALOG_BASE_URL=$map_catalog_base_url"
  -D "ORCSDR_MAP_CATALOG_PUBLIC_KEY_FILE=$map_catalog_public_key_file"
  -D "SDKCONFIG_DEFAULTS=$sdkconfig_defaults"
  -D "ORCSDR_BOARD=$board_lower"
  -D "ORCSDR_NXDN_BENCH_VOICE=$nxdn_bench_voice"
  -D "ORCSDR_DSP_AB=$dsp_ab"
  -D "ORCSDR_DSP_STAGE_TIMING=$dsp_stage_timing"
  -D "ORCSDR_DSP_LAB=$dsp_lab"
  -D "ORCSDR_C6_FAULT_TEST=$c6_fault_test"
  -D "ORCSDR_WIFI_RX_DIAG=$wifi_rx_diag"
  -D "ORCSDR_MAP_STARTUP_DIAG=$map_startup_diag"
  -D "C6_FIRMWARE_BIN=$resolved_c6_firmware"
)

idf.py ${preview_args[@]+"${preview_args[@]}"} "${configure_args[@]}" reconfigure

# Apply patches after reconfigure so component re-resolution cannot drop them.
"$script_dir/apply-m5gfx-tab5-pageflip.sh"
if [ "$board" != "Guition7" ]; then
  "$script_dir/apply-esp-hosted-trampoline-fix.sh"
fi

case "$board" in
  Guition7)
    required=(
      'CONFIG_IDF_TARGET="esp32s31"'
      'CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=320'
      'CONFIG_SPIRAM_MODE_OCT=y'
      'CONFIG_SPIRAM_SPEED=200'
      'CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y'
      'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384'
      'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y'
      'CONFIG_ESP_TASK_WDT_PANIC=y'
    )
    ;;
  Guition10)
    required=(
      '# CONFIG_ESP32P4_SELECTS_REV_LESS_V3 is not set'
      'CONFIG_ESP32P4_REV_MIN_300=y'
      'CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=400'
      'CONFIG_SPIRAM_SPEED=200'
      'CONFIG_ESP_CONSOLE_UART_DEFAULT=y'
      'CONFIG_ESP_HOSTED_P4_DEV_BOARD_FUNC_BOARD=y'
      '# CONFIG_ESP32P4_TAB5_C6_BOARD is not set'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=18'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=19'
      'CONFIG_ESP_HOSTED_HOST_RESET_GPIO=54'
      'CONFIG_ESP_BROWNOUT_DET=y'
      'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384'
      'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y'
      'CONFIG_ESP_TASK_WDT_PANIC=y'
    )
    ;;
  WS4B)
    required=(
      'CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y'
      'CONFIG_ESP_CONSOLE_UART_DEFAULT=y'
      'CONFIG_ESP_HOSTED_P4_DEV_BOARD_FUNC_BOARD=y'
      '# CONFIG_ESP32P4_TAB5_C6_BOARD is not set'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=18'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=19'
      'CONFIG_ESP_HOSTED_HOST_RESET_GPIO=54'
      'CONFIG_ESP_BROWNOUT_DET=y'
      'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384'
      'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y'
      'CONFIG_ESP_TASK_WDT_PANIC=y'
    )
    ;;
  CoreP4X)
    required=(
      '# CONFIG_ESP32P4_SELECTS_REV_LESS_V3 is not set'
      'CONFIG_ESP32P4_REV_MIN_300=y'
      'CONFIG_ESP32P4_REV_MIN_FULL=300'
      'CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_400=y'
      'CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=400'
      'CONFIG_SPIRAM_SPEED_200M=y'
      'CONFIG_SPIRAM_SPEED=200'
      'CONFIG_ESP_BROWNOUT_DET=y'
      'CONFIG_ESP_HOSTED_P4_DEV_BOARD_NONE=y'
      '# CONFIG_ESP32P4_TAB5_C6_BOARD is not set'
      'CONFIG_ESP_HOSTED_SDIO_SLOT_1=y'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=43'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=44'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D0=45'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D1=46'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D2=47'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D3=48'
      'CONFIG_ESP_HOSTED_HOST_RESET_GPIO=42'
      'CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_LOW=y'
      '# CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN is not set'
      'CONFIG_ESP_HOSTED_HOST_FEAT_PEER_DATA=y'
      'CONFIG_ESP_HOSTED_HOST_CP_RESET_STRATEGY_ONLY_IF_NECESSARY=y'
      'CONFIG_SLAVE_IDF_TARGET_ESP32C6=y'
      'CONFIG_ESP_WIFI_REMOTE_LIBRARY_HOSTED=y'
      'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384'
      'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y'
      'CONFIG_ESP_TASK_WDT_PANIC=y'
    )
    ;;
  CrowPanel9)
    required=(
      'CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y'
      'CONFIG_ESP_CONSOLE_UART_DEFAULT=y'
      'CONFIG_ESP_HOSTED_P4_DEV_BOARD_NONE=y'
      '# CONFIG_ESP32P4_TAB5_C6_BOARD is not set'
      'CONFIG_ESP_HOSTED_SDIO_SLOT_1=y'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=18'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=19'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D0=17'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D1=16'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D2=15'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D3=14'
      'CONFIG_ESP_HOSTED_HOST_RESET_GPIO=32'
      'CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_LOW=y'
      'CONFIG_USB_HOST_HUBS_SUPPORTED=y'
      'CONFIG_ESP_BROWNOUT_DET=y'
      'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384'
      'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y'
      'CONFIG_ESP_TASK_WDT_PANIC=y'
    )
    ;;
  Tab5)
    required=(
      'CONFIG_ESP32P4_TAB5_C6_BOARD=y'
      '# CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN is not set'
      'CONFIG_ESP_HOSTED_HOST_RESET_GPIO=15'
      'CONFIG_ESP_HOSTED_HOST_FEAT_PEER_DATA=y'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=12'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=13'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D0=11'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D1=10'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D2=9'
      'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D3=8'
      'CONFIG_ESP_HOSTED_HOST_CP_RESET_STRATEGY_ONLY_IF_NECESSARY=y'
      'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384'
      'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y'
      'CONFIG_ESP_TASK_WDT_PANIC=y'
    )
    ;;
esac

for line in "${required[@]}"; do
  if ! grep -Fqx -- "$line" "$build_dir/sdkconfig"; then
    echo "ERROR: Generated sdkconfig disagrees with defaults: $line" >&2
    exit 1
  fi
done

idf.py ${preview_args[@]+"${preview_args[@]}"} -B "$build_dir" build
