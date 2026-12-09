# Project Structure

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

## Naming

- Folders: lowercase
- Source files: `snake_case.cpp` / `snake_case.h`
- Classes: `PascalCase`
- Functions / variables: `snake_case`
- Assets: lowercase, no spaces, clear suffixes (`ak47.glb`, `ak47_base.png`, `ak47.osweapon`)
- Docs: short clean names (`std-console.md`, `todo-vm.md`)

## Rules

- `engine/` must not depend on `game/`
- `game/` may depend on `engine/`
- Only ship final runtime assets in `assets/`
- Keep root clean
- Use short, clear file names
