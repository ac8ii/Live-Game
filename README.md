# LiveGame

LiveGame is a Windows C++/Qt AI gaming companion that translates game audio into in-game subtitles and provides contextual gameplay assistance such as quest help, translation history, corrections, and memory-backed context.

Windows | C++20 | Qt6 | CMake | OpenAI API

## What LiveGame Does

LiveGame helps players understand games in real time without leaving the game window. The main desktop application listens to Windows desktop/game audio through WASAPI loopback, segments speech, sends speech to text, builds a game-aware translation request, translates to Arabic, applies quality gates/refinement, and presents the result in an overlay.

The repository also contains player-support systems around that core translation path:

- quest help that can use visible game/window evidence, OCR-style extraction, objective parsing, model-backed help, localization, and an overlay/card UI
- game-aware translation context using game profiles, terminology, proper nouns, recent dialogue, and optional controlled memory payloads
- a local translation feed for recent subtitle history and readback
- local user correction records and correction review/history models
- a controlled game-memory pipeline for bounded prompt context, gated by beta configuration
- a gated visual-text path for detecting text from game-window capture and routing it into translation
- character/build/account support tooling for supported gacha-style game data
- native localization-pack tooling for safe readable localization files

Example: you are playing a story-heavy RPG or gacha game. A character speaks, a quest objective appears, or you get stuck. LiveGame can translate spoken dialogue into Arabic subtitles, keep recent lines in a feed, and, when the quest-assist path is available, inspect visible quest information and show a short contextual hint or quest card while you stay in the game.

## Demo

No polished README demo set is currently present in the source boundary. Add screenshots or short gameplay GIFs here when they are owner-approved:

- Main LiveGame desktop UI
- In-game subtitle overlay
- Translation Feed
- Quest Assist card/hint
- Diagnostics/probe output

Current image evidence in the workspace includes `quest_help_probe_dialog.png` and `A1/ui_reference.png`, but `docs/release/SOURCE_BOUNDARY.md` treats root-level screenshots and local artifacts as generated/local unless explicitly classified. The committed app assets live under `resources/`.

## Why It Exists

Many games either do not ship Arabic localization or ship incomplete localization for dialogue, quest text, terminology, and character names. Story-heavy games also require quick comprehension: pausing to search for a quest, copy text into a translator, or guess at a proper noun breaks gameplay.

LiveGame's intended solution is an overlay-first assistant:

- translate live game audio into readable Arabic subtitles
- preserve game terms, character names, and story meaning where context exists
- keep recent translated lines available for review
- support local correction workflows without claiming model training
- provide quest hints/help from visible game evidence when enabled
- use a controlled local memory/context layer only when beta gates allow it

## Core Capabilities

### Real-Time Game Audio Translation

The verified active audio path is Windows WASAPI loopback. The legacy batch pipeline is:

```text
WASAPI loopback audio
        |
        v
WasapiLoopbackCapture
        |
        v
SpeechSegmenter
        |
        v
SpeechToTextEngine / OpenAiSpeechProvider
        |
        v
TranslationContextBuilder
        |
        v
OpenAiTranslator
        |
        v
Arabic quality gate / optional OpenAiArabicRefiner
        |
        v
DialogueDisplayCommitGate
        |
        v
OverlayWindow + SessionState + optional TranslationFeedStore
```

The code also contains an optional streaming transcript-authority path using `LiveStreamingEngine`, `OpenAIRealtimeTranscriptionClient`, `StreamingTranscriptAuthority`, `StreamingArabicTranslationScheduler`, and `StreamingOverlaySubtitleModel`. It requires Qt WebSockets support and an OpenAI API key; otherwise the controller logs unavailable/fallback states instead of treating streaming as always available.

### In-Game Overlay

`OverlayWindow` is the canonical production renderer for subtitles. It is top-level, click-through/no-focus oriented, target-window aware, and receives committed subtitle lines from `AppController`.

The `src/ui/overlay_host/` system adds a widget host, layout manager, z-order manager, input-transparency policy, production subtitle widget, translation feed mini widget, quest assist widget, and diagnostic shadow-copy paths. Source guardrails explicitly mark `OverlayWindow` as canonical; overlay-host production widgets are beta/controlled paths and diagnostics are separate from the default renderer.

