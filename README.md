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

| Document | Contents |
|---|---|
| [docs/building.md](docs/building.md) | Toolchain, build presets, tests, running every executable |
| [docs/architecture.md](docs/architecture.md) | Modules, data flow, invariants, repository layout |
| [docs/movement.md](docs/movement.md) | Movement reference measurements and the independent model they are checked against |
| [docs/linux-server.md](docs/linux-server.md) | Building and running the dedicated server on a Linux VPS (systemd) |
| [docs/wrench.md](docs/wrench.md) | Editor guide: tools, shortcuts, brushes, faces, playtest |
| [docs/map-format.md](docs/map-format.md) | `.wmap` source format, OSBSP1 `.bsp` package, map conventions |
| [docs/content-pipeline.md](docs/content-pipeline.md) | Materials, models, prefabs, Blender scripts, audio |
| [docs/3d-production-architecture.md](docs/3d-production-architecture.md) | Blender → Wrench → game for 3D art, animated viewmodels, design policy |
| [docs/asset-completeness-report.md](docs/asset-completeness-report.md) | Per-asset status (what is really finished) |
| [docs/asset-pipeline.md](docs/asset-pipeline.md) | Blender → Wrench → game workflow, Blender add-on, conventions, status, roadmap |
| [docs/weapon-gold-standard.md](docs/weapon-gold-standard.md) | **Weapon modelling standard** (AK-47 template): reference photo → JSON trace → outline gate → export; one-command `tools/dev/weapon_pipeline.sh`; camera feel |
| [docs/weapon-references.md](docs/weapon-references.md) | Real-gun references, trace JSON format, per-weapon status |
| [docs/console.md](docs/console.md) | Developer console, config files, key bindings |
| [docs/performance.md](docs/performance.md) | `r_perf_overlay` and the `--frames` baseline |
| [docs/console-reference.md](docs/console-reference.md) | Every command and cvar (generated) |
| [docs/tools.md](docs/tools.md) | Movement lab, shooting lab, network simulator, net client |
| [docs/core-game-roadmap.md](docs/core-game-roadmap.md) | **Central roadmap**: gameplay/graphics audit, milestones, priorities |
| [docs/online.md](docs/online.md) | Online play and matchmaking plan for a self-hosted VPS |
| [docs/steam-integration.md](docs/steam-integration.md) | Steamworks readiness audit, architecture and roadmap |
| [CONTRIBUTING.md](.github/CONTRIBUTING.md) | How to contribute, code style, checks |
| [SECURITY.md](.github/SECURITY.md) | Reporting vulnerabilities |
| [third-party-assets.md](docs/third-party-assets.md) | Provenance and licence of every bundled asset |

## Contributing

Contributions are welcome. Read [CONTRIBUTING.md](.github/CONTRIBUTING.md) first. All content
must be original or permissively licensed — never submit Valve or other proprietary
assets.
