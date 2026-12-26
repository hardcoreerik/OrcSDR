# OrcSDR Guition JC8012P4A1 10.1" (1280x800) build: thin wrapper over build-tab5-idf.ps1 -Board Guition10.
param(
  [string]$IdfPath = 'C:\Espressif\v6.1\esp-idf',
  [string]$WorldMap
)
& (Join-Path $PSScriptRoot 'build-tab5-idf.ps1') -Board Guition10 @PSBoundParameters
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
