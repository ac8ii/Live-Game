param(
    [string]$RunId = ("latency_parity_manual_{0}" -f (Get-Date -Format yyyyMMdd_HHmmss)),
    [string]$ExePath = ".\build\Desktop_Qt_6_10_1_MSVC2022_64bit-Debug\LiveGame.exe"
)

$ErrorActionPreference = "Stop"

$resolvedExe = Resolve-Path -LiteralPath $ExePath
$env:LIVEGAME_CONTINUOUS_SPEECH_DIAG = "1"
$env:LIVEGAME_AUDIT_LOGS = "1"
$env:LIVEGAME_LATENCY_MARKERS = "1"
$env:LIVEGAME_AUDIT_RUN_ID = $RunId

Write-Host ("RUN_ID={0}" -f $RunId)
Write-Host ("AUDIT_DIR={0}" -f (Join-Path -Path $env:APPDATA -ChildPath ("LiveGame\LiveGame\logs\audit\{0}" -f $RunId)))
Start-Process -FilePath $resolvedExe -WorkingDirectory (Split-Path -Parent $resolvedExe) -WindowStyle Normal

Write-Host ""
Write-Host "Marker commands:"
Write-Host (".\scripts\mark_latency_window.ps1 -RunId {0} -Source youtube -Phase start" -f $RunId)
Write-Host (".\scripts\mark_latency_window.ps1 -RunId {0} -Source youtube -Phase end" -f $RunId)
Write-Host (".\scripts\mark_latency_window.ps1 -RunId {0} -Source game -Phase start" -f $RunId)
Write-Host (".\scripts\mark_latency_window.ps1 -RunId {0} -Source game -Phase end" -f $RunId)
Write-Host (".\scripts\mark_latency_window.ps1 -RunId {0} -Source youtube_return -Phase start" -f $RunId)
Write-Host (".\scripts\mark_latency_window.ps1 -RunId {0} -Source youtube_return -Phase end" -f $RunId)
