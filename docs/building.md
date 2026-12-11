# Building Open-Strike

## Supported toolchains

| Platform | Compiler | Status |
|---|---|---|
| Windows 11 | MSYS2 UCRT64 GCC 16 | Primary, used day to day |

Requirements: CMake **3.30+** (4.x works), Ninja, and internet access on the first
configure (SDL3 and GoogleTest are fetched at pinned versions).

## Windows

### 1. Install the toolchain (once)

```powershell
powershell -ExecutionPolicy Bypass -File scripts/setup_windows.ps1
```

Installs per-user, without administrator rights, and skips anything already present:

| Tool | Source | Location |
|---|---|---|
| CMake, Ninja | winget (user scope) | `%LOCALAPPDATA%\Microsoft\WinGet\Packages\...` |
| MSYS2 | winget `MSYS2.MSYS2` | `%USERPROFILE%\msys64` |
| GCC 16 | MSYS2 pacman | `%USERPROFILE%\msys64\ucrt64` |

### 2. Build and test

```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1                 # debug
powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1 -Preset windows-gcc-release
powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1 -Clean           # full rebuild
powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1 -WarningsAsErrors
```

The script puts MSYS2 on `PATH` for its own process, configures, builds, runs `ctest`,
and copies the MinGW runtime DLLs next to every executable so they launch from Explorer.
Output goes to `build\<preset>\`.

### Manual build

From a shell whose `PATH` contains `%USERPROFILE%\msys64\ucrt64\bin`, CMake and Ninja:

```powershell
cmake --preset windows-gcc-debug
cmake --build --preset windows-gcc-debug
ctest --preset windows-gcc-debug
```

### Building from WSL

The repository can live in WSL while building with the Windows toolchain:

```bash
./scripts/build_windows_from_wsl.sh
```

It mirrors the source tree to a Windows folder (excluding `build/` and `.git/`) and
runs the Windows build there.

## Presets

| Preset | Use |
|---|---|
| `windows-gcc-debug` | Default development build |
| `windows-gcc-release` | Optimised build for playtesting and performance work |
| `linux-server-release` | Linux only: the dedicated server, `net_client` and the server-side tests |
| `linux-server-sanitize` | Linux only: ASan + UBSan server/test build |
| `linux-server-fuzz` | Linux only: Clang/libFuzzer protocol deserializer target |

## CMake options

| Option | Default | Effect |
|---|---|---|
| `OS_BUILD_TESTS` | `ON` | Build the `os_tests` suite |
| `OS_WARNINGS_AS_ERRORS` | `OFF` | Treat warnings as errors (CI turns it on) |
| `OS_ENABLE_SANITIZERS` | `OFF` | ASan + UBSan on GCC/Clang |
| `OS_ENABLE_CLANG_TIDY` | `OFF` | Run `clang-tidy` during the build |
| `OS_ENABLE_FUZZERS` | `OFF` | Build the Linux Clang/libFuzzer protocol target |

## Running

Run executables from the repository root so `assets/` resolves.

```powershell
.\build\windows-gcc-debug\game\client\openstrike.exe                       # main menu
.\build\windows-gcc-debug\game\client\openstrike.exe --map assets\maps\default.wmap
.\build\windows-gcc-debug\game\client\openstrike.exe --connect 127.0.0.1:27015
.\build\windows-gcc-debug\game\client\openstrike.exe --frames 90           # smoke test, then exit
.\build\windows-gcc-debug\game\client\openstrike.exe --config-dir build\capture-profile --frames 90
.\build\windows-gcc-debug\server\dedicated\openstrike_server.exe --port 27015
.\scripts\run_wrench.cmd                                                    # editor
```

`--map` accepts `.bsp` or `.wmap`; if a `.bsp` is missing the client loads the `.wmap`
source next to it. Fast test match on the server:

```powershell
openstrike_server.exe --port 27015 --freeze-time 0 --round-time 1000 --bomb-timer 10 `
  --round-end-delay 1 --starting-money 5000
```

`--config-dir` selects the directory for both `openstrike.cfg` and `autoexec.cfg`.
Use an empty directory for reproducible captures with default settings. The client
creates the directory and skips migration from the working directory for this run.

