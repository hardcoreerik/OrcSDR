#requires -Version 5.1
<#
.SYNOPSIS
Starts the OrcSDR web console when you log in to Windows (no admin needed), or removes that.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File .\install-autostart.ps1
powershell -ExecutionPolicy Bypass -File .\install-autostart.ps1 -Remove
#>
param([switch]$Remove, [switch]$NoStart)
$ErrorActionPreference = 'Stop'
$TaskName = 'OrcSDR Web Console'
$Root = $PSScriptRoot
$Node = Join-Path $Root 'runtime\node.exe'
$Server = Join-Path $Root 'app\server.mjs'
$Settings = Join-Path $Root 'settings.env'

if ($Remove) {
  if (Get-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue) {
    Stop-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue
    Unregister-ScheduledTask -TaskName $TaskName -Confirm:$false
    Write-Host "Removed: the console no longer starts at login."
  } else {
    Write-Host "Nothing to remove."
  }
  return
}
foreach ($f in $Node, $Server) { if (-not (Test-Path -LiteralPath $f)) { throw "Missing $f. Run this from the unzipped OrcSDR web folder." } }

$taskArgs = "--env-file-if-exists=`"$Settings`" `"$Server`""
$action = New-ScheduledTaskAction -Execute $Node -Argument $taskArgs -WorkingDirectory $Root
$trigger = New-ScheduledTaskTrigger -AtLogOn -User "$env:USERDOMAIN\$env:USERNAME"
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
  -ExecutionTimeLimit ([TimeSpan]::Zero) -RestartCount 3 -RestartInterval (New-TimeSpan -Minutes 1)
$principal = New-ScheduledTaskPrincipal -UserId "$env:USERDOMAIN\$env:USERNAME" -LogonType Interactive -RunLevel Limited
# Hidden: the task runs without a console window.
$settings.Hidden = $true
Register-ScheduledTask -TaskName $TaskName -Action $action -Trigger $trigger -Settings $settings -Principal $principal -Force | Out-Null
Write-Host "Done: the console starts when you log in."
if (-not $NoStart) {
  Start-ScheduledTask -TaskName $TaskName
  Write-Host "Started. Open http://127.0.0.1:3000/ (or the PORT in settings.env)."
}
Write-Host "To stop starting at login: install-autostart.ps1 -Remove"
