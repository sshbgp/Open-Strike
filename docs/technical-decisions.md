# Technical decisions

Short record of decisions that shape the code. Add an entry when a change alters one of these; do not reverse one silently.

Format: **Decision** - reason - where it lives.

1. **Own engine (Briscard), no Unreal/Unity/Godot.** Full control of the simulation, netcode and file formats. `engine/`, `docs/architecture.md`.
2. **Windows only, Direct3D 11, SDL3 for window/input/audio.** One target platform keeps the renderer small. WSL is used only to edit and sync. `engine/renderer`, `engine/platform`, `docs/building.md`.
3. **GCC (MSYS2 UCRT64) + CMake + Ninja presets.** `CMakePresets.json`, `scripts/build_windows*.{sh,ps1}`.
4. **Server-authoritative 128 Hz simulation.** `tick_seconds = 1.0 / 128.0` in `server/simulation/game_server.h`; the dedicated server takes `--tick` (default 128) in `server/dedicated/main.cpp`.
5. **Deterministic, headless gameplay code.** Movement, weapons and rules run identically on client (prediction) and server; rendering never owns gameplay state. `docs/architecture.md`.
6. **Client prediction + server reconciliation, interpolation and lag compensation** in `engine/networking`; the server rewinds player history to the shot's input tick (`history_.rewind` in `game_server.cpp`).
7. **Server decides every random and state-dependent part of a shot** (seed, scope, eye origin, active weapon). Client values are only compared and rejected on mismatch. `docs/implementation/STAGE_1_SHOT_SECURITY.md`.
8. **Protocol is versioned; handshake checks tick rate and weapon-catalog hash** (map hash still open). `engine/networking`, roadmap Stage 1.
9. **GoogleTest suite `os_tests` must pass before a change is done.** `tests/`, `ai-test`.
10. **Design target is CS:GO/CS2 feel; no Valve code or assets, and CS 1.6 / CS:Source are not design references.** `AGENTS.md`, `NOTICE`.
11. **Bullets trace the real brush shape** (planes for convex and slope brushes, AABB for box brushes); movement and bullets share the same plane data. `maps::combat_wall`, `ray_vs_convex`.
12. **Grenades are server-simulated (protocol v11).** The client sends `ThrowRequest` (type, view direction, lob flag, input tick); the server checks inventory, life, round phase and throw cooldown, throws from its own eye and velocity at that input tick, steps the grenade with the shared `step_grenade`, and decides HE damage, flash strength per player and smoke lifetime. Snapshots carry grenade positions and states, each player's grenade counts (own team only), and a flash serial and strength. The client only renders and plays sounds; offline play keeps the local `GrenadeSystem`. Holding a grenade is not modelled on the server; instead a throw blocks gun fire for `kThrowRecoverySeconds`. `engine/weapons/grenade.h`, `server/simulation/game_server.cpp`.
13. **Recoil is a hand-authored aim-point table per weapon, played by shared `Weapon` code.** Recovery starts one fire interval after the last shot; the pattern position shrinks with the recovered aim and restarts after a settled 0.25 s pause (1 s backstop). Pattern values are in the weapon-catalog hash, so a client with different recoil is refused at connect. `engine/weapons/weapon.cpp`, `engine/weapons/weapon_catalog.cpp`.
14. **The dedicated server also builds on Linux (server only, for hosting).** The game, Wrench and tools stay Windows-only (D3D11). On non-Windows, CMake builds only the headless libraries, `openstrike_server` and its tests, and the server runs as a systemd service (`deploy/linux/`). Decided by the user on 2026-12-06 for their VPS. `CMakeLists.txt`, `CMakePresets.json` (`linux-server-release`), `docs/linux-server.md`.
15. **The server drains input backlogs.** It runs one queued input per tick, plus one extra while more than 2 are queued and the player has command credit (gains 1 per tick, max 16, each input costs 1). A late packet followed by a burst therefore no longer leaves a permanent input delay, and a client sending inputs too fast still averages one per tick (no speed hack). `GameServer::tick`, `ClientSession::command_credit`.

## 1. Source-style FOV and viewmodel space (2026-12-06)

- `fov`, `viewmodel_fov` and weapon `zoom_fov` are horizontal degrees on a 4:3 screen; wider
  screens see more at the sides (hor+). `fov 90` is 73.74 deg vertical, 106.26 deg horizontal at 16:9,
  the CS:GO/CS2 convention (community measurements, e.g. mouse-sensitivity.com, Steam forums).
  They were fed to the projection as vertical FOV before, so the world was ~122 deg wide at 16:9.
- Defaults are CS2's Classic values (68 / 2.5 0 -1.5), right-handed; offset limits x -2.5..2.5,
  y/z -2..2 (totalcsgo.com, csdb.gg command pages).
- Viewmodel offsets are world units (+x right, +y forward, +z up) like Source; presets
  `viewmodel_presetpos` 1 Desktop (60 / 1 1 -1), 2 Couch (54 / 0 0 -1.5, not verified), 3 Classic
  (68 / 2.5 0 -1.5). Authored rigs get a base placement (pistols/knives vs long guns) tuned by eye.
- The first-person muzzle flash is positioned from the posed gun vertices of the rig (same palette
  blend as the skinning shader) and mapped from the viewmodel lens to the world lens, so it sits
  on the barrel tip. Code: `game/client/impacts.{h,cpp}`.
