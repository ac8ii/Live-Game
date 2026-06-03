param(
    [string]$LogPath
)

$ErrorActionPreference = "Stop"

function Get-LatestLiveGameLog {
    $roots = @(
        (Join-Path $env:APPDATA "LiveGame\LiveGame\logs"),
        "diagnostics",
        "build",
        "."
    )
    $candidates = @()
    foreach ($root in $roots) {
        if (Test-Path -LiteralPath $root) {
            $candidates += Get-ChildItem -LiteralPath $root -Recurse -File -Include *.log,*.jsonl -ErrorAction SilentlyContinue |
                Where-Object { $_.Length -gt 0 -and ($_.Name -match "livegame|continuous_speech|audit|pipeline") } |
                Sort-Object LastWriteTime -Descending
        }
    }
    return $candidates | Select-Object -First 1
}

function New-Bucket([string]$Name) {
    [ordered]@{
        scenario = $Name
        packet_count = 0
        raw_rms_max = 0.0
        raw_peak_max = 0.0
        raw_dbfs_max = -120.0
        applied_gain_db_max = 0.0
        normalized_rms_max = 0.0
        normalized_peak_max = 0.0
        vad_started = 0
        speech_segments = 0
        stt_requests = 0
        stt_non_empty_results = 0
        translation_requests = 0
        overlay_pushes = 0
        clipping_events = 0
        false_trigger_markers = 0
    }
}

function Get-Number($Text, $Name, $Fallback) {
    $numberPattern = "(-?(?:[0-9]+(?:\.[0-9]+)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)"
    if ($Text -match ("{0}={1}" -f [regex]::Escape($Name), $numberPattern)) {
        return [double]$Matches[1]
    }
    if ($Text -match ('"{0}"\s*:\s*{1}' -f [regex]::Escape($Name), $numberPattern)) {
        return [double]$Matches[1]
    }
    return $Fallback
}

if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $latest = Get-LatestLiveGameLog
    if ($null -eq $latest) {
        Write-Output "low_volume_audio: no LiveGame log found"
        exit 2
    }
    $LogPath = $latest.FullName
}

if (-not (Test-Path -LiteralPath $LogPath)) {
    Write-Output "low_volume_audio: log not found: $LogPath"
    exit 2
}

$buckets = @{}
$currentScenario = "unmarked"
$buckets[$currentScenario] = New-Bucket $currentScenario

foreach ($line in Get-Content -LiteralPath $LogPath) {
    if ([string]::IsNullOrWhiteSpace($line)) {
        continue
    }

    if ($line -match '"event"\s*:\s*"latency_marker"' -and $line -match '"scenario"\s*:\s*"([^"]+)"') {
        $currentScenario = $Matches[1]
        if (-not $buckets.ContainsKey($currentScenario)) {
            $buckets[$currentScenario] = New-Bucket $currentScenario
        }
    } elseif ($line -match 'LATENCY_MARKER' -and $line -match 'scenario=([A-Za-z0-9_.-]+)') {
        $currentScenario = $Matches[1]
        if (-not $buckets.ContainsKey($currentScenario)) {
            $buckets[$currentScenario] = New-Bucket $currentScenario
        }
    }

    $bucket = $buckets[$currentScenario]

    if ($line -match "LOW_VOLUME_AUDIO_FRONTEND|low_volume_audio_frontend") {
        $bucket.packet_count += [int](Get-Number $line "packet_count" 1)
        $bucket.raw_rms_max = [Math]::Max($bucket.raw_rms_max, (Get-Number $line "raw_rms" 0.0))
        $bucket.raw_peak_max = [Math]::Max($bucket.raw_peak_max, (Get-Number $line "raw_peak" 0.0))
        $bucket.raw_dbfs_max = [Math]::Max($bucket.raw_dbfs_max, (Get-Number $line "raw_dbfs" -120.0))
        $bucket.applied_gain_db_max = [Math]::Max($bucket.applied_gain_db_max, (Get-Number $line "applied_gain_db" 0.0))
        $bucket.normalized_rms_max = [Math]::Max($bucket.normalized_rms_max, (Get-Number $line "normalized_rms" 0.0))
        $bucket.normalized_peak_max = [Math]::Max($bucket.normalized_peak_max, (Get-Number $line "normalized_peak" 0.0))
        $bucket.clipping_events += [int](Get-Number $line "clipping_events" 0)
    }
    if ($line -match "vad_speech_start|\[SEGMENT_EVENT\] event_type=start") { $bucket.vad_started++ }
    if ($line -match "segment_committed|\[ROLLING_STT_WINDOW_CREATED\]|\[SEGMENT\] final_emit|\[SEGMENT\] interim_emit") { $bucket.speech_segments++ }
    if ($line -match "STT_REQUEST|STT_ENQUEUE_DISPATCH|`"event`"\s*:\s*`"stt_enqueue`"") { $bucket.stt_requests++ }
    if ($line -match "STT_RESULT|TRANSCRIPTION_READY|source_text_committed|TEXT_BOUNDARY stage=stt_result") { $bucket.stt_non_empty_results++ }
    if ($line -match "\[TRANSLATION_REQUEST\]|TRANSLATION_ENQUEUE_DISPATCH|`"event`"\s*:\s*`"translation_enqueue`"") { $bucket.translation_requests++ }
    if ($line -match "\[OVERLAY_PUSH\]|OVERLAY_ENQUEUE|`"event`"\s*:\s*`"overlay_enqueue`"") { $bucket.overlay_pushes++ }
    if ($line -match "false_trigger|noise_rejected|overlay_suppressed_noisy_source") { $bucket.false_trigger_markers++ }
}

Write-Output "low_volume_audio_log=$LogPath"
foreach ($name in ($buckets.Keys | Sort-Object)) {
    $b = $buckets[$name]
    Write-Output ("scenario={0} packet_count={1} raw_rms_max={2:N6} raw_peak_max={3:N6} raw_dbfs_max={4:N2} applied_gain_db_max={5:N2} normalized_rms_max={6:N6} normalized_peak_max={7:N6} vad_started={8} speech_segments={9} stt_requests={10} stt_non_empty_results={11} translation_requests={12} overlay_pushes={13} clipping_events={14} false_trigger_markers={15}" -f `
        $b.scenario,
        $b.packet_count,
        $b.raw_rms_max,
        $b.raw_peak_max,
        $b.raw_dbfs_max,
        $b.applied_gain_db_max,
        $b.normalized_rms_max,
        $b.normalized_peak_max,
        $b.vad_started,
        $b.speech_segments,
        $b.stt_requests,
        $b.stt_non_empty_results,
        $b.translation_requests,
        $b.overlay_pushes,
        $b.clipping_events,
        $b.false_trigger_markers)
}