**Default controls:** physical WASD (ZQSD on AZERTY — bindings use scancodes), Space
jump, Ctrl crouch, Shift walk, Mouse1 fire, R reload, E plant/defuse, B buy menu,
Tab scoreboard, `~` console. Rebind in Settings or with `bind` (see
[console.md](console.md)).

## Tests

GoogleTest (pinned v1.14.0) sources live in `tests/`, grouped by module. The single
`os_tests` executable runs them all; `ctest` runs it for you, with the source tree as
the working directory so `assets/weapons` is visible. Tests are headless — no GPU or
window is needed.

### Sanitizers and protocol fuzzing

Run the Linux server test suite with AddressSanitizer and UndefinedBehaviorSanitizer:

```bash
cmake --preset linux-server-sanitize
cmake --build --preset linux-server-sanitize
build/linux-server-sanitize/tests/os_tests --gtest_brief=1
```

Build and run the production-protocol libFuzzer target with Clang:

```bash
cmake --preset linux-server-fuzz
cmake --build --preset linux-server-fuzz
build/linux-server-fuzz/tools/fuzz/protocol_fuzzer \
  -runs=10000 -max_len=1400 -timeout=5
```

## Renderer notes

- Open-Strike is Windows-only and renders with Direct3D 11 (feature level 11.0+).
  Shaders live in `engine/shaders/d3d11_mesh.hlsl` and are compiled at startup.
- Presentation uses the flip model (`FLIP_DISCARD`) with tearing allowed when VSync is off,
  and a maximum frame latency of 1 for the lowest input lag.
- The sky is an analytic gradient (blue zenith, hazy horizon, warm glow around the sun) shared
  with distance haze on far surfaces.
- Lighting is tone mapped with a filmic ACES curve; textures use 8x anisotropic filtering and
  optional `<name>_normal.jpg` normal maps.

## Troubleshooting

| Symptom | Fix |
|---|---|
| CMake cannot find `g++` | Use `build_windows.ps1`, or add `%USERPROFILE%\msys64\ucrt64\bin` to `PATH` |
| `CMAKE_CXX_STANDARD 26` unsupported | Upgrade CMake to 3.30 or newer |
| First configure fails offline | It downloads SDL3 and GoogleTest; connect once, later builds are offline |
| Game opens to an empty sky | The map path was wrong; check the log for `Map load failed` |
| Missing `libstdc++-6.dll` | Rebuild with the script, which copies runtime DLLs next to the executables |

## Build targets

| Target | Kind | Description |
|---|---|---|
| `os_core` | lib | Logging, clock, math |
| `os_input` | lib | Platform-free input frames and wish direction |
| `os_sim` | lib | Collision and deterministic movement |
| `os_weapons` | lib | Weapons, recoil, spread, hitscan, damage, penetration |
| `os_game_rules` | lib | Teams, rounds, bomb, economy, buy window |
| `os_game_ui` | lib | HUD and buy menu |
| `os_mapdoc` | lib | Map loading, geometry, glTF, BSP, TrenchBroom import |
| `os_net` | lib | Protocol, UDP, prediction, interpolation, lag compensation |
| `os_server` | lib | Multi-client authoritative game server |
| `os_platform` | lib | SDL3 window, events, raw mouse, native surfaces |
| `os_renderer` | lib | Direct3D 11 renderer |
| `os_imgui` | lib | Dear ImGui with SDL3 + D3D11 backends |
| `os_wrench_core` | lib | Wrench document, brush geometry, compiler, assets |
| `openstrike` | exe | Game client |
| `openstrike_server` | exe | Headless dedicated server |
| `wrench` | exe | Map and weapon editor |
| `openstrike_bsp_compiler` | exe | `.wmap` → OSBSP1 `.bsp` |
| `openstrike_map_compiler` | exe | TrenchBroom `.map` → `.wmap` |
| `openstrike_asset_validator` | exe | Validates maps, models, materials and audio |
| `movement_lab`, `shooting_lab`, `network_simulator`, `net_client` | exe | Developer tools |
| `os_tests` | exe | Test suite |
