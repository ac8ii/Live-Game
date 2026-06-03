param(
    [string]$Preset = "msvc-qt-debug",
    [string]$BuildPreset = "",
    [string]$BuildDir = "",
    [string]$Configuration = "",
    [string]$Output = "dist\LiveGame-Windows",
    [string]$QtBin = "C:\Qt\6.10.1\msvc2022_64\bin",
    [switch]$IncludeDiagnostics
)

$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..")
if ([string]::IsNullOrWhiteSpace($BuildPreset)) {
    $BuildPreset = $Preset
}
if ([string]::IsNullOrWhiteSpace($Configuration)) {
    $Configuration = if ($Preset -match "(?i)release") { "Release" } else { "Debug" }
}
if ([string]::IsNullOrWhiteSpace($BuildDir)) {
    $BuildDir = if ($Configuration -match "(?i)release") {
        "build\Desktop_Qt_6_10_1_MSVC2022_64bit-Release"
    } else {
        "build\Desktop_Qt_6_10_1_MSVC2022_64bit-Debug"
    }
}
$dist = if ([System.IO.Path]::IsPathRooted($Output)) { $Output } else { Join-Path $root $Output }
$exe = Join-Path $root "$BuildDir\LiveGame.exe"
$windeployqt = Join-Path $QtBin "windeployqt.exe"

Set-Location $root
cmake --preset $Preset
cmake --build --preset $BuildPreset --target LiveGame --verbose

if (!(Test-Path $exe)) {
    throw "LiveGame.exe was not built at $exe"
}
if (!(Test-Path $windeployqt)) {
    throw "windeployqt.exe was not found at $windeployqt"
}

if (Test-Path $dist) {
    Remove-Item -Recurse -Force -LiteralPath $dist
}
New-Item -ItemType Directory -Force -Path $dist | Out-Null
Copy-Item -LiteralPath $exe -Destination (Join-Path $dist "LiveGame.exe") -Force

& $windeployqt --no-translations --no-system-d3d-compiler --no-compiler-runtime --dir $dist (Join-Path $dist "LiveGame.exe")
if ($LASTEXITCODE -ne 0) {
    throw "windeployqt failed with exit code $LASTEXITCODE"
}

$safeConfig = Join-Path $root "config"
if (Test-Path $safeConfig) {
    $targetConfig = Join-Path $dist "config"
    New-Item -ItemType Directory -Force -Path $targetConfig | Out-Null
    Get-ChildItem -LiteralPath $safeConfig -File -Recurse |
        Where-Object {
            $_.Name -notmatch "(?i)(secret|token|password|local\.ini|\.env|credential)"
        } |
        ForEach-Object {
            $relative = $_.FullName.Substring($safeConfig.Length).TrimStart("\")
            $dest = Join-Path $targetConfig $relative
            New-Item -ItemType Directory -Force -Path (Split-Path $dest) | Out-Null
            Copy-Item -LiteralPath $_.FullName -Destination $dest -Force
        }
}

if ($IncludeDiagnostics) {
    $diagTarget = Join-Path $dist "diagnostics"
    New-Item -ItemType Directory -Force -Path $diagTarget | Out-Null
    Copy-Item -LiteralPath (Join-Path $root "diagnostics") -Destination $diagTarget -Recurse -Force
}

$files = Get-ChildItem -LiteralPath $dist -File -Recurse | ForEach-Object {
    [ordered]@{
        path = $_.FullName.Substring($dist.Length).TrimStart("\") -replace "\\", "/"
        bytes = $_.Length
        sha256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $_.FullName).Hash.ToLowerInvariant()
    }
}

$manifest = [ordered]@{
    package = (Split-Path $dist -Leaf)
    preset = $Preset
    build_preset = $BuildPreset
    configuration = $Configuration
    generated_at = (Get-Date).ToString("o")
    exe = "LiveGame.exe"
    qt_deploy_tool = $windeployqt
    includes_diagnostics = [bool]$IncludeDiagnostics
    exclusions = @("secrets", "local.ini", "debug logs", "build caches", "scratch", "diagnostics unless requested")
    files = $files
}

$manifestJson = Join-Path $dist "package_manifest.json"
$manifestMd = Join-Path $dist "package_manifest.md"
$manifest | ConvertTo-Json -Depth 6 | Set-Content -Encoding UTF8 -LiteralPath $manifestJson

$md = @(
    "# LiveGame Windows Package Manifest",
    "",
    "Generated: $($manifest.generated_at)",
    "",
    "- Preset: ``$Preset``",
    "- Build preset: ``$BuildPreset``",
    "- Executable: ``LiveGame.exe``",
    "- Qt deploy tool: ``$windeployqt``",
    "- Diagnostics included: $IncludeDiagnostics",
    "",
    "## Required Runtime Checks",
    "",
    "- ``platforms/qwindows.dll`` must exist.",
    "- The package must launch without ``C:\Qt\6.10.1\msvc2022_64\bin`` on PATH.",
    "- Secrets, local config, build caches, scratch, and logs are excluded by default.",
    "",
    "## Files",
    ""
)
$md += $files | ForEach-Object { "- ``$($_.path)`` ($($_.bytes) bytes)" }
$md | Set-Content -Encoding UTF8 -LiteralPath $manifestMd

Write-Host "PACKAGED $dist"