Progressive subtitle behavior is present through `ProgressivePreviewController`, `ProgressiveUtteranceAccumulator`, `ProgressiveTranslationScheduler`, `NonReplayingTypewriterComposer`, and overlay progressive update handling.

### Quest Assist / Quest Help

Quest Assist is designed for moments when the player is stuck. It can request a fresh scan of the active game/window context, extract visible quest/objective evidence, send that evidence through the quest-help flow, localize the result, cache it, and present a short contextual card through the quest-assist overlay/UI path.

Verified implementation pieces:

- `QuestOcrService` and `QuestOcrReader` manage user/background scan requests and produce `QuestOcrEvidence`.
- `QuestObjectiveExtractor` validates and extracts plausible quest titles/objectives from visible evidence.
- `QuestHelpService` owns request state, caching, in-flight deduplication, and handoff to the model client.
- `QuestHelpClient` calls the OpenAI Responses API, validates structured JSON, grounds results, and can use the main translation pipeline for quest fields.
- `QuestHelpDialog`, `QuestAssistController`, `QuestAssistOverlayWindow`, `QuestAssistLocalizer`, and `QuestAssistWidget` provide desktop and overlay presentation paths.

This subsystem should be treated as gated/in-progress rather than universally active. `LIVEGAME_ENABLE_QUEST_ASSIST_V2` exists as a feature flag, overlay quest cards have separate beta settings, and the controller logs service availability failures when OCR/help services or live capture context are missing.

### Context-Aware Translation

Translation is not just raw text translation. The source contains:

- game registry/profile loading from `resources/games/`
- terminology and proper-noun dictionaries from `resources/terminology/` and `resources/proper_nouns/`
- `GamingContextEngine`, `TerminologyDictionary`, `ProperNounEngine`, and `TranslationContextBuilder`
- recent dialogue/session intelligence for request context
- Arabic quality checks through `ArabicQualityGate`, `ArabicGrammarGuard`, `ArabicNameRenderer`, and `ArabicSubtitleFormatter`
- optional memory prompt payload attachment when beta gates allow it

The pipeline tries to preserve character names, game terms, protected terms, and story meaning where those inputs are available and trusted.

### Translation Feed

The translation feed is a local history/readback layer for recent subtitle presentations. `TranslationFeedModel`, `TranslationFeedReadModel`, `TranslationFeedUiAdapter`, and `TranslationFeedStore` are implemented. The store persists JSON to the app-data path `translation_feed/feed_v1.json` when the feature is enabled.

The feature is gated by `LIVEGAME_ENABLE_TRANSLATION_FEED`, `features/translation_feed`, or the runtime-memory beta config. Phase-0 guardrail logs describe the current feed owner as temporary UI-owned feed behavior, so it should not be presented as a fully finished standalone companion feed subsystem.

### User Corrections

User corrections are implemented as local records and review/history models. The source includes:

- `TranslationCorrectionModel` and `TranslationCorrectionStore`
- correction history and review-state models
- correction conflict, scope, phrase identity, privacy action, memory candidate, and memory approval models
- capture wiring from `MainWindow` through `AppController::captureTranslationCorrectionForFeedEntry`

The source explicitly describes corrections as local correction records. Do not treat them as automatic model training, automatic prompt injection, or automatic memory learning. Memory use requires separate candidate/approval/runtime gates.

### Game Memory

Game memory is a controlled local memory layer intended to carry relevant previous game context into later translation/help prompts. The repository includes:

- `GameMemoryModel`, `GameMemoryStore`, `GameMemoryReadModel`
- ingestion from approved correction-memory candidates
- retrieval policy and prompt payload builders
- `GameMemoryRuntimePipeline` and `GameMemoryRuntimePipelineProvider`
- AppController wiring for optional prompt payload attachment

This is default-off/controlled beta behavior. `RuntimeMemoryBetaConfig` requires a valid beta config with allowed games/profiles, explicit gates for translation feed, user corrections, game memory, prompt context, and runtime pipeline, metadata-only diagnostics, and bounded record/payload/token limits.

### Visual Text Translation

