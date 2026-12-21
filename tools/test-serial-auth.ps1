$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
& wsl.exe --cd $repoRoot bash ./tools/test-serial-auth.sh
if ($LASTEXITCODE -ne 0) { throw "Serial AUTH challenge host tests failed with exit code $LASTEXITCODE." }
Write-Host 'Serial AUTH challenge host tests passed (optimized + ASan/UBSan).'