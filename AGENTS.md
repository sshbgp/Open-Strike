# Open-Strike — agent instructions

Original competitive tactical FPS on its own C++26 engine (Windows only, Direct3D 11).
Not related to the Unreal project "Mzinga". Never copy Valve code/assets; do not use CS 1.6 or
CS:Source as design references (CS:GO/CS2 feel is the target).

## Read first
- `docs/architecture.md` — module layout, dependencies, data flow.
- `docs/automation.md` — drive the game/Wrench from tools (control ports, MCP). Prefer it to screenshots.
- `docs/building.md` — toolchain, presets, running. Other guides are indexed in `README.md`.
- Update the matching doc in `docs/` whenever behaviour changes.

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
- Add or update a test in `tests/` for new logic.
- Server is authoritative: never trust client input; validate packet sizes and values.
- Never `git commit`, `push`, `reset --hard`, or delete files unless the user asks.
- Report honestly: if a build or test fails, show the error.
