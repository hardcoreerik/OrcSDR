# OrcSDR Waveshare ESP32-P4-WIFI6-Touch-LCD-4B (720x720) build: thin wrapper over build-tab5-idf.ps1 -Board WS4B.
param(
  [string]$IdfPath = 'C:\Espressif\v6.1\esp-idf',
  [string]$WorldMap
)
& (Join-Path $PSScriptRoot 'build-tab5-idf.ps1') -Board WS4B @PSBoundParameters
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
