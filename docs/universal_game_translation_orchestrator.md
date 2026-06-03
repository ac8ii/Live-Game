# LiveGame Universal Translation Orchestrator

LUTO is the automatic game translation layer above native packs, engine adapters, runtime adapters, text-hook adapters, smart visual replacement, and the existing audio translation pipeline.

The main product flow is one click: the user presses **Translate This Game**, and LiveGame detects the target, analyzes safety and resource support, selects the strongest safe method, then activates or prepares that method with the least friction possible.

## One-Click Behavior

`UniversalTranslationOrchestrator::translateThisGame()` resolves a running game first, then falls back to a selected folder. If neither exists, the UI asks for a folder.

The one-click flow performs:

1. Game target resolution.
2. Engine, native resource, protection, capture, runtime, text-hook, visual, and audio capability analysis.
3. Priority-based method selection.
4. Automatic activation for non-mutating methods.
5. Automatic pack build for native methods, followed by explicit apply confirmation.
6. Profile and diagnostics persistence.

The primary UI intentionally hides technical buttons such as Analyze, Build Native Pack, Apply Native Pack, Runtime Translation, Visual Replacement, and Diagnostics. Those remain available only inside the collapsed Advanced section for testing, debugging, and recovery. This keeps the normal experience focused on a single decision: translate the current game safely.

## Method Selection

Selection uses priority first, then method capability and safety:

1. Recipe-backed native pack.
2. Generic native pack from safe text localization files.
3. Engine-aware Unity or Unreal native pack.
4. Offline Unity runtime text replacement through an explicit safe bridge adapter.
5. Offline visual novel/JRPG text-hook adapter.
6. Smart visual replacement fallback.
7. Existing LiveGame audio translation only.

Each method reports an id, confidence, safety level, expected coverage, confirmation requirement, file-modification flag, reason, and blocked reason.

## Native Pack vs Visual Replacement

Native packs create translated localization/resource files so the game itself can display Arabic text. Native changes always require dry-run scan, pack build under `LiveGamePacks`, manifest validation, explicit user confirmation, backup first, checksum validation, and restore support.

Visual replacement does not modify game files or the game process. It captures visible text regions, routes them through OCR and translation, masks or covers original text where possible, and renders Arabic in the same or nearest safe region through a click-through overlay. It is separate from the existing bottom subtitle overlay and must not route menu or UI text to that subtitle overlay.

When Smart Visual Replacement is selected by **Translate This Game**, LUTO starts the visual pipeline immediately. The pipeline resolves a real game window handle, rejects the LiveGame UI as a capture target, captures a frame, runs OCR preprocessing, translates detected blocks through the configured non-audio provider, and renders Arabic blocks. The UI reports the concrete state: `Starting`, `CaptureReady`, `OcrRunning`, `Translating`, `Rendering`, `Active`, `NoReadableTextDetected`, or `Failed`. If OCR returns no blocks, the status is `No readable text detected`; LiveGame does not report active visual translation.

## Protected And Packed Games

For protected, online, packed-only, or encrypted games, LUTO blocks runtime mutation, text hooks, blind native apply, decryption, archive repacking, executable patching, graphics API hooks, and game-memory reads. If capture is available, it selects Smart Visual Replacement.

For games like NTE, Wuthering Waves, Genshin, or similar protected/packed titles, the expected one-click result is:

- Best method: Smart Visual Replacement.
- Files modified: no.
- Runtime/text-hook: blocked for protected classification.
- Native apply: blocked unless a future recipe provides a tested safe path.
- Reason: protected or packed resources make native/runtime mutation unsafe.

## Unity Support

Unity detection looks for `UnityPlayer.dll`, `*_Data`, `StreamingAssets`, `Resources`, Addressables indicators, `globalgamemanagers`, `resources.assets`, and `sharedassets*.assets`.

Readable localization files such as JSON, CSV, INI, TXT, XML, `.strings`, and text/YAML `.asset` files can be translated when they parse safely. Unity binary assets, bundles, `.assets`, `.resS`, `.resource`, `.ab`, `.unity3d`, `.bank`, and binary `.bytes` remain detection-only in this build.