The visual-text path is implemented but gated. When `visualText/enabled` is true, the controller can start `VisualCaptureService`, detect candidate regions with `VisualRegionDetector`, suppress repeated regions with `VisualChangeDetector`, extract text with `OpenAiVisionTextExtractor`, and route extracted text into the translation path with visual metadata.

This should be presented as gated visual text translation, not as default universal OCR translation for every game UI.

### Character / Game Support Tools

The repository includes secondary game-support tooling:

- `src/character_lab/` contains character profiles, build catalogs, team builder, farming planner, recommendation engine, and gacha adapter registry.
- `src/character_intelligence/` contains account snapshot validation, build evaluation, mock/cloud intelligence providers, content registry loading, UID account builder, and a LiveGame cloud UID resolver path.
- `data/gacha/` contains game data for several gacha-style titles.
- `server/` contains a private Node/Express auth/account-resolver service with `/health`, `/auth`, and `/v1/account-resolver` routes.

These systems support game/account/build context. They are not the main live subtitle translation path.

### Localization Pack

`src/localization_pack/` implements native localization-pack scanning, building, applying, restoring, manifests, diagnostics, and format adapters for safe readable files. The docs and source both draw a hard safety boundary: readable JSON/CSV/INI/TXT/PO/locres-style localization files are in scope; binary Unity assets and packed/encrypted Unreal archives are detection-only unless a safe tested adapter exists.

This is not DLL injection, memory reading, executable patching, encrypted archive repacking, anti-cheat bypassing, or protected game modification.

### Diagnostics and Validation

LiveGame contains substantial diagnostics and probe infrastructure:

- application logs and optional audit logs through `AppLogger`
- `PipelineDiagnostics` JSONL events for audio, STT, translation, overlay, streaming, feed, correction, and memory paths
- continuous speech audit bundles under `diagnostics/continuous_speech/<run_id>`
- duplicate text audit bundles under `diagnostics/duplicate_text/<run_id>`
- latency marker sessions and analysis scripts
- CMake probe targets for audio, translation, overlay host, quest help, feed, corrections, game memory, localization packs, auth, and runtime validation
- packaging and validation scripts under `scripts/`

These diagnostics are engineering tools and may contain captured text metadata or sensitive local context when audit modes are enabled.

## Product Status

LiveGame is an active Windows native C++/Qt application. The main `LiveGame` target, application entry point, controller orchestration, worker threads, audio/STT/translation/overlay pipeline, game context, quest-help paths, feed/corrections, memory models, diagnostics, packaging scripts, and many probes are present in source.

The repository also contains beta/default-off/diagnostic systems. Those should not be presented as fully finished production features unless their gates are enabled and their runtime dependencies are available.

| Area | Status | Notes |
| --- | --- | --- |
| Audio translation | Active verified path | WASAPI loopback -> speech segmentation -> OpenAI STT -> OpenAI translation -> overlay. |
| Overlay subtitles | Active verified path | `OverlayWindow` remains canonical production renderer. |
| Progressive subtitles | Implemented, feature-gated | Progressive preview/accumulation/scheduling and non-replaying composer are present. |
| Quest Assist | Implemented, gated/in-progress | OCR/help/localization/overlay pieces exist; feature and overlay beta gates are present. |
| Translation Feed | Implemented, gated | JSON store/readback/UI adapter exist; guardrails call current owner temporary UI-owned feed. |
| User Corrections | Implemented, gated | Local correction records/history/review exist; no automatic training claim. |
| Game Memory | Controlled beta/default-off | Requires runtime-memory beta config and bounded gates. |
| Visual Text | Gated | Requires `visualText/enabled`; routes capture/vision extraction into translation. |
| Streaming Transcript Authority | Optional/experimental runtime path | Requires Qt WebSockets and API key; otherwise logs unavailable/fallback/fail-closed behavior. |
| Overlay Host widgets | Beta/diagnostic | Production widgets exist behind beta/policy gates; shadow diagnostics are diagnostic-only. |
| Character/Game tools | Implemented secondary tooling | Character lab/intelligence/account resolver support game context, not the core subtitle path. |
| Localization Packs | Implemented safe-file tooling | Readable localization files only; protected/binary/packed paths are detection-only unless safe. |
| Universal translation orchestrator | Documented, not implemented in `src/universal_translation/` | Directory exists but contains no source files in this snapshot. |

