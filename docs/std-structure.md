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
  assets_src/              source art, traces and authoring files (optional LFS)
    arms/
    references/             local reference material; not runtime content
    weapons/
  cfg/                     configs
  docs/
  engine/                  core engine (Briscard)
  game/                    gameplay
    viewmodel/              first-person skeleton and presentation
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

Keep original filenames for third-party source/reference files when needed for provenance;
authored and runtime asset names remain lowercase.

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
- Keep traces, source art, and authoring files in `assets_src/`
- Keep the root clean
- Use short, clear file names everywhere