When language folders or language table patterns exist, LiveGame prefers creating Arabic output such as `lang/en/menu.json` to `lang/ar/menu.json`. If no language system is detected, replacing an original safe text file still requires backup and explicit confirmation.

## Unreal Support

Unreal detection looks for `Content`, `Content/Localization`, `Content/Paks`, `Config`, `.locres`, `.po`, `.manifest`, `.archive`, `.locmeta`, `.pak`, `.ucas`, and `.utoc`.

Loose `.po` and supported `.locres` files can be translated and rebuilt. `.pak`, `.ucas`, and `.utoc` archives are detect-only unless a future recipe-approved safe override path exists. LiveGame does not decrypt, extract keys, or repack encrypted archives.

The `.locres` adapter is anchored to Epic's localization resource APIs and only writes supported, round-trip-validated layouts:

- [LocResMagic](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Core/Internationalization/FTextLocalizationResourceVersion/LocResMagic)
- [LoadFromFile](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Core/Internationalization/FTextLocalizationResource/LoadFromFile)
- [LocMeta behavior](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Core/Internationalization/FTextLocalizationMetaDataResourc-)

## Runtime Replacement

Runtime text replacement is offline-only. It requires an explicit safe adapter/bridge marker and per-game opt-in. LiveGame does not inject DLLs, bypass anti-cheat, hide from anti-cheat, or enable runtime replacement for protected/online games.

## Text Hook Extraction

Text-hook extraction is limited to offline visual novel/JRPG adapters and requires per-game opt-in. It is blocked for protected/online games and is not used to bypass anti-cheat or inspect protected memory.

## Arabic Rendering

Arabic is first-class across pack and visual methods:

- RTL direction and Arabic shaping.
- Mixed Arabic, Latin text, numbers, and hotkeys.
- Placeholder and tag preservation.
- Font fallback.
- Line wrapping inside detected bounds.
- Concise UI labels and faithful quest/dialogue translation.

The visual replacement probe validates a mixed sample equivalent to `اهزم {count} أعداء قرب Bridge A` without storing screenshots or full OCR text in diagnostics.

## Profiles And Restore

Per-game profiles store the selected method, consent flags, target language, glossary version, last native manifest, backup metadata, restore status, visual replacement state, OCR/capture settings, and fallback preference under app data.

When a native pack modifies files, Restore becomes visible in the main status area. Backups are never deleted automatically.

## Diagnostics

LUTO writes `diagnostics/universal_translation_report.md` with:

- game fingerprint
- selected path hash
- engine and protection classification
- available and blocked methods
- selected method and action taken
- translation provider, provider configured state, request status, safe provider error, and model name
- visual replacement state
- OCR text block, translated block, and rendered block counts
- whether files were modified
- backup/restore status
- visual replacement, capture, and OCR status
- translation counts and cache hit rate
- warnings

Diagnostics omit full game text, screenshots, and private full paths by default.

## OpenAI Provider Wiring

Non-audio LUTO paths use a shared provider resolver configured from the same OpenAI key/model that MainWindow passes to Arabic Game Packs and Universal Game Translator. Native packs batch extracted localization entries through this resolver before writing pack files. Smart Visual Replacement only reports active translation after OCR text blocks exist, the provider request succeeds, and Arabic blocks are rendered.

If the key is missing, the UI and diagnostics report `OpenAI API key is not configured.` and LUTO does not claim visual translation is active. Provider errors are sanitized and never include the API key.

## Extending LUTO

Add a new game recipe when a game has known safe localization paths and restore behavior. Add an engine adapter only when scan, extraction, build, validation, apply, and restore are implemented for its files. Add runtime or text-hook adapters as explicit offline-only adapters with protected-game blocking. Add OCR/visual engines behind the visual replacement interfaces without changing the existing subtitle overlay, Quest Help, UI Guide, or audio pipelines.

## Safety Boundaries

LUTO never decrypts encrypted assets, extracts keys, repacks encrypted Unreal archives, patches executables, reads protected game memory, hooks DirectX/OpenGL/Vulkan, bypasses anti-cheat, silently overwrites native files, or routes menu/UI translation to the bottom subtitle overlay.
