# OrcSDR CoreP4X build: thin wrapper over build-tab5-idf.ps1 -Board CoreP4X.
# All logic (sdkconfig seed, patches, required-symbol validation) lives there.
param(
  [string]$IdfPath = 'C:\Espressif\v6.1\esp-idf',
  [switch]$DspAb,
  [switch]$NxdnBenchVoice,
  [switch]$NoDspStageTiming,
  [switch]$DspLab,
  [switch]$WifiRxDiag,
  [switch]$MapStartupDiag,
  [string]$WorldMap,
  [string]$MapCatalogBaseUrl = 'https://github.com/hardcoreerik/OrcMaps/releases/download/maps-catalog-v1',
  [string]$MapCatalogPublicKeyFile = (Join-Path $PSScriptRoot '..\main\maps_production_public.pem')
)
& (Join-Path $PSScriptRoot 'build-tab5-idf.ps1') -Board CoreP4X @PSBoundParameters
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
