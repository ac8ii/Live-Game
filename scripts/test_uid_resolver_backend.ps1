param(
    [string]$BaseUrl = "http://127.0.0.1:3001"
)

$ErrorActionPreference = "Stop"

function Invoke-JsonPost {
    param(
        [string]$Uri,
        [hashtable]$Body
    )

    $json = $Body | ConvertTo-Json -Compress
    Invoke-RestMethod -Method Post -Uri $Uri -ContentType "application/json" -Body $json
}

$healthUrl = "$BaseUrl/v1/account-resolver/health"
$resolveUrl = "$BaseUrl/v1/account-resolver/resolve"

Write-Host "Testing UID resolver health: $healthUrl"
$health = Invoke-RestMethod -Method Get -Uri $healthUrl
if (-not $health.ok -or $health.service -ne "livegame-uid-resolver") {
    throw "Health endpoint did not return the expected LiveGame UID resolver payload."
}
Write-Host "PASS health"

Write-Host "Testing unsupported resolve response"
$unsupported = Invoke-JsonPost -Uri $resolveUrl -Body @{ gameId = "wuthering_waves"; uid = "600750492" }
if ($env:LIVEGAME_UID_DEV_FIXTURE -eq "1") {
    if ($unsupported.account.coverage -ne "DevFixture") {
        throw "Dev fixture mode is enabled, but resolve did not return coverage=DevFixture."
    }
    if ($unsupported.warnings.Count -lt 1) {
        throw "Dev fixture response is missing the required warning."
    }
    Write-Host "PASS dev fixture resolve"
}
else {
    if ($unsupported.visibilityState -ne "UnsupportedGame") {
        throw "Expected UnsupportedGame when dev fixture is disabled. Actual: $($unsupported.visibilityState)"
    }
    if ($unsupported.account.characters.Count -ne 0) {
        throw "UnsupportedGame response must not include characters."
    }
    Write-Host "PASS unsupported resolve"
}