## Architecture Overview

### Main Translation Flow

```text
Game / Desktop Audio
        |
        v
Windows Audio Capture
        |
        v
Speech Segmentation
        |
        v
Speech-to-Text
        |
        v
Translation Context Builder
        |
        v
Translation + Quality Gates
        |
        v
Overlay / Feed / Corrections / Memory
```

### Quest Assist Flow

```text
Game Window / Quest UI
        |
        v
Capture + OCR Evidence
        |
        v
Objective Extraction
        |
        v
Quest Help Model Flow
        |
        v
Localized Hint / Quest Card / Overlay Widget
```

### Application Layer

`src/app/main.cpp` starts `QApplication`, installs logging, loads `ConfigManager`, creates `SessionState`, `OverlayWindow`, `AppController`, and `MainWindow`, registers runtime metatypes, wires start/stop/settings/correction signals, and supports owner-validation and diagnostic startup modes.

### AppController

`AppController` is the central orchestrator. It owns worker setup, audio capture selection, STT dispatch, translation request building, Arabic refinement, overlay presentation, visual text capture, game context updates, translation feed persistence, correction capture, game memory prompt attachment, overlay widget beta runtime, streaming routing, and diagnostics.

### Audio

`src/audio/` contains WASAPI loopback capture, speech segmentation, process/game audio capture support classes, audio session tracking, target resolution, frontend analysis, preprocessor, and ring buffer support. The selected controller path logs canonical WASAPI loopback as the active audio backend.

### STT

`src/stt/` contains the batch speech-to-text engine and OpenAI speech provider. Realtime transcription client sources exist behind `LIVEGAME_EXPERIMENTAL_REALTIME_STT`; streaming transcript-authority code lives under `src/streaming/`.

### Translation

`src/translation/` contains OpenAI translation/refinement, context building, terminology, proper nouns, game context handling, Arabic quality/grammar/name rendering, and subtitle formatting. Gemini translator/refiner source files exist but the controller-normalized production route uses OpenAI model settings.

### Overlay

`src/ui/overlay_window.*` is the canonical subtitle overlay. `src/ui/overlay_host/` contains the newer widget host, widget registry/layout/settings/z-order/input transparency, production subtitle widget, feed mini widget, quest assist widget, and diagnostic shells/shadow-copy validation.

### Feed

`src/feed/` contains translation feed entries/model/store/readback/UI adapter plus correction and memory subsystems. Feed persistence is JSON-backed and feature-gated.

### Corrections

Corrections are local records with store, history, review, conflict, scope, privacy, phrase identity, memory candidate, and memory approval models. The correction path is wired from UI capture to AppController and into feed readback.

### Quest Assist

Quest assist spans `src/context/` and `src/ui/`: OCR service/reader, objective extraction, quest help service/client, grounding, search query builder, dialog, controller, localizer, overlay window, card state, and overlay-host widget adapter.

### Game Memory

Game memory lives primarily in `src/feed/` and is controlled by `RuntimeMemoryBetaConfig`. It stores approved correction-derived memory records, retrieves bounded relevant entries, builds prompt-safe payloads, and can be attached to translation requests only through gated runtime wiring.

### Visual

`src/visual/` contains frame/capture models, capture service, region detection, change detection, and OpenAI vision text extraction. AppController routes accepted visual text into the translation pipeline.

### Streaming

`src/streaming/` contains audio normalization, realtime transport, transcript delta assembly, stable-prefix detection, transcript authority, Arabic translation scheduler, overlay subtitle model, live streaming engine, and metrics.

### Diagnostics

Diagnostics are centralized in `src/core/logging.*`, `src/core/pipeline_diagnostics.*`, CMake probe targets, `scripts/`, `scratch/`, and root validation/audit markdown files. The source boundary treats diagnostics and scratch output as local engineering artifacts, not release source.

## Repository Structure

Actual top-level repository structure observed in this workspace:

