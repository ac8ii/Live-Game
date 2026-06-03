# UID Resolver Backend Activation

LiveGame desktop resolves UID account data through LiveGame Cloud or the local development backend. The desktop client must not scrape websites, call third-party game APIs directly, read game memory, run OCR, or call OpenAI for this flow.

## Local Backend

The existing backend lives in `server/` and runs on:

```text
http://127.0.0.1:3001
```

Start it:

```powershell
cd server
npm install
npm run dev
```

The UID endpoints are:

```text
POST /v1/account-resolver/resolve
POST /v1/account-resolver/evaluate-character
```

## Desktop Base URL

Desktop config priority:

1. `LIVEGAME_UID_RESOLVER_BASE_URL`
2. App setting `character_intelligence/uid_resolver_base_url`
3. Debug builds only: `http://127.0.0.1:3001`

Release builds do not silently use localhost. Configure the production LiveGame Cloud URL explicitly.

Example:

```powershell
$env:LIVEGAME_UID_RESOLVER_BASE_URL="http://127.0.0.1:3001"
```

## Development Resolver

The local development fixture resolver is disabled by default:

```text
LIVEGAME_UID_DEV_FIXTURE=0
```

Enable it only for local testing:

```powershell
$env:LIVEGAME_UID_DEV_FIXTURE="1"
npm run dev
```

When disabled, the backend responds cleanly with `UnsupportedGame` and no characters. When enabled, it returns a clearly marked internal development fixture with `coverage: "DevFixture"` and the warning `بيانات تطوير داخلية وليست حسابًا حقيقيًا`.

## Production Rule

Production UID resolving must happen through LiveGame Cloud server-side adapters. The desktop client only calls LiveGame Cloud. Real public UID provider adapters still need to be implemented on the server side, behind the `/v1/account-resolver/*` endpoints.

## Current Limitation

The development fixture is not a real public UID provider. It exists only to verify the desktop-to-backend contract, account normalization, returned-character display, selection, and build evaluation flow.
