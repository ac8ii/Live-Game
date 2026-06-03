# LiveGame Source Boundary

This document defines the release source boundary for the Windows native LiveGame desktop app.

## Intended Source

Intended release source includes:

- `src/`
- `resources/`
- `scripts/`
- project documentation under `docs/`
- `CMakeLists.txt`
- committed project configuration files
- legitimate source assets referenced by the application resource system

## Never Package Generated Or Local Build Artifacts

Generated build artifacts must never be committed or included in source packages:

- `build/`, `out/`, `dist/`, `package/`, `packages/`
- `_CPack_Packages/`
- `CMakeFiles/`, `CMakeCache.txt`, `cmake_install.cmake`
- `compile_commands.json`
- native build outputs such as `*.obj`, `*.pdb`, `*.ilk`, `*.idb`, `*.ipdb`, `*.iobj`, `*.lib`, `*.exp`, `*.exe`, `*.dll`, `*.manifest`, and `*.res`

## Never Package Diagnostics Or Scratch Work

Diagnostics and scratch work are local engineering artifacts:

- `diagnostics/`
- `scratch/`
- `logs/`
- root `*.log`, `*.tmp`, `tmp_*.txt`, and `temp_*.txt`
- generated root screenshots/captures such as `/*.png`, `/*.jpg`, `/*.jpeg`, `/*.webp`, and `/*.bmp`

Legitimate app image assets should live under `resources/`, not the workspace root.

## Never Package Local Or Private Config

Local config and secrets must never be committed or packaged:

- `.env`, `.env.*`
- `local.ini`
- `config/local.ini`
- `config/*.local.*`
- `config/secrets.*`
- `secrets.*`
- `*.key`, `*.pem`, `*.pfx`
- `CMakeUserPresets.json`

## Known Unresolved Source Boundary Issue

The current workspace is not a Git repository if `git status --short` still fails with:

```text
fatal: not a git repository
```

That means F002 cannot be fully closed by ignore rules alone. A real release must be produced from a clean Git checkout or an owner-approved explicit source manifest.

## Owner Decisions Required

The following items require owner classification before a release package:

- whether `server/` belongs in the desktop release source
- whether `package-lock.json` belongs in the desktop release source
- whether `A1/` and `data/` are source, generated assets, or local work
- whether `tests/` is release source, fixture data, or local-only validation material
- whether any root-level images are legitimate source assets or generated screenshots

## Required Release Rule

Do not produce releases from a contaminated working folder.

Release source must come from one of:

- a clean source checkout with `git status` succeeding and no untracked generated artifacts
- an explicit owner-approved source manifest

The source package ignore rules in `.gitattributes` and CPack are a safety net, not a replacement for a clean source boundary.
