# Project Structure & Naming

## Layout

```
Open-Strike/
  .github/
  assets/                  runtime content only
    audio/
    fonts/
    maps/
    materials/
    models/
    weapons/
  assets_src/              source art (optional LFS)
  cfg/                     configs
  docs/
  engine/                  core engine (Briscard)
  game/                    gameplay
  editor/                  Wrench
  server/
  tools/
  tests/
  scripts/
  cmake/
  deploy/
```

## Naming rules

| Thing | Style | Example |
|-------|-------|---------|
| Folders | lowercase | `assets/`, `materials/` |
| Source files | `snake_case` | `viewmodel_controller.cpp` |
| Classes | `PascalCase` | `ViewmodelController` |
| Functions / variables | `snake_case` | `load_weapon()` |
| Docs | short clean | `std-console.md`, `todo-vm.md` |
| Assets | lowercase, no spaces | `ak47.glb`, `ak47_base.png` |

## File extensions to standardize

| Current | Target | Notes |
|---------|--------|-------|
| `.bsp` | `.omap` or `.omapc` | Stop using classic BSP |
| `.wmap` | keep | Editable map |
| `.osweapon` | keep | Weapon stats |
| `.glb` | keep | Models |
| Materials | `_base`, `_normal`, `_orm` | Consistent PBR suffixes |

Avoid duplicates like `ak47_dropped_*` when the same texture can be shared.

## Rules

- `engine/` must not depend on `game/`
- `game/` may depend on `engine/`
- Only ship final runtime assets in `assets/`
- Keep the root clean
- Use short, clear file names everywhere
