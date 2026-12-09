# Open-Strike — agent instructions

Original competitive tactical FPS on its own C++26 engine (Windows only, Direct3D 11).
Not related to the Unreal project "Mzinga". Never copy Valve code/assets; do not use CS 1.6 or
CS:Source as design references (CS:GO/CS2 feel is the target).

## Read first
- `docs/std.md` — standards (structure, code, console, config, viewmodel)
- `docs/architecture.md` — architecture
- `docs/building.md` — how to build
- `docs/README.md` — docs index

## Current state
- Engine: Briscard. Editor: Wrench.
- Weapons: AK-47 and AWP are at the gold standard. Others still need work.
  Follow `docs/weapon-std.md` and `tools/dev/weapon_pipeline.sh <id>`.
- Viewmodel is broken. Open tasks: `docs/todo-vm.md`.
- Follow `docs/std-*.md` for all new work.

## Layout
- `engine/` — core systems
- `game/` — gameplay, UI, client
- `server/` — dedicated server
- `editor/wrench/` — map and weapon editor
- `tools/` and `tests/`

## Rules
- Smallest change that solves the task.
- Follow the standards in `docs/std-*.md`.
- Server is authoritative.
- Run `ai-test` after code changes.
- Never commit, push, or delete files unless the user asks.

## How to work
1. Read this file and the relevant doc in `docs/`.
2. Read every file you will change.
3. Follow naming in `docs/code.md`.
4. Record architecture or protocol changes in `docs/decisions.md`.
