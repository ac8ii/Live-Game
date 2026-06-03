param(
    [string]$ExePath = "build\Desktop_Qt_6_10_1_MSVC2022_64bit-Debug\LiveGame.exe",
    [int]$SecondsAfterAudio = 80
)

$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..")
$exe = Resolve-Path (Join-Path $root $ExePath)
$runId = "e2e_{0}" -f (Get-Date -Format "yyyyMMdd_HHmmss")
$reportMd = Join-Path $root "diagnostics\livegame_e2e_runtime_validation_report.md"
$reportJson = Join-Path $root "diagnostics\livegame_e2e_runtime_validation.json"

$cases = @(
    "Open the door.",
    "Hold your fire until I return.",
    "The north gate is still open and the patrol is moving through the lower road.",
    "Okay... I will go.",
    "Paimon and Aether reached Mondstadt before sunset.",
    "Peace be upon you and God's mercy and blessings."
)

$providerAvailable = -not [string]::IsNullOrWhiteSpace($env:OPENAI_API_KEY)
$processResult = "UNRUN"
$closeResult = "UNRUN"
$oldPath = $env:PATH
$env:PATH = "C:\Qt\6.10.1\msvc2022_64\bin;$oldPath"
$env:LIVEGAME_AUDIT_LOGS = "1"
$env:LIVEGAME_DIAGNOSTICS = "1"
$env:LIVEGAME_AUDIT_RUN_ID = $runId
$env:LIVEGAME_ALLOW_LOCAL_AUTH_BYPASS = "1"
$env:LIVEGAME_DIAG_AUTO_START = "1"
try {
    $p = Start-Process -FilePath $exe -WorkingDirectory (Split-Path $exe) -PassThru
    Start-Sleep -Seconds 9

    Add-Type -AssemblyName System.Speech
    $speaker = New-Object System.Speech.Synthesis.SpeechSynthesizer
    $speaker.Volume = 100
    $speaker.Rate = -1
    foreach ($case in $cases) {
        $speaker.Speak($case)
        Start-Sleep -Milliseconds 900
    }

    Start-Sleep -Seconds $SecondsAfterAudio
    $processResult = if ($p.HasExited) { "EXITED_EARLY_$($p.ExitCode)" } else { "RUNNING" }
    if (-not $p.HasExited) {
        $null = $p.CloseMainWindow()
        if ($p.WaitForExit(5000)) {
            $closeResult = "PASS"
        } else {
            Stop-Process -Id $p.Id -Force
            $closeResult = "FAIL_FORCE_KILLED"
        }
    }
} catch {
    $processResult = "ERROR: $($_.Exception.Message)"
} finally {
    $env:PATH = $oldPath
    Remove-Item Env:\LIVEGAME_AUDIT_LOGS -ErrorAction SilentlyContinue
    Remove-Item Env:\LIVEGAME_DIAGNOSTICS -ErrorAction SilentlyContinue
    Remove-Item Env:\LIVEGAME_AUDIT_RUN_ID -ErrorAction SilentlyContinue
    Remove-Item Env:\LIVEGAME_ALLOW_LOCAL_AUTH_BYPASS -ErrorAction SilentlyContinue
    Remove-Item Env:\LIVEGAME_DIAG_AUTO_START -ErrorAction SilentlyContinue
}

$logDir = Join-Path $env:APPDATA "LiveGame\LiveGame\logs\audit\$runId"
$auditLog = Join-Path $logDir "livegame.audit.log"
$logText = if (Test-Path $auditLog) { Get-Content $auditLog -Raw } else { "" }

$markers = [ordered]@{
    audio_detected = ($logText -match "AUDIO_FLOW|AudioLevelObserved|RUNTIME_CHAIN_AUDIO_DETECTED")
    segment_emitted = ($logText -match "ROLLING_STT_WINDOW_CREATED|audio_segment_ready|RUNTIME_CHAIN_SEGMENT_EMITTED")
    stt_enqueue = ($logText -match "STT_ENQUEUE|stt_request_enqueued")
    stt_start = ($logText -match "STT_START")
    stt_success = ($logText -match "STT_DONE .*success=1 .*text_chars=[1-9]")
    translation_requested = ($logText -match "BASE_TRANSLATION_STARTED|TRANSLATION_QUEUE|RUNTIME_CHAIN_TRANSLATION_REQUESTED")
    translation_done = ($logText -match "BASE_TRANSLATION_DONE|RUNTIME_CHAIN_TRANSLATION_DONE")
    display_approved = ($logText -match "DISPLAY_CANDIDATE_APPROVED_BY_CONTROLLER|RUNTIME_CHAIN_DISPLAY_APPROVED")
    overlay_show = ($logText -match "OVERLAY_SHOW|OVERLAY_ENQUEUE|RUNTIME_CHAIN_OVERLAY_SHOW")
    stop_complete = ($logText -match "APP_STOP_COMPLETE")
    shutdown_complete = ($logText -match "APP_SHUTDOWN_COMPLETE")
    old_auth_bypass_absent = -not ($logText -match "AUTH_BYPASS_ENABLED local_test_only=1")
}

$fullChain = $markers.audio_detected -and $markers.segment_emitted -and $markers.stt_enqueue -and $markers.stt_start -and $markers.stt_success -and $markers.translation_done -and $markers.display_approved -and $markers.overlay_show
$verdict = if ($fullChain -and $closeResult -eq "PASS") { "PASS" } elseif (-not $providerAvailable) { "PARTIAL_PROVIDER_UNAVAILABLE" } else { "PARTIAL" }

$json = [ordered]@{
    verdict = $verdict
    run_id = $runId
    provider_available = $providerAvailable
    process_result = $processResult
    close_result = $closeResult
    log_dir = $logDir
    cases = $cases
    markers = $markers
}
$json | ConvertTo-Json -Depth 5 | Set-Content -Encoding UTF8 -LiteralPath $reportJson

$lines = @(
    "# LiveGame E2E Runtime Validation",
    "",
    "Verdict: $verdict",
    "",
    "- Run id: ``$runId``",
    "- Provider available by env check: $providerAvailable",
    "- Process result: $processResult",
    "- Close result: $closeResult",
    "- Log dir: ``$logDir``",
    "",
    "## Cases",
    ""
)
$lines += $cases | ForEach-Object { "- $_" }
$lines += @("", "## Marker Chain", "", "| Marker | Present |", "| --- | --- |")
$lines += $markers.GetEnumerator() | ForEach-Object { "| $($_.Key) | $($_.Value) |" }
$lines | Set-Content -Encoding UTF8 -LiteralPath $reportMd

Write-Host "E2E_VALIDATION=$verdict"
Write-Host "REPORT=$reportMd"
if ($verdict -ne "PASS") { exit 1 }
