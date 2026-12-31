param(
  [ValidateSet('Tab5','CoreP4X','WS4B','Guition10','Guition7','CrowPanel9')]
  [string]$Board = 'Tab5',
  [string]$IdfPath = 'C:\Espressif\v6.1\esp-idf',
  # The embedded C6 slave image stays on its pinned IDF (see
  # tools/release/hosted-c6-release.json); only the host firmware moved.
  [string]$C6IdfPath = 'C:\Espressif\frameworks\esp-idf-v5.5.4',
  # Defaults to the pinned ESP-Hosted image (built once and cached) so
  # developer builds embed the same C6 update image as releases.
  [string]$C6Firmware,
  # Build without an embedded C6 image; Firmware & Updates then reports
  # the update image as not included.
  [switch]$WithoutC6,
  # Test build with the Stage-1 DSP A/B harness (RTL_DSP AB ...). Never ship.
  [switch]$DspAb,
  [switch]$NxdnBenchVoice,
  # Compile out per-stage DSP timing (profiler observer-effect runs).
  [switch]$NoDspStageTiming,
  # Test build with the Stage-2 frontend benchmark lab (RTL_DSP LAB ...). Never ship.
  [switch]$DspLab,
  # Enables authenticated C6-only power fault injection. Never ship.
  [switch]$C6FaultTest,
  # Logs receive-interface callbacks for the Settings Wi-Fi crash investigation.
  [switch]$WifiRxDiag,
  # Logs the pre-app DMA reservation budget. Test builds only; never ship.
  [switch]$MapStartupDiag,
  # Host artifact only. Inclusion in flash_args does not flash a device.
  [string]$WorldMap,
  [string]$MapCatalogBaseUrl = 'https://github.com/hardcoreerik/OrcMaps/releases/download/maps-catalog-v1',
  [string]$MapCatalogPublicKeyFile = (Join-Path $PSScriptRoot '..\main\maps_production_public.pem')
)

$ErrorActionPreference = 'Stop'
$env:PYTHONUTF8 = '1'
$env:PYTHONIOENCODING = 'utf-8'
$env:IDF_PYTHON_ENV_PATH = 'C:\Espressif\python_env\idf6.1_py3.14_env'
$env:PATH = "$env:IDF_PYTHON_ENV_PATH\Scripts;$env:PATH"
$resolvedC6Firmware = $null
$isCoreP4X = $Board -eq 'CoreP4X'
$isWs4b = $Board -eq 'WS4B'   # Waveshare ESP32-P4-WIFI6-Touch-LCD-4B (720x720)
$isGuition10 = $Board -eq 'Guition10'   # Guition JC8012P4A1 10.1" (1280x800)
$isGuition7 = $Board -eq 'Guition7'   # Guition JC1060F570C 7" (1024x600), an ESP32-S31
$isCrowPanel9 = $Board -eq 'CrowPanel9'   # Elecrow CrowPanel Advanced 9.0" (1024x600, ESP32-P4 rev v1.3)
$chip = if ($isGuition7) { 'esp32s31' } else { 'esp32p4' }
if ($WithoutC6 -and $C6Firmware) { throw 'Use either -C6Firmware or -WithoutC6, not both.' }
# CoreP4X: the Stamp-AddOn C6 ships its own slave firmware and there is no
# pinned update image for it yet, so C6 embedding is forced off (the existing
# -WithoutC6 path: ORCSDR_HAS_EMBEDDED_C6_FIRMWARE=0, no embed, no linker.lf).
if ($isCoreP4X -and $C6Firmware) { throw 'CoreP4X builds do not embed a C6 image; -C6Firmware is Tab5-only.' }
if ($isCoreP4X) { $WithoutC6 = $true }
# WS4B: its C6 has its own wiring and firmware; the Tab5 C6 image must never be written to it.
if ($isWs4b -and $C6Firmware) { throw 'WS4B builds do not embed a C6 image; -C6Firmware is Tab5-only.' }
if ($isWs4b) { $WithoutC6 = $true }
if ($isGuition10 -and $C6Firmware) { throw 'Guition10 builds do not embed a C6 image; -C6Firmware is Tab5-only.' }
if ($isGuition10) { $WithoutC6 = $true }
if ($isGuition7 -and $C6Firmware) { throw 'Guition7 has no C6; -C6Firmware is Tab5-only.' }
if ($isGuition7) { $WithoutC6 = $true }
if ($isCrowPanel9 -and $C6Firmware) { throw 'CrowPanel9 builds do not embed a C6 image; -C6Firmware is Tab5-only.' }
if ($isCrowPanel9) { $WithoutC6 = $true }
if (-not $WithoutC6 -and -not $C6Firmware) {
  $C6Firmware = & (Join-Path $PSScriptRoot 'resolve-hosted-c6.ps1') -IdfPath $C6IdfPath
}
if ($C6Firmware) {
  if (-not (Test-Path -LiteralPath $C6Firmware -PathType Leaf)) {
    throw "C6 firmware does not exist: $C6Firmware"
  }
  $resolvedC6Firmware = (Resolve-Path -LiteralPath $C6Firmware).Path
}
. (Join-Path $IdfPath 'export.ps1')
Set-Location (Join-Path $PSScriptRoot '..')
$buildDir = if ($isCoreP4X) { 'build-corep4x' } elseif ($isWs4b) { 'build-ws4b' } elseif ($isGuition10) { 'build-guition10' } elseif ($isGuition7) { 'build-guition7' } elseif ($isCrowPanel9) { 'build-crowpanel9' } else { 'build-native-hosted3' }
$overlay = if ($isCoreP4X) { 'sdkconfig.defaults.corep4x' } elseif ($isWs4b) { 'sdkconfig.defaults.ws4b' } elseif ($isGuition10) { 'sdkconfig.defaults.guition10' } elseif ($isGuition7) { 'sdkconfig.defaults.guition7' } elseif ($isCrowPanel9) { 'sdkconfig.defaults.crowpanel9' } else { $null }
$sdkconfigDefaults = if ($overlay) { "sdkconfig.defaults;$overlay" } else { 'sdkconfig.defaults' }

