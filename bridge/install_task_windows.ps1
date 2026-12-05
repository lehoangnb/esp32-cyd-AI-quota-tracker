<#
.SYNOPSIS
  Registers a Windows Scheduled Task that starts the AIQ usage bridge (aiq-bridge.exe) at logon
  of the current user. No admin rights needed.

  The exe is looked up at  bridge\aiq-bridge.exe  or  bridge\rust\target\release\aiq-bridge.exe
  (or pass -Exe PATH).

  Note: the exe also has a "Run at login" tray menu toggle (HKCU\...\Run), which is simpler.
  Use only one of the two, or the second start just exits (single instance).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File .\install_task_windows.ps1
  powershell -ExecutionPolicy Bypass -File .\install_task_windows.ps1 -Device http://192.168.1.50 -ApiKey mysecret
  powershell -ExecutionPolicy Bypass -File .\install_task_windows.ps1 -Exe D:\tools\aiq-bridge.exe -Interval 180
  powershell -ExecutionPolicy Bypass -File .\install_task_windows.ps1 -Uninstall

.NOTES
  -ApiKey is stored in the user environment variable AIQ_API_KEY (not in the task command line,
  which any local user can read in Task Scheduler). The bridge reads it.
  Settings: %APPDATA%\aiq-bridge\config.toml, log: %APPDATA%\aiq-bridge\bridge.log
#>
[CmdletBinding()]
param(
  [string]$Device = "",
  [string]$ApiKey = "",
  [int]$Interval = 0,
  [string]$Exe = "",
  [string]$TaskName = "AIQ Usage Bridge",
  [switch]$Uninstall
)
$ErrorActionPreference = "Stop"

if ($Uninstall) {
  Unregister-ScheduledTask -TaskName $TaskName -Confirm:$false -ErrorAction SilentlyContinue
  Write-Host "Removed task '$TaskName' (if it existed)."
  return
}

if (-not $Exe) {
  foreach ($cand in @((Join-Path $PSScriptRoot "aiq-bridge.exe"),
                      (Join-Path $PSScriptRoot "rust\target\release\aiq-bridge.exe"))) {
    if (Test-Path $cand) { $Exe = $cand; break }
  }
}
if (-not $Exe) {
  throw "aiq-bridge.exe not found. Build it (cd bridge\rust; cargo build --release) or pass -Exe PATH."
}
if (-not (Test-Path $Exe)) { throw "Not found: $Exe" }
$Exe = (Resolve-Path $Exe).Path
$workDir = Split-Path $Exe
$logFile = Join-Path $env:APPDATA "aiq-bridge\bridge.log"

if ($ApiKey) {
  [Environment]::SetEnvironmentVariable("AIQ_API_KEY", $ApiKey, "User")
  Write-Host "Saved API key to user env var AIQ_API_KEY."
}

$argList = @()
if ($Device) { $argList += @("--device", $Device) }
if ($Interval -gt 0) { $argList += @("--interval", $Interval) }
$arguments = $argList -join " "

if ($arguments) {
  $action = New-ScheduledTaskAction -Execute $Exe -Argument $arguments -WorkingDirectory $workDir
} else {
  $action = New-ScheduledTaskAction -Execute $Exe -WorkingDirectory $workDir
}
$trigger = New-ScheduledTaskTrigger -AtLogOn -User "$env:USERDOMAIN\$env:USERNAME"
$trigger.Delay = "PT30S"   # give Wi-Fi a moment after logon
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
  -StartWhenAvailable -ExecutionTimeLimit ([TimeSpan]::Zero) `
  -RestartCount 999 -RestartInterval (New-TimeSpan -Minutes 1) -MultipleInstances IgnoreNew
$principal = New-ScheduledTaskPrincipal -UserId "$env:USERDOMAIN\$env:USERNAME" -LogonType Interactive -RunLevel Limited

Register-ScheduledTask -TaskName $TaskName -Action $action -Trigger $trigger -Settings $settings `
  -Principal $principal -Description "Pushes Claude Code / Codex usage limits to the AIQ ESP32 dashboard." -Force | Out-Null

Write-Host "Registered task '$TaskName':"
Write-Host "  $Exe $arguments"
Write-Host "Start now:  Start-ScheduledTask -TaskName '$TaskName'"
Write-Host "Log file:   $logFile"
Write-Host "Remove:     .\install_task_windows.ps1 -Uninstall"
