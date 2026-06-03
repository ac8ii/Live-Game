param(
    [string]$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
)

$ErrorActionPreference = "Stop"

$serverDir = Join-Path $RepoRoot "server"
$packageJson = Join-Path $serverDir "package.json"
$nodeModules = Join-Path $serverDir "node_modules"

if (-not (Get-Command node -ErrorAction SilentlyContinue)) {
    Write-Error "Node.js is not available on PATH. Install Node.js before starting LiveGame Cloud local UID resolver."
}

if (-not (Get-Command npm.cmd -ErrorAction SilentlyContinue)) {
    Write-Error "npm.cmd is not available on PATH. Install Node.js/npm before starting LiveGame Cloud local UID resolver."
}

if (-not (Test-Path $packageJson)) {
    Write-Error "Could not find server/package.json at $packageJson."
}

if (-not (Test-Path $nodeModules)) {
    Write-Error "Server dependencies are missing. Run: cd `"$serverDir`"; npm.cmd install"
}

$env:PORT = if ($env:PORT) { $env:PORT } else { "3001" }
$healthUrl = "http://127.0.0.1:$($env:PORT)/v1/account-resolver/health"

Write-Host "Starting LiveGame Cloud local UID resolver..."
Write-Host "Health URL: $healthUrl"
Write-Host "Desktop config:"
Write-Host "`$env:LIVEGAME_UID_RESOLVER_BASE_URL=`"http://127.0.0.1:$($env:PORT)`""
Write-Host "Dev fixture mode: LIVEGAME_UID_DEV_FIXTURE=$($env:LIVEGAME_UID_DEV_FIXTURE)"

Push-Location $serverDir
try {
    & npm.cmd run dev
}
finally {
    Pop-Location
}
