param(
    [string]$PackageDir = "dist\LiveGame-Windows",
    [Alias("Path")]
    [string]$PackagePath = "",
    [int]$LaunchSeconds = 2
)

$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..")
if (![string]::IsNullOrWhiteSpace($PackagePath)) {
    $PackageDir = $PackagePath
}
$dist = if ([System.IO.Path]::IsPathRooted($PackageDir)) {
    Resolve-Path $PackageDir
} else {
    Resolve-Path (Join-Path $root $PackageDir)
}
$exe = Join-Path $dist "LiveGame.exe"
$platform = Join-Path $dist "platforms\qwindows.dll"
$platformDebug = Join-Path $dist "platforms\qwindowsd.dll"
$qtCore = Join-Path $dist "Qt6Core.dll"
$qtCoreDebug = Join-Path $dist "Qt6Cored.dll"
$report = Join-Path $root "diagnostics\livegame_windows_package_validation_report.md"

$results = New-Object System.Collections.Generic.List[object]
function Add-Result($name, $status, $evidence) {
    $results.Add([ordered]@{ name = $name; status = $status; evidence = $evidence }) | Out-Null
}

if (Test-Path $exe) { Add-Result "exe_exists" "PASS" $exe } else { Add-Result "exe_exists" "FAIL" $exe }
if (Test-Path $platform) {
    Add-Result "qwindows_exists" "PASS" $platform
} elseif (Test-Path $platformDebug) {
    Add-Result "qwindows_exists" "FAIL" "$platformDebug is a debug Qt deploy artifact."
} else {
    Add-Result "qwindows_exists" "FAIL" "$platform or $platformDebug"
}
if (Test-Path $qtCore) {
    Add-Result "qt6core_release_exists" "PASS" $qtCore
} else {
    Add-Result "qt6core_release_exists" "FAIL" $qtCore
}
if (Test-Path $qtCoreDebug) {
    Add-Result "debug_qt_core_absent" "FAIL" "$qtCoreDebug must not be present in release package."
} else {
    Add-Result "debug_qt_core_absent" "PASS" "Qt6Cored.dll absent."
}
if (Test-Path $platformDebug) {
    Add-Result "debug_qwindows_absent" "FAIL" "$platformDebug must not be present in release package."
} else {
    Add-Result "debug_qwindows_absent" "PASS" "qwindowsd.dll absent."
}

$secretHits = Get-ChildItem -LiteralPath $dist -File -Recurse |
    Where-Object { $_.Name -match "(?i)(secret|token|password|local\.ini|\.env)" }
if ($secretHits.Count -eq 0) {
    Add-Result "obvious_secret_filenames" "PASS" "No obvious secret-like filenames found."
} else {
    Add-Result "obvious_secret_filenames" "FAIL" (($secretHits | Select-Object -ExpandProperty FullName) -join "; ")
}
$forbiddenPayload = Get-ChildItem -LiteralPath $dist -Force -Recurse |
    Where-Object { $_.PSIsContainer -and ($_.Name -match "^(diagnostics|scratch)$") }
if ($forbiddenPayload.Count -eq 0) {
    Add-Result "diagnostics_scratch_absent" "PASS" "No diagnostics or scratch folders copied."
} else {
    Add-Result "diagnostics_scratch_absent" "FAIL" (($forbiddenPayload | Select-Object -ExpandProperty FullName) -join "; ")
}

$runId = "package_validate_{0}" -f (Get-Date -Format "yyyyMMdd_HHmmss")
$oldPath = $env:PATH
$env:PATH = ($oldPath -split ";" | Where-Object { $_ -and ($_ -notmatch [regex]::Escape("C:\Qt\6.10.1\msvc2022_64\bin")) }) -join ";"
$env:LIVEGAME_AUDIT_LOGS = "1"
$env:LIVEGAME_AUDIT_RUN_ID = $runId
$env:LIVEGAME_ALLOW_LOCAL_AUTH_BYPASS = "1"
try {
    $p = Start-Process -FilePath $exe -ArgumentList @("--owner-validation-probe", "--audit-run-id=$runId") -WorkingDirectory $dist -PassThru
    if ($p.WaitForExit([Math]::Max(5000, $LaunchSeconds * 1000))) {
        if ($p.ExitCode -eq 0) {
            Add-Result "launch_without_qt_path" "PASS" "Owner-validation probe exited 0 without Qt bin on PATH."
            Add-Result "close_without_force" "PASS" "Package probe exited cleanly without force kill."
        } else {
            Add-Result "launch_without_qt_path" "FAIL" "Owner-validation probe exited with code $($p.ExitCode)."
            Add-Result "close_without_force" "PASS" "Process exited without force kill."
        }
    } else {
        Stop-Process -Id $p.Id -Force
        Add-Result "launch_without_qt_path" "FAIL" "Owner-validation probe did not exit within timeout."
        Add-Result "close_without_force" "FAIL" "Package process required force kill."
    }
} finally {
    $env:PATH = $oldPath
    Remove-Item Env:\LIVEGAME_AUDIT_LOGS -ErrorAction SilentlyContinue
    Remove-Item Env:\LIVEGAME_AUDIT_RUN_ID -ErrorAction SilentlyContinue
    Remove-Item Env:\LIVEGAME_ALLOW_LOCAL_AUTH_BYPASS -ErrorAction SilentlyContinue
}

$logRoot = Join-Path $env:APPDATA "LiveGame\LiveGame\logs\audit\$runId"
$tracePath = Join-Path $dist "owner_validation_probe.trace"
$logText = ""
if (Test-Path (Join-Path $logRoot "livegame.audit.log")) {
    $logText += Get-Content (Join-Path $logRoot "livegame.audit.log") -Raw
}
if (Test-Path $tracePath) {
    $logText += "`n"
    $logText += Get-Content $tracePath -Raw
}
if ($logText -match "AUTH_BYPASS_ENABLED local_test_only=1") {
    Add-Result "old_auth_bypass_marker_absent" "FAIL" "Old auth bypass marker appeared."
} else {
    Add-Result "old_auth_bypass_marker_absent" "PASS" "Old auth bypass marker absent."
}
if ($logText -match "AUTH_BYPASS_RELEASE_BLOCKED") {
    Add-Result "auth_bypass_release_blocked" "PASS" "Release logged AUTH_BYPASS_RELEASE_BLOCKED."
} else {
    Add-Result "auth_bypass_release_blocked" "FAIL" "Release did not log AUTH_BYPASS_RELEASE_BLOCKED while LIVEGAME_ALLOW_LOCAL_AUTH_BYPASS=1 was set."
}

$overall = if (($results | Where-Object { $_.status -eq "FAIL" }).Count -eq 0) { "PASS" } else { "FAIL" }
$lines = @("# LiveGame Windows Package Validation", "", "Verdict: $overall", "", "| Check | Status | Evidence |", "| --- | --- | --- |")
$lines += $results | ForEach-Object { "| $($_.name) | $($_.status) | $($_.evidence -replace '\|','/') |" }
$lines | Set-Content -Encoding UTF8 -LiteralPath $report
Write-Host "PACKAGE_VALIDATION=$overall"
Write-Host "REPORT=$report"
if ($overall -ne "PASS") { exit 1 }
