# Code Organization Standards

Goal: easy to maintain, one responsibility per file, clear ownership.

## Module Ownership

| Folder | Owns |
|--------|------|
| `engine/core` | math, log, clock, types, config loading |
| `engine/renderer` | abstract renderer + D3D11 backend |
| `engine/console` | command system, cvars, output |
| `engine/input` | input |
| `engine/audio` | audio |
| `engine/physics` | collision + movement (future grouping) |
| `engine/networking` | networking |
| `game/viewmodel` | viewmodel positioning, arms, skeleton (to create) |
| `game/weapons` | weapon logic |
| `game/player` | player |
| `game/ui` | HUD, menus |
| `game/rules` | match rules |
| `editor/wrench` | map / weapon editor |

## File Rules

1. One clear responsibility per file.
2. Prefer `.h` + `.cpp` pairs. Keep large logic out of headers.
3. Small, focused classes and functions.
4. Dependencies flow one way: game → engine, never reverse.
5. Name files after what they do: `viewmodel_controller.cpp`, `console_commands.cpp`.

## Priority Cleanups

- Create dedicated `game/viewmodel/` (currently broken / scattered).
- Split mixed content out of `game/client/`.
- Keep console command handling modular.

See `docs/coding-conventions.md` for naming details inside code.
