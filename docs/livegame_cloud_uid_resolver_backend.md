# LiveGame Cloud UID Resolver Backend

The Build Character / `ابنِ الشخصية` desktop flow resolves UID account data through LiveGame Cloud. The desktop client must not scrape websites, call third-party game UID APIs directly, read game memory, run OCR, import screenshots, or fabricate account data.

## Local Backend

The local backend uses the existing Express server in:

```text
server/
```

Start it:

```powershell
cd C:\Users\Rooom\RAYN1
scripts\start_livegame_cloud_uid_resolver.ps1
```

Health endpoint:

```text
GET http://127.0.0.1:3001/v1/account-resolver/health
```

Expected health response:

```json
{
  "ok": true,
  "service": "livegame-uid-resolver",
  "mode": "local",
  "version": "0.1.0"
}
```

## Desktop Configuration

Set the desktop backend URL:

```powershell
$env:LIVEGAME_UID_RESOLVER_BASE_URL="http://127.0.0.1:3001"
```

The desktop resolver posts to:

```text
POST /v1/account-resolver/resolve
POST /v1/account-resolver/evaluate-character
```

## Resolve Endpoint

Request:

```json
{
  "gameId": "wuthering_waves",
  "uid": "600750492"
}
```

Default response when no approved provider adapter exists:

```json
{
  "success": false,
  "code": "UNSUPPORTED_GAME",
  "visibilityState": "UnsupportedGame",
  "account": {
    "accountId": "",
    "gameId": "wuthering_waves",
    "uid": "600750492",
    "displayName": "",
    "accountLevel": null,
    "region": "",
    "coverage": "Unknown",
    "characters": []
  },
  "warnings": [],
  "confidence": 0,
  "ttlSeconds": 0
}
```

## Evaluate Endpoint

Request:

```json
{
  "gameId": "wuthering_waves",
  "uid": "600750492",
  "accountId": "...",
  "characterId": "..."
}
```

If no resolved account data or provider adapter exists, the backend returns a non-success response with a clear reason. It must not fabricate final build evaluations.

## Visibility States

Supported states:

```text
Public
Partial
Private
NotFound
UnsupportedGame
RateLimited
ResolverUnavailable
Error
```

## Dev Fixture Mode

Dev fixture mode is disabled by default:

```text
LIVEGAME_UID_DEV_FIXTURE=0
```

Enable only for local testing:

```powershell
$env:LIVEGAME_UID_DEV_FIXTURE="1"
scripts\start_livegame_cloud_uid_resolver.ps1
```

When enabled, resolve responses include:

```json
{
  "coverage": "DevFixture",
  "warnings": ["بيانات تطوير داخلية وليست حسابًا حقيقيًا"]
}
```

This is not a real account provider and must not be presented as real account data.

## Test Script

With the backend running:

```powershell
scripts\test_uid_resolver_backend.ps1
```

## Next Step

Implement approved server-side game adapters behind `AccountResolverAdapter`. Real adapters must live in LiveGame Cloud and must not move scraping, unofficial API calls, OpenAI calls, OCR, screenshot import, or game memory access into the desktop client.
