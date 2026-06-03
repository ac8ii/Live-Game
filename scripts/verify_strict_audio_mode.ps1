param(
    [string]$LogPath
)

$ErrorActionPreference = "Stop"

function Get-LatestLog {
    $candidates = @()
    foreach ($root in @("diagnostics", "build", ".")) {
        if (Test-Path -LiteralPath $root) {
            $candidates += Get-ChildItem -LiteralPath $root -Recurse -File -Include *.log -ErrorAction SilentlyContinue |
                Where-Object { $_.Length -gt 0 } |
                Sort-Object LastWriteTime -Descending
        }
    }
    return $candidates | Select-Object -First 1
}

if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $latest = Get-LatestLog
    if ($null -eq $latest) {
        Write-Output "strict_audio_mode: no log file found"
        exit 2
    }
    $LogPath = $latest.FullName
}

if (-not (Test-Path -LiteralPath $LogPath)) {
    Write-Output "strict_audio_mode: log not found: $LogPath"
    exit 2
}

$content = Get-Content -LiteralPath $LogPath -Raw

$selectedMode = if ($content -match "selected_mode=game_mode") {
    "game_mode"
} elseif ($content -match "selected_mode=general_mode") {
    "general_mode"
} elseif ($content -match "\[AUDIO_MODE\] process_loopback") {
    "game_mode"
} elseif ($content -match "\[AUDIO_MODE\] general_desktop") {
    "general_mode"
} else {
    "unknown"
}

$activeBackend = if ($content -match "backend=game_process_loopback") {
    "game_process_loopback"
} elseif ($content -match "backend=general_desktop_loopback") {
    "general_desktop_loopback"
} elseif ($content -match "primary_selected_source=game_process_loopback") {
    "game_process_loopback"
} elseif ($content -match "primary_selected_source=general_desktop_loopback") {
    "general_desktop_loopback"
} else {
    "unknown"
}

$fallbackOccurred = $content -match "GAME_AUDIO_FALLBACK_TO_SYSTEM|game_system_fallback|loopback_fallback|game_bound_failed_fallback|using internal system fallback"
$targetResolved = $content -match "GAME_AUDIO_TARGET_PID pid=[1-9][0-9]*|GAME_AUDIO_CAPTURE_STARTED pid=[1-9][0-9]*"
$sttReceivedAudio = $content -match "TEXT_BOUNDARY stage=stt_request|STT_REQUEST|segmentReady|SpeechSegmenter"

Write-Output "strict_audio_mode_log=$LogPath"
Write-Output "selected_mode=$selectedMode"
Write-Output "active_backend=$activeBackend"
Write-Output ("game_mode_system_loopback_fallback_occurred=" + ($(if ($fallbackOccurred) { "yes" } else { "no" })))
Write-Output ("process_loopback_target_pid_resolved=" + ($(if ($targetResolved) { "yes" } else { "no" })))
Write-Output ("audio_reached_stt=" + ($(if ($sttReceivedAudio) { "yes" } else { "no" })))

if ($selectedMode -eq "game_mode" -and $fallbackOccurred) {
    exit 1
}

exit 0