# sdkconfig.defaults is the source; regenerate the per-build Kconfig cache so
# a prior transport choice cannot silently survive a configuration change.
# CoreP4X seed trap: kconfgen loads --defaults first and the seeded sdkconfig
# LAST, so the seed must be defaults+overlay concatenated (overlay last) or
# Tab5 rev/hosted/brownout values silently win over the overlay.
New-Item -ItemType Directory -Path $buildDir -Force | Out-Null
if ($overlay) {
  Get-Content -LiteralPath 'sdkconfig.defaults', $overlay |
    Where-Object { $_ -notlike 'CONFIG_IDF_TARGET=*' -or $_ -eq "CONFIG_IDF_TARGET=`"$chip`"" } |
    Set-Content -LiteralPath (Join-Path $buildDir 'sdkconfig')
} else {
  Copy-Item -LiteralPath 'sdkconfig.defaults' -Destination (Join-Path $buildDir 'sdkconfig') -Force
}
$configureArgs = @('-B', $buildDir, '-D', "SDKCONFIG=$buildDir/sdkconfig",
                   '-D', "IDF_TARGET=$chip",
                   '-D', "ORCSDR_WORLD_MAP=$WorldMap",
                   '-D', "ORCSDR_MAP_CATALOG_BASE_URL=$MapCatalogBaseUrl",
                   '-D', "ORCSDR_MAP_CATALOG_PUBLIC_KEY_FILE=$MapCatalogPublicKeyFile",
                   '-D', "SDKCONFIG_DEFAULTS=$sdkconfigDefaults",
                   '-D', "ORCSDR_BOARD=$($Board.ToLowerInvariant())",
                   '-D', "ORCSDR_NXDN_BENCH_VOICE=$(if ($NxdnBenchVoice) { 1 } else { 0 })",
                   '-D', "ORCSDR_DSP_AB=$(if ($DspAb) { 1 } else { 0 })",
                   '-D', "ORCSDR_DSP_STAGE_TIMING=$(if ($NoDspStageTiming) { 0 } else { 1 })",
                   '-D', "ORCSDR_DSP_LAB=$(if ($DspLab) { 1 } else { 0 })",
                   '-D', "ORCSDR_C6_FAULT_TEST=$(if ($C6FaultTest) { 1 } else { 0 })",
                   '-D', "ORCSDR_WIFI_RX_DIAG=$(if ($WifiRxDiag) { 1 } else { 0 })",
                   '-D', "ORCSDR_MAP_STARTUP_DIAG=$(if ($MapStartupDiag) { 1 } else { 0 })")
if ($resolvedC6Firmware) {
  $configureArgs += @('-D', "C6_FIRMWARE_BIN=$resolvedC6Firmware")
} else {
  # Always pass it (empty = no embed) so a cached Tab5 C6 path cannot leak in.
  $configureArgs += @('-D', 'C6_FIRMWARE_BIN=')
}
# The ESP32-S31 is still a preview chip in ESP-IDF 6.1.
$preview = @(if ($isGuition7) { '--preview' })
idf.py @preview @configureArgs reconfigure
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# The component-manager step above fetches (or re-resolves) managed_components/,
# which can overwrite an already-patched M5GFX checkout. Apply the patch after
# reconfigure, not before, so a fresh checkout/worktree has something to patch
# and a stale patch can't be silently dropped by re-resolution.
& (Join-Path $PSScriptRoot 'apply-m5gfx-tab5-pageflip.ps1')
if (-not $isGuition7) { & (Join-Path $PSScriptRoot 'apply-esp-hosted-trampoline-fix.ps1') }

$required = if ($isGuition7) { @(
  'CONFIG_IDF_TARGET="esp32s31"',
  'CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=320',
  'CONFIG_SPIRAM_MODE_OCT=y',
  'CONFIG_SPIRAM_SPEED=200',
  'CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y',
  'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384',
  'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y',
  'CONFIG_ESP_TASK_WDT_PANIC=y'
) } elseif ($isGuition10) { @(
  '# CONFIG_ESP32P4_SELECTS_REV_LESS_V3 is not set',
  'CONFIG_ESP32P4_REV_MIN_300=y',
  'CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=400',
  'CONFIG_SPIRAM_SPEED=200',
  'CONFIG_ESP_CONSOLE_UART_DEFAULT=y',
  'CONFIG_ESP_HOSTED_P4_DEV_BOARD_FUNC_BOARD=y',
  '# CONFIG_ESP32P4_TAB5_C6_BOARD is not set',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=18',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=19',
  'CONFIG_ESP_HOSTED_HOST_RESET_GPIO=54',
  'CONFIG_ESP_BROWNOUT_DET=y',
  'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384',
  'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y',
  'CONFIG_ESP_TASK_WDT_PANIC=y'
) } elseif ($isWs4b) { @(
  'CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y',
  'CONFIG_ESP_CONSOLE_UART_DEFAULT=y',
  'CONFIG_ESP_HOSTED_P4_DEV_BOARD_FUNC_BOARD=y',
  '# CONFIG_ESP32P4_TAB5_C6_BOARD is not set',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=18',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=19',
  'CONFIG_ESP_HOSTED_HOST_RESET_GPIO=54',
  'CONFIG_ESP_BROWNOUT_DET=y',
  'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384',
  'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y',
  'CONFIG_ESP_TASK_WDT_PANIC=y'
) } elseif ($isCoreP4X) { @(
  '# CONFIG_ESP32P4_SELECTS_REV_LESS_V3 is not set',
  'CONFIG_ESP32P4_REV_MIN_300=y',
  'CONFIG_ESP32P4_REV_MIN_FULL=300',
  'CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_400=y',
  'CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=400',
  'CONFIG_SPIRAM_SPEED_200M=y',
  'CONFIG_SPIRAM_SPEED=200',
  'CONFIG_ESP_BROWNOUT_DET=y',
  'CONFIG_ESP_HOSTED_P4_DEV_BOARD_NONE=y',
  '# CONFIG_ESP32P4_TAB5_C6_BOARD is not set',
  'CONFIG_ESP_HOSTED_SDIO_SLOT_1=y',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=43',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=44',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D0=45',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D1=46',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D2=47',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D3=48',
  'CONFIG_ESP_HOSTED_HOST_RESET_GPIO=42',
  'CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_LOW=y',
  '# CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN is not set',
  'CONFIG_ESP_HOSTED_HOST_FEAT_PEER_DATA=y',
  'CONFIG_ESP_HOSTED_HOST_CP_RESET_STRATEGY_ONLY_IF_NECESSARY=y',
  'CONFIG_SLAVE_IDF_TARGET_ESP32C6=y',
  'CONFIG_ESP_WIFI_REMOTE_LIBRARY_HOSTED=y',
  'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384',
  'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y',
  'CONFIG_ESP_TASK_WDT_PANIC=y'
) } elseif ($isCrowPanel9) { @(
  'CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y',
  'CONFIG_ESP_CONSOLE_UART_DEFAULT=y',
  'CONFIG_ESP_HOSTED_P4_DEV_BOARD_NONE=y',
  '# CONFIG_ESP32P4_TAB5_C6_BOARD is not set',
  'CONFIG_ESP_HOSTED_SDIO_SLOT_1=y',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=18',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=19',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D0=17',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D1=16',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D2=15',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D3=14',
  'CONFIG_ESP_HOSTED_HOST_RESET_GPIO=32',
  'CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_LOW=y',
  'CONFIG_USB_HOST_HUBS_SUPPORTED=y',
  'CONFIG_ESP_BROWNOUT_DET=y',
  'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384',
  'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y',
  'CONFIG_ESP_TASK_WDT_PANIC=y'
) } else { @(
  'CONFIG_ESP32P4_TAB5_C6_BOARD=y',
  '# CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN is not set',
  'CONFIG_ESP_HOSTED_HOST_RESET_GPIO=15',
  'CONFIG_ESP_HOSTED_HOST_FEAT_PEER_DATA=y',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=12',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=13',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D0=11',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D1=10',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D2=9',
  'CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D3=8',
  'CONFIG_ESP_HOSTED_HOST_CP_RESET_STRATEGY_ONLY_IF_NECESSARY=y',
  'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384',
  'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y',
  'CONFIG_ESP_TASK_WDT_PANIC=y'
) }
$config = Get-Content -LiteralPath (Join-Path $buildDir 'sdkconfig')
foreach ($line in $required) {
  if ($config -notcontains $line) { throw "Generated sdkconfig disagrees with defaults: $line" }
}

idf.py @preview -B $buildDir build
if ($LASTEXITCODE -ne 0) { throw "ESP-IDF build failed with exit code $LASTEXITCODE." }

# The CMake ALL target verifies OrcMaps' linked miniz symbols before success.
