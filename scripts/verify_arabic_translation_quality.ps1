param(
    [string]$LogPath = "",
    [string]$TracePath = "diagnostics/gpt55_translation_quality_trace.csv"
)

$events = @()
$rawLines = @()

if ($TracePath -and (Test-Path -LiteralPath $TracePath)) {
    $events = Import-Csv -LiteralPath $TracePath
    $rawLines = Get-Content -LiteralPath $TracePath
} elseif ($LogPath -and (Test-Path -LiteralPath $LogPath)) {
    $rawLines = Get-Content -LiteralPath $LogPath
    $events = $rawLines | ForEach-Object {
        $line = $_
        if ($line -match '\[TRANSLATION_VISIBLE_(CREATE|UPDATE)\]') {
            $action = if ($line -match '\[TRANSLATION_VISIBLE_CREATE\]') { "create_visible" } else { "update_visible" }
            [pscustomobject]@{
                subtitleUnitId = if ($line -match 'subtitle_unit_id=([^\s]+)') { $Matches[1] } else { "" }
                sequenceId = if ($line -match 'sequence_id=([^\s]+)') { $Matches[1] } else { "" }
                resultType = if ($line -match 'result_type=([^\s]+)') { $Matches[1] } else { "" }
                visibleAction = $action
                warningOnly = "false"
                decision = "displayed"
                reason = ""
            }
        } elseif ($line -match '\[ARABIC_QUALITY_WARNING\]') {
            [pscustomobject]@{
                subtitleUnitId = if ($line -match 'subtitleUnitId=([^\s]+)') { $Matches[1] } else { "" }
                sequenceId = if ($line -match 'sequenceId=([^\s]+)') { $Matches[1] } else { "" }
                resultType = if ($line -match 'resultType=([^\s]+)') { $Matches[1] } else { "" }
                visibleAction = "displayed_with_warning"
                warningOnly = "true"
                decision = "displayed"
                reason = if ($line -match 'warningFlags=([^\s]+)') { $Matches[1] } else { "" }
            }
        }
    }
}

$blockedPatterns = @(
    'reject_bad_arabic',
    'suppress_quality',
    'suppress_artifact_risk',
    '\[TRANSLATION_VISIBLE_SUPPRESS\].*quality',
    '\[TRANSLATION_VISIBLE_SUPPRESS\].*artifact',
    '\[TRANSLATION_VISIBLE_REJECT\].*(comber|goodz|tapcon|literal|quality|artifact)'
)

$violations = @()
foreach ($pattern in $blockedPatterns) {
    $matches = $rawLines | Where-Object { $_ -match $pattern }
    if ($matches.Count -gt 0) {
        $violations += [pscustomobject]@{ pattern = $pattern; count = $matches.Count }
    }
}

$createsByUnit = $events |
    Where-Object { $_.visibleAction -eq "create_visible" -or $_.visible_action -eq "create_visible" } |
    Group-Object subtitleUnitId,subtitle_unit_id |
    Where-Object { $_.Name -and $_.Count -gt 1 }

$warnings = $events | Where-Object {
    $_.visibleAction -eq "displayed_with_warning" -or
    $_.visible_action -eq "displayed_with_warning" -or
    $_.warningOnly -eq "true" -or
    $_.warningOnly -eq "TRUE"
}

Write-Output ("events={0}" -f @($events).Count)
Write-Output ("duplicate_visible_creates={0}" -f @($createsByUnit).Count)
Write-Output ("quality_warnings_displayed={0}" -f @($warnings).Count)
Write-Output ("blocking_quality_violations={0}" -f @($violations).Count)

if ($violations.Count -gt 0) {
    $violations | ForEach-Object {
        Write-Output ("violation pattern={0} count={1}" -f $_.pattern, $_.count)
    }
    exit 1
}

exit 0
