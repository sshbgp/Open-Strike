# Architecture

Open-Strike runs on **Briscard**, a standalone C++26 engine.
Gameplay code is deterministic and headless. Rendering never owns gameplay state.

## Layout

```
engine/          core systems (math, collision, movement, weapons, networking, renderer, console)
game/            gameplay, client, UI, rules, bots
server/          authoritative 128 Hz dedicated server
editor/wrench/   map and weapon editor
tools/           utilities and Blender scripts
tests/           GoogleTest
assets/          runtime content
cfg/             configs
docs/            documentation
```

## Dependencies

- `engine/` does not depend on `game/`
- `game/` may depend on `engine/`
- Dedicated server is headless (no renderer)

## Simulation

- 128 Hz deterministic movement and collision
- Server-authoritative with client prediction and lag compensation
- Protocol versioned (currently v22)

## Maps

- Editable: `.wmap` (JSON)
- Compiled today: OSBSP1 `.bsp`
- Long-term: move away from classic BSP (see `engine.md`)

See `std-structure.md` for full layout and naming rules.
