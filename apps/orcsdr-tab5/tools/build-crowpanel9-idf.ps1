# OrcSDR Elecrow CrowPanel Advanced 9.0" (1024x600, ESP32-P4 rev v1.3) build:
# thin wrapper over build-tab5-idf.ps1 -Board CrowPanel9.
param(
  [string]$IdfPath = 'C:\Espressif\v6.1\esp-idf',
  [string]$WorldMap
)
& (Join-Path $PSScriptRoot 'build-tab5-idf.ps1') -Board CrowPanel9 @PSBoundParameters
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