```text
LiveGame/
|-- src/                         C++ application source
|   |-- app/                       QApplication entry point
|   |-- audio/                     Windows audio capture, segmentation, audio analysis
|   |-- auth/                      Desktop auth/account clients and token storage
|   |-- character_intelligence/    Account/build intelligence and UID account resolver support
|   |-- character_lab/             Character, build, team, farming, and recommendation tooling
|   |-- context/                   Game detection/context, quest OCR/help, story/UI guide services
|   |-- core/                      AppController, config, policy, diagnostics, session state
|   |-- feed/                      Translation feed, corrections, game memory
|   |-- localization_pack/         Safe native localization-pack scanning/build/apply/restore
|   |-- streaming/                 Optional streaming transcript-authority pipeline
|   |-- stt/                       Speech-to-text providers
|   |-- translation/               Translation, terminology, proper nouns, Arabic quality
|   |-- ui/                        Main window, overlay, dialogs, widgets, themes
|   |-- universal_translation/     Empty source directory in this snapshot
|   `-- visual/                    Game-window capture and visual text extraction
|-- resources/                    Qt resources, styles, icons, UI assets, game profiles, terminology
|-- data/                         Gacha game data used by character/game support tooling
|-- docs/                         Design, backend, localization, and release-boundary docs
|-- scripts/                      Packaging, runtime validation, latency, audio, and quality scripts
|-- server/                       Private Node/Express auth/account-resolver backend
|-- tests/                        Fixtures for localization/universal-translation probes
|-- tools/                        Utility tooling
|-- config/                       Local/project configuration area
|-- diagnostics/                  Generated/local diagnostics output
|-- scratch/                      Probes, checkpoints, generated validation artifacts
|-- build/                        Generated CMake build output
|-- dist/                         Generated packaging output
|-- official_release/             Generated release artifacts present in this workspace
|-- A1/                           Owner-classification-needed local/reference asset folder
|-- CMakeLists.txt                Main CMake build graph
`-- CMakeUserPresets.json         Local machine Qt/MSVC/Ninja presets
```

`docs/release/SOURCE_BOUNDARY.md` classifies intended release source as `src/`, `resources/`, `scripts/`, project docs, `CMakeLists.txt`, committed configuration, and legitimate app assets. It says not to package generated build output, diagnostics, scratch work, logs, private config, root screenshots, or local secrets. It also calls out owner decisions still needed for `server/`, `A1/`, `data/`, `tests/`, package locks, and root images.

## Build Requirements

Verified from `CMakeLists.txt` and `CMakeUserPresets.json`:

- Windows desktop target
- CMake 3.24 or newer
- C++20 compiler
- Qt 6.5 or newer with `Core`, `Gui`, `Widgets`, and `Network`
- Optional Qt WebSockets for streaming transcript-authority support
- MSVC x64 and Ninja are used by the included local presets
- Windows SDK libraries used by the build include audio/window/network related system libraries such as `avrt`, `Mmdevapi`, `ole32`, `winmm`, `d3d11`, `dwmapi`, `dxgi`, `gdi32`, `winhttp`, and `windowsapp`

The checked-in presets point at local machine paths such as `C:/Qt/6.10.1/msvc2022_64` and a specific Visual Studio/MSVC install. Other developers should adjust those paths or use generic CMake configuration.

## Build Instructions

Using the included presets, after adjusting local Qt/MSVC/Ninja paths if needed:

```powershell
cmake --preset msvc-qt-debug
cmake --build --preset msvc-qt-debug
```

Release build:

```powershell
cmake --preset msvc-qt-release
cmake --build --preset msvc-qt-release
```

