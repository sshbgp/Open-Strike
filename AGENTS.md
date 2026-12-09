# Open-Strike — agent instructions

Original competitive tactical FPS on its own C++26 engine (Windows only, Direct3D 11).
Never copy Valve code/assets. Do not use CS 1.6 or CS:Source as design references.

## Read first

- `docs/std.md` — standards
- `docs/architecture.md` — architecture
- `docs/building.md` — how to build
- `docs/engine.md` — engine gaps and priorities
- `docs/README.md` — docs index

## Current priorities

1. Fix viewmodel / character / skeleton (`docs/std-vm.md`, `docs/todo-vm.md`)
2. Finish weapon geometry and detail (`docs/weapon-std.md`)
3. Improve lighting (`docs/engine.md`)
4. Clean console + config system (`docs/std-console.md`, `docs/std-config.md`)
5. Move away from classic BSP (`docs/engine.md`, `docs/map-format.md`)

## Layout

- `engine/` — core systems
- `game/` — gameplay, UI, client
- `server/` — dedicated server
- `editor/wrench/` — map and weapon editor
- `tools/` and `tests/`

## Rules

- Follow the standards in `docs/std-*.md`.
- Server is authoritative.
- Run `ai-test` after code changes.
- Never commit, push, or delete files unless the user asks.
- Record architecture or protocol changes in `docs/decisions.md` if it exists, or add a short note.

## How to work

1. Read this file and the relevant doc in `docs/`.
2. Read every file you will change.
3. Follow naming in `docs/code.md` and `docs/std-structure.md`.
