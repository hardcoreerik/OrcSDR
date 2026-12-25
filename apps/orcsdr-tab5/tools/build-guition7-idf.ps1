# OrcSDR Guition JC1060F570C 7" (1024x600, ESP32-S31) build: thin wrapper over build-tab5-idf.ps1 -Board Guition7.
param(
  [string]$IdfPath = 'C:\Espressif\v6.1\esp-idf',
  [string]$WorldMap
)
& (Join-Path $PSScriptRoot 'build-tab5-idf.ps1') -Board Guition7 @PSBoundParameters
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
