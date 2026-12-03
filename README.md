# Open-Strike

Open-source competitive tactical FPS built on an original C++26 engine with Direct3D 11
(Windows) and Vulkan (Linux) renderers. No Valve code, maps, models, textures, sounds
or other assets are used.

## Features

- 128 Hz deterministic movement and collision with client-side prediction and server
  reconciliation.
- Authoritative UDP dedicated server with lag compensation and interpolation.
- Weapons, recoil/spread, hitscan, armour, penetration and MR12 competitive rules.
- Original HUD, scoreboard, kill feed, buy menu and console.
- Open-Strike Wrench: map and weapon editor with a deterministic map compiler.
- Original content pipeline: `.wmap` maps compiled to the OSBSP1 `.bsp` package,
  TrenchBroom import, and glTF models.

## Build

Current supported build path is Windows 11 with MSYS2 UCRT64 GCC (C++26), CMake and
Ninja. Linux presets are also provided.

```powershell
powershell -ExecutionPolicy Bypass -File scripts/setup_windows.ps1
powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1
```

Release build:

```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1 -Preset windows-gcc-release
```

See `BUILDING.txt` for manual builds, tool requirements and troubleshooting.

## Run

```powershell
.\build\windows-gcc-debug\game\client\openstrike.exe
.\build\windows-gcc-debug\server\dedicated\openstrike_server.exe --port 27015
.\scripts\run_wrench.cmd
```

Windows defaults to the Direct3D 11 renderer (feature level 11.0+); Linux uses Vulkan.
To force Vulkan on Windows:

```powershell
cmake --preset windows-gcc-debug -DOS_RENDERER_BACKEND=vulkan
```

## Content

Compile a map to the original OSBSP1 `.bsp` package:

```powershell
.\build\windows-gcc-debug\tools\bsp_compiler\openstrike_bsp_compiler.exe `
  assets\maps\de_foundry.wmap assets\maps\de_foundry.bsp
```

Validate assets:

```powershell
.\build\windows-gcc-debug\tools\asset_validator\openstrike_asset_validator.exe assets
```

OSBSP1 is independent of Valve/Source BSP and is not a Valve format.

## Documentation

- `BUILDING.txt` — build, test and run instructions.
- `ARCHITECTURE.md` — engine layers and data flow.
- `docs/WRENCH.txt` — editor guide, formats and shortcuts.
- `docs/CONSOLE.txt` — console commands and configuration.
- `docs/BSP_FORMAT.md` — OSBSP1 map package format.
- `THIRD_PARTY_ASSETS.md` and `NOTICE` — third-party asset provenance.
- `CONTRIBUTING.txt` — contribution guidelines.
- `SECURITY.txt` — security policy.

## Contributing

Contributions are welcome. Please read `CONTRIBUTING.txt` first. Keep all content
original or properly licensed; do not submit Valve or other proprietary assets.

## License

Apache-2.0. See `LICENSE` and `NOTICE`.
