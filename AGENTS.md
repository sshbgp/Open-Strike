# Open-Strike — agent instructions

Original competitive tactical FPS on its own C++26 engine (Windows only, Direct3D 11).
Not related to the Unreal project "Mzinga". Never copy Valve code/assets; do not use CS 1.6 or
CS:Source as design references (CS:GO/CS2 feel is the target).

## Read first
- `docs/standards-index.md` — project, code, console, config, and viewmodel standards (follow these).
- `docs/architecture.md` — module layout, dependencies, data flow.
- `docs/automation.md` — drive the game/Wrench from tools (control ports, MCP). Prefer it to screenshots.
- `docs/building.md` — toolchain, presets, running. Other guides are indexed in `README.md`.
- `docs/README.md` — documentation index and canonical references.
- Update the matching doc in `docs/` whenever behaviour changes.

## Current state (2026-12-09)
- Engine "Briscard"; editor Wrench. Windows-only client; Linux only for the dedicated server.
- Weapons: every roster gun is traced from a real reference photo (`assets/source/weapons/<id>.json`).
  Finished to the gold standard: AK-47 (AKM) and AWP (AI AWM / G22). The rest still need the same pass.
  Read `docs/weapon-gold-standard.md` (agents: follow `docs/weapon-playbook-for-agents.md` step by step) before any weapon work; rebuild one gun with
  `tools/dev/weapon_pipeline.sh <id>` (headless Blender, outline check, export, tests, ~25 s).
- Reference photos and .blend files are git-ignored (`assets/source/references/`, `*.blend`).
- Open work list for first-person arms/hands: `docs/TODO-viewmodel-arms.md` (tick tasks as you finish them).
- View feel (recoil punch, shot kick, shake, shell casings): `game/client/camera_feel.h`.
- Never use the leaked CS:GO 2019 material or Valve assets/values.
- Follow `docs/standards-*.md` for structure, code organization, console, config, and viewmodel work.

## Layout
- `engine/` renderer, input, networking, weapons, console, platform
- `game/` client, maps (wmap/bsp/glTF loaders), rules (match), ui (HUD)
- `server/` authoritative 128 Hz simulation + dedicated server
- `editor/wrench/` map/weapon editor and compiler
- `tools/` labs and compilers; `tests/` GoogleTest suite (`os_tests`)

## Build and test (always run after changing code)
- `ai-build` — syncs this repo to the Windows mirror and builds `windows-gcc-release`.
- `ai-test` — builds, then runs `os_tests.exe`. All tests must pass before you say you are done.
- Windows-only: there are no Linux presets; WSL is only used to edit and sync.

## Rules
- Smallest change that solves the task; keep existing structure and conventions.
- Follow the standards in `docs/standards-*.md`.
- Add or update a test in `tests/` for new logic.
- Server is authoritative: never trust client input; validate packet sizes and values.
- Never `git commit`, `push`, `reset --hard`, or delete files unless the user asks.
- Report honestly: if a build or test fails, show the error.

## How to work (local AI)
1. Read this file, then the doc for the area: `docs/standards-index.md`, `docs/architecture.md`, `docs/coding-conventions.md`,
   `docs/technical-decisions.md`, `docs/core-game-roadmap.md`, `docs/building.md`.
2. Search (`grep`/`glob`) and read every file you will change, plus its callers, before editing.
   Reuse existing functions; do not add a second implementation of something that exists.
3. Follow the naming in `docs/coding-conventions.md` (snake_case functions, PascalCase types,
   `k` constants, trailing `_` members, namespace `ose`).
4. Never remove an existing feature, test or file to make something compile. If a change needs
   that, stop and explain why.
5. Explain any change to architecture, protocol or a decision in `docs/technical-decisions.md`
   before making it, and record it there.
6. Run `ai-test` after code changes and quote the result. Only claim facts you read in a file
   (give file:line); say "not verified" otherwise.
7. Subagents: `reviewer` (after changes), `netcode`, `gameplay`, `perf`.
