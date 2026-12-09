# Project Structure Standards

Clean, maintainable layout for Open-Strike.

## Target Layout

```
Open-Strike/
├── .github/
├── assets/                  # Runtime content only
│   ├── audio/
│   ├── fonts/
│   ├── maps/
│   ├── materials/
│   ├── models/
│   └── weapons/
├── assets_src/              # Source art (optional LFS)
├── cfg/                     # Configs
├── docs/
├── engine/                  # Core engine (Briscard)
├── game/                    # Game-specific code
├── editor/                  # Wrench
├── server/
├── tools/
├── tests/
├── scripts/
├── cmake/
├── deploy/
├── CMakeLists.txt
├── README.md
└── LICENSE
```

## Naming

- Folders: lowercase
- Source files: `snake_case.cpp` / `snake_case.h`
- Classes: `PascalCase`
- Functions / variables: `snake_case`
- Assets: lowercase, no spaces, clear suffixes (`ak47.glb`, `ak47_base.png`, `ak47.osweapon`)
- Docs: descriptive names (`console-standard.md`)

## Rules

- `engine/` must not depend on `game/`
- `game/` may depend on `engine/`
- Only ship final runtime assets in `assets/`
- Keep root clean (docs go in `docs/`)
- See also `docs/standards-code-organization.md`
