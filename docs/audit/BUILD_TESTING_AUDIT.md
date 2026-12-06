# Build, testing and CI audit

Commit `9e085c0`, 2026-12-06.

## 1. Build

| Item | State |
|---|---|
| Language | C++26 (`cxx_std_26`) |
| Compiler | MSYS2 UCRT64 GCC 16.2 (`windows-gcc-debug`, `windows-gcc-release` presets) |
| Generator | CMake 4.4 + Ninja |
| Platform | Windows only (Linux/Vulkan removed 2026-12-05) |
| Dependencies | SDL3 (static), Dear ImGui, glm, nlohmann/json, GoogleTest (pinned, per `NOTICE`) |
| Warnings | `OS_WARNINGS_AS_ERRORS=ON` in CI, including `-Werror=shadow` |
| Local workflow | `ai-build` / `ai-test` sync WSL → `C:\Users\siR\OpenStrikeBuild\src` and build `windows-gcc-release` |

## 2. Tests that were executed for this audit

- `ai-test` on 2026-12-06 at this commit's content: **269/269 passed**.
- CI run **47618476182** (commit `9e085c0`):
  - `windows-msys2` (debug build plus `ctest`): ✓
  - `format` (clang-format 19.1.7): ✓
  - `cppcheck`: ✓
- The previous 3 CI runs failed:
  - formatting drift;
  - one test that depended on the working directory, fixed in `9e085c0`.

## 3. What the 269 tests cover

| Area | Tests | Notes |
|---|---|---|
| Server (`game_server_tests`) | 31 | Handshake, spoofing, buys, plant/defuse, shots, drops |
| Movement | 52 | Strong coverage |
| Map pipeline + wmap + skinned blend | 36 | |
| Match rules | 16 | |
| Wrench document + brush geometry | 26 | Headless core only |
| Console | 15 | |
| Weapons + catalog + combat + drops + grenades | 35 | Grenades: simulation only |
| Protocol | 11 | Round trips and rejections; no fuzzing |
| Networking (prediction against the **lab** server), interpolation, clock, lag compensation, UDP | 21 | |
| Input, bots, audio, HUD layout | 26 | |

## 4. Not covered by any automated test

1. Prediction against the **real `GameServer`** (including player-player collision) under latency, loss and reordering.
2. End-to-end online round: connect → buy → shoot → kill → round end, with two clients and a dedicated server.
3. Renderer, shaders and the viewmodel pass (no image or smoke test).
4. The client main loop (`main.cpp`, 3,904 lines): a `--frames N` smoke test exists, but `ai-test` and CI don't run it (roadmap M9.3).
5. Wrench UI panels: Model Inspector, Weapon Maker, Movement Lab.
6. Asset validation of the real `assets/` tree in CI. The validator executable exists, but CI doesn't run it.
7. Blender scripts. They need Blender, so they can't run in CI without installing it.
8. Performance budgets (frame time, tick time, bandwidth).
9. Protocol fuzzing.
10. The security cases S-1 … S-4 from the networking audit.

## 5. Recommended CI additions (cheap first)

1. Run `openstrike_asset_validator assets` (it must report 0 errors).
2. Run the client headless smoke test (`--frames 300` on the default map) and fail on error logs.
3. Add a `GameServer` + `PredictingClient` integration test with `SimulatedNetwork` (latency, loss) in GoogleTest.
4. Add a protocol fuzz test (fixed seed, 100k iterations).
5. Add a server tick-budget test with 10 simulated clients (M8.2).
