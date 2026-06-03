# UID Account Builder Replacement Design

## Why the old flow was rejected

The previous Character Intelligence surface behaved like a static character browser: it loaded fixed game lists, fixed character lists, sample build data, and manual fallback search. That direction made LiveGame look like a manual database/wiki/build page instead of an account-aware assistant.

The replacement flow makes UID-resolved account data the source of truth:

`Desktop -> LiveGame Cloud -> Account Adapter -> Account Snapshot -> Build Evaluation`

## Source of truth

The desktop client detects the current game context, accepts a UID, and asks LiveGame Cloud to resolve the public or available account data. The desktop must not scrape sites, call unofficial game APIs, read game memory, parse screenshots, or call OpenAI for this feature.

LiveGame Cloud owns account adapters per game. Each adapter decides what account data is legally and technically available, normalizes it, and returns only the characters exposed by that source.

## Visibility and coverage

The resolver uses these visibility states:

- `Public`: public account data was resolved.
- `Partial`: only part of the account was resolved.
- `Private`: the account exists but does not expose character details publicly.
- `NotFound`: no account was found for the UID/game pair.
- `UnsupportedGame`: the detected game is not supported for UID resolution.
- `RateLimited`: requests are temporarily limited.
- `ResolverUnavailable`: LiveGame Cloud resolution is not configured or reachable.

Coverage is separate from visibility. Public data may still be only showcase/public-profile data. The UI must use wording such as `الشخصيات المتاحة من الحساب`, `الشخصيات المعروضة للعامة`, and `البيانات المتاحة غير كاملة، لذلك التقييم تقريبي` unless LiveGame Cloud explicitly confirms complete account coverage.

## Selection rule

Only characters returned by the resolved account are selectable. LiveGame must not show a global character database, fixed sample characters, manual search results, or fabricated missing characters.

## Build evaluation

The evaluator works from the selected resolved account character. It reads flexible stats, equipment, team info, and metadata without assuming game-specific systems such as artifacts, weapons, relics, echoes, or any fixed character/game taxonomy.

When game-specific logic is unavailable, the evaluator applies generic checks:

- stat balance
- equipment quality
- investment efficiency
- resource or rotation stability
- role/stat fit where role tags are available
- team fit only when team data is available

Incomplete public/showcase data lowers confidence and must be visible as an approximate evaluation.

## Current limitation

The desktop cloud resolver is disabled until a LiveGame Cloud base URL is configured. In that state it returns `ResolverUnavailable` and does not fabricate account or character data.

Future work is to add LiveGame Cloud account adapters per supported game and expose supported game IDs/config through the cloud resolver configuration.