Generic fallback:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=C:\Qt\6.x.x\msvc2022_64
cmake --build build --target LiveGame
```

Packaging support is present through CPack and `scripts/package_livegame_windows.ps1`. Package validation support is present through `scripts/validate_livegame_package.ps1`.

## Configuration

LiveGame uses `QSettings::IniFormat` under `QSettings::UserScope` with organization/application `LiveGame`. Runtime settings can also be overridden by environment variables.

Important configuration:

| Setting / variable | Purpose |
| --- | --- |
| `OPENAI_API_KEY` | Main OpenAI key for STT, translation, quest help, visual text, and other OpenAI-backed paths. |
| `OPENAI_REFINE_API_KEY` | Optional separate key for Arabic refinement. |
| `LIVEGAME_PIPELINE_MODE` | Selects `legacy_batch` or `streaming_transcript_authority`. |
| `visualText/enabled` | QSettings key for gated visual text capture/extraction. |
| `LIVEGAME_ENABLE_TRANSLATION_FEED` / `features/translation_feed` | Enables translation feed behavior. |
| `LIVEGAME_ENABLE_USER_CORRECTIONS` / `features/user_corrections` | Enables local correction records. |
| `LIVEGAME_ENABLE_GAME_MEMORY` / `features/game_memory` | Enables game-memory feature gate. |
| `LIVEGAME_ENABLE_GAME_MEMORY_PROMPT_CONTEXT` | Allows prompt-context memory payload use when other gates pass. |
| `LIVEGAME_ENABLE_GAME_MEMORY_RUNTIME_PIPELINE` | Enables AppController runtime memory pipeline wiring when controlled beta gates pass. |
| `LIVEGAME_RUNTIME_MEMORY_BETA_CONFIG_PATH` | Path to runtime-memory beta JSON config. |
| `LIVEGAME_ENABLE_QUEST_ASSIST_V2` | Quest Assist V2 feature flag. |
| `LIVEGAME_ENABLE_OVERLAY_WIDGETS_BETA` and related beta widget vars | Enables overlay-host beta widget runtime paths. |
| `LIVEGAME_AUDIT_LOGS` | Enables audit log mode. |
| `LIVEGAME_CONTINUOUS_SPEECH_AUDIT` | Writes continuous-speech audit bundles. |
| `LIVEGAME_DUPLICATE_TEXT_AUDIT` | Writes duplicate-text audit bundles. |
| `LIVEGAME_LATENCY_MARKERS` | Enables latency marker input and JSONL events. |

API keys and local config should not be committed. `docs/release/SOURCE_BOUNDARY.md` explicitly excludes `.env`, local INI files, secrets, private keys, and local CMake user presets from release packages.

## Diagnostics

Diagnostics are part of the repository's engineering workflow:

- normal logs are written under the Qt app-data location, including `logs/livegame.log`
- audit logs use `logs/audit/<run_id>/livegame.audit.log`
- pipeline JSONL diagnostics use `continuous_speech_pipeline.jsonl`
- continuous-speech audit mode writes bundle directories with STT payloads, segment audio, translation inputs/outputs, scheduler state, and events
- duplicate-text audit mode writes manifest and `events.jsonl`
- latency-marker scripts write marker commands into the audit directory and analyze JSONL output
- CMake defines many probe executables for subsystem validation
- scripts cover package validation, E2E runtime validation, audio-mode verification, low-volume audio checks, Arabic translation quality, latency parity, and UID resolver testing

Text logging is redacted by default unless audit text diagnostics are explicitly enabled.

## Roadmap

Only source-backed development tracks are listed here:

- stabilize release packaging and source-boundary classification using `docs/release/SOURCE_BOUNDARY.md`, CPack ignore rules, and package validation scripts
- continue hardening audio/STT/translation latency, source quality, duplicate suppression, and Arabic quality gates based on existing audits and probes
- polish overlay-host production widgets while keeping `OverlayWindow` as the verified canonical renderer until migration gates prove otherwise
- expand and harden Quest Assist around OCR evidence quality, objective extraction, grounding, localization, caching, and overlay-card presentation
- continue controlled rollout of translation feed, user corrections, and game memory through feature flags and runtime-memory beta config
- harden visual text translation behind `visualText/enabled`
- improve native localization-pack safety, adapters, diagnostics, and restore validation for readable localization files
- add owner-approved README screenshots and short demos

## Security / Privacy Notes

- Do not commit OpenAI keys, local settings, `.env` files, local INI files, or private key material.
- Diagnostics may contain captured text, hashes, audio metadata, foreground window metadata, or local paths depending on enabled audit flags.
- Review generated diagnostics, scratch output, root screenshots, and release artifacts before publishing.
- Native localization packs create backups and manifests; users should review generated pack/apply output before modifying any game folder.
- The repository does not claim anti-cheat compatibility, official support from any game company, or protected game modification support.

## License

No project-level `LICENSE`, `LICENCE`, `COPYING`, or `NOTICE` file is currently included in this repository snapshot.
