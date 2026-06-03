# Native Game Translation Packs

LiveGame native game translation packs translate game localization/resource files. They are not overlays, OCR, screenshot translation, or subtitle routing. The game displays Arabic only after supported files are rebuilt and applied to the game folder.

## Phase 2: Unity And Unreal

UGTE Phase 2 adds engine-aware scanning for Unity and Unreal. Scan/dry-run is always performed before build or apply. Output is built first under `LiveGamePacks/<recipeId>/<targetLanguage>/<timestamp>/`, then applied only after LiveGame creates a backup under `backups/localization_packs/<recipeId>/<timestamp>/`.

## Unity Support

Unity support means LiveGame detects Unity layouts such as `UnityPlayer.dll`, `*_Data`, `StreamingAssets`, `Resources`, `Addressables`, `globalgamemanagers`, `resources.assets`, and `sharedassets*.assets`.

LiveGame translates safe readable localization files only: JSON, CSV, INI/CFG, plain text, strings files, PO-style text, and text/YAML assets in localization-like folders such as `StreamingAssets`, `Localization`, `lang`, `languages`, and `i18n`.

Unity binary assets such as `.assets`, `.resS`, `.resource`, `.bundle`, `.ab`, `.unity3d`, `.bank`, and binary `.bytes` are detection-only in this build. LiveGame reports them as unsupported binary resources and does not modify them.

When a language-folder pattern exists, LiveGame prefers creating Arabic output such as `lang/en/menu.json` to `lang/ar/menu.json`. If no language system is detected, replacement is allowed only for safe readable files listed in the manifest, after backup and confirmation.

## Unreal Support

Unreal support means LiveGame detects `Content`, `Config`, `Content/Paks`, `.pak`, `.ucas`, `.utoc`, `.locres`, `.locmeta`, `.manifest`, `.archive`, `.po`, and Unreal config indicators.

LiveGame supports loose readable localization files, especially:

- `Content/Localization/**/**/*.locres`
- `Content/Localization/**/**/*.po`
- readable `.manifest` and `.archive` JSON/text files

Packed archives `.pak`, `.ucas`, and `.utoc` are detection-only unless a future recipe provides a tested safe loose override path. LiveGame does not decrypt, extract keys, bypass encryption, or repack encrypted archives.

## Unreal `.locres`

The `.locres` adapter reads versioned Unreal localization resources that contain Epic's `LocResMagic`. It supports known compact/optimized layouts, extracts namespace/key/source-hash/localized-string entries, and writes translated copies by changing only localized string values. It preserves namespaces, keys, source hashes, version, and non-text structure. Unknown, malformed, legacy/no-magic, or unsupported versions are refused.

The adapter validates output by reading the written `.locres` again before it can be applied.

## Recipes And Future Adapters

Generic safe text mode can translate safe readable localization files. Game-specific recipes are required for any title that needs special paths, culture behavior, online/protected handling, or loose override rules. Wuthering Waves has only a conservative detection template in this build; LiveGame will not modify files unless a safe writable localization path is implemented by a future adapter.

To add a game recipe, define executable names, folder indicators, allowed localization paths, excluded paths, apply strategy, restore strategy, and risk level. To add a format adapter, implement read, write, validate, and safety checks without modifying originals during build.

## Safety Boundaries

LiveGame never uses OCR, screenshot translation, menu overlays, subtitle overlays for game UI, DLL injection, graphics hooks, memory reads, executable patching, anti-cheat bypasses, decryption keys, encrypted archive repacking, or blind binary mutation for native packs.

Backups are never deleted automatically. Restore verifies original checksums and reports partial failures clearly.

## Translation Provider

Native pack builds use LiveGame's configured non-audio OpenAI provider and model. If no OpenAI API key is configured, pack build fails with `OpenAI API key is not configured.` rather than silently writing source text or mock output. Diagnostics record provider name, configured state, request status, safe provider error, and model name only; the API key and full game text are not logged.

## LUTO Integration

The LiveGame Universal Translation Orchestrator (LUTO) sits above native packs and chooses the strongest safe method for a selected or running game. Native packs remain the preferred path when safe resources exist, but LUTO can fall back to offline runtime adapters, offline text-hook adapters, smart visual replacement, or existing audio translation when native modification is unsafe or unsupported. LUTO does not change the native-pack safety boundary: dry-run scan, build to `LiveGamePacks`, explicit apply confirmation, backup first, checksum validation, and restore remain required for file changes.

Unreal `.locres` work is anchored to Epic localization resource behavior, including:

- [LocResMagic](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Core/Internationalization/FTextLocalizationResourceVersion/LocResMagic)
- [LoadFromFile](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Core/Internationalization/FTextLocalizationResource/LoadFromFile)
- [LocMeta resource behavior](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Core/Internationalization/FTextLocalizationMetaDataResourc-)

## Privacy

Manifests store a hash of the game path instead of the full selected folder when possible. Diagnostics omit full game text and full private paths by default. Translation memory is limited to text translation data and does not store screenshots or private user data.
