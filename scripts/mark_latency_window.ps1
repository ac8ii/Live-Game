param(
    [Parameter(Mandatory = $true)]
    [string]$RunId,

    [Parameter(Mandatory = $true)]
    [ValidateSet("youtube", "game", "youtube_return")]
    [string]$Source,

    [Parameter(Mandatory = $true)]
    [ValidateSet("start", "end")]
    [string]$Phase
)

$ErrorActionPreference = "Stop"

$auditDir = Join-Path -Path $env:APPDATA -ChildPath ("LiveGame\LiveGame\logs\audit\{0}" -f $RunId)
$markerPath = Join-Path -Path $auditDir -ChildPath "latency_markers.in"
if (-not (Test-Path -LiteralPath $auditDir)) {
    New-Item -ItemType Directory -Path $auditDir -Force | Out-Null
}

$command = [ordered]@{
    source = $Source
    phase = $Phase
    command_wall_time_utc = (Get-Date).ToUniversalTime().ToString("o")
}

($command | ConvertTo-Json -Compress) | Add-Content -LiteralPath $markerPath -Encoding UTF8
Write-Host ("MARKED run_id={0} source={1} phase={2} marker_file={3}" -f $RunId, $Source, $Phase, $markerPath)
