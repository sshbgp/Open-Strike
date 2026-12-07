# Open-Strike

Open-Strike is an open-source competitive tactical FPS built on **Briscard**, its own C++26 engine
(edited with **Wrench**, the Briscard editor).
It targets the feel of modern tactical shooters (CS:GO / CS2 era) with original code,
maps, models and formats. No Valve code, assets or file formats are used.

| | |
|---|---|
| **Language** | C++26 (GCC 16 / Clang), CMake 3.30+, Ninja |
| **Renderers** | Direct3D 11 |
| **Platforms** | Windows 10/11 (64-bit) |
| **Licence** | Apache-2.0 — see [LICENSE](LICENSE) and [NOTICE](NOTICE) |

## Features

**Gameplay**
- 128 Hz deterministic movement and collision (boxes and arbitrary convex brushes).
- Weapons with recoil patterns, spread, armour, penetration and hit groups.
- MR12 competitive rules: bomb plant/defuse, economy, buy menu, halftime.

**Networking**
- Authoritative UDP dedicated server with client prediction and reconciliation.
- Snapshot interpolation and server-side lag compensation.

**Presentation**
- Original HUD, scoreboard, kill feed, buy menu, settings and developer console.
- First-person arms/viewmodels, GPU-skinned characters, shadows and sky.

**Tools**
- **Wrench** — the map and weapon editor: 2D/3D/first-person views, convex brush
  editing (vertex and clip tools), per-face textures, entities, layers, prefabs and
  one-click playtest. See [docs/wrench.md](docs/wrench.md).
- Map compiler to the original OSBSP1 `.bsp` package, TrenchBroom import,
  asset validator, movement/shooting labs and a network simulator.

## Quick start (Windows)

```powershell
# 1. One-time toolchain install (per-user, no admin): MSYS2 GCC, CMake, Ninja
powershell -ExecutionPolicy Bypass -File scripts/setup_windows.ps1

# 2. Configure, build and run the tests
powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1

# 3. Play, host, or edit
.\build\windows-gcc-debug\game\client\openstrike.exe
.\build\windows-gcc-debug\server\dedicated\openstrike_server.exe --port 27015
.\scripts\run_wrench.cmd
```

Full instructions and troubleshooting: [docs/building.md](docs/building.md).

## Documentation

The [documentation index](docs/README.md) points to the current guides, references, and plans.
Start with [building](docs/building.md), [architecture](docs/architecture.md), or the
[Wrench guide](docs/wrench.md).

## Contributing

Contributions are welcome. Read [CONTRIBUTING.md](.github/CONTRIBUTING.md) first. All content
must be original or permissively licensed — never submit Valve or other proprietary
assets.
