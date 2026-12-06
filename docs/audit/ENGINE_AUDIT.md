# Engine audit (Briscard)

Audit of commit `9e085c0` (branch `main`), 2026-12-06. Part of [MASTER_TECHNICAL_AUDIT.md](../MASTER_TECHNICAL_AUDIT.md).

Evidence labels used in every audit file:

- **[DOC]**: a documentation claim.
- **[SRC]**: read in the source code (path:line).
- **[TEST]**: covered by a GoogleTest that was executed (269/269 passed locally on 2026-12-06, and in CI run 47618476182).
- **[RUN]**: observed in a running executable.
- **[UNVERIFIED]**: an assumption that was not checked.

## 1. Size and layout

| Module | Files | Lines |
|---|---|---|
| `engine/` | 62 | 10,828 |
| `game/` | 51 | 14,429 |
| `server/` | 3 | 1,496 |
| `editor/` | 39 | 8,135 |
| `tools/` (C++) | 7 | 837 |
| `tests/` | 25 | 5,904 (269 tests) |

## 2. Library dependency map [SRC: `*/CMakeLists.txt`]

```
os_core ──┬─ os_input
          ├─ os_sim (movement + collision) ──┬─ os_weapons (+ nlohmann_json) ── os_game_bots
          │                                  └─ os_net (+ ws2_32)
          ├─ os_game_rules (Match: rounds, economy, bomb)
          ├─ os_mapdoc (.wmap/.bsp/glTF/asset validation, + json)
          ├─ os_audio (SDL3)
          └─ os_platform (SDL3)        os_imgui (SDL3, d3d11) ── os_game_ui
os_renderer (d3d11, dxgi)

openstrike (client)   = audio net mapdoc game_ui game_bots renderer platform weapons sim input core
openstrike_server     = os_server(game_rules net weapons sim core) + mapdoc
wrench                = os_wrench_core(mapdoc weapons core) + renderer/imgui/net
os_tests              = audio bots wrench_core mapdoc game_rules server net weapons sim input
```

The headless rule in `docs/architecture.md` holds [SRC]: the server links no renderer, window or audio code.

**Finding E-1 (NEEDS REFACTORING):** the client does not link `os_game_rules` [SRC: `game/client/CMakeLists.txt`].
- Offline modes (deathmatch, team deathmatch, duel, practice) are hand-written in `game/client/main.cpp` and never use `game::Match`.
- So rounds, economy, the bomb, halftime and overtime exist **only online**. Offline "Play" is not the competitive game.

## 3. Application lifecycle and main loop

| Item | Status | Evidence |
|---|---|---|
| Client fixed-step simulation | IMPLEMENTED AND VERIFIED | `game/client/main.cpp:2344-2507`: accumulator with `rules.fixed_dt = 1/128` (line 290). [TEST] movement tests; [RUN] earlier sessions. |
| Frame limiter | IMPLEMENTED BUT NOT RUNTIME VERIFIED | `fps_max` (default 400) and `fps_max_ui` (144) via `SDL_DelayPrecise` (`main.cpp:2227-2245`). Frame pacing has not been measured. |
| Server fixed-step loop | IMPLEMENTED AND VERIFIED (average rate) | `server/dedicated/main.cpp:221-301`: accumulator, at most 8 ticks per wake-up, then `sleep_for(1 ms)`. [RUN] 12 s idle run: 128, 129, 128, 130, 130, 129, 130, 130, 129, 128, 128 ticks per one-second log line. |
| Server tick pacing | NEEDS REFACTORING | No `timeBeginPeriod` or waitable timer anywhere in the repo [SRC grep]. On Windows, `sleep_for(1ms)` can sleep 1–15.6 ms. The log timestamps drift 10–14 ms per second [RUN], so ticks are probably delivered in bursts of 1–2. Per-tick jitter was **not measured** [UNVERIFIED]. |
| Threads | Single-threaded game logic (client and server); SDL audio runs on its own callback thread | `engine/audio/audio.cpp:25-37` [SRC] |
| Entity/component system | COMPLETELY MISSING (by design) | Players are `ClientSession` structs (`server/simulation/game_server.h`); bots are `Bot` structs. There is no entity system. This is adequate for 10 players, but every new object type (grenade, bomb entity, props) is added by hand. |
| `main.cpp` size | NEEDS REFACTORING | `game/client/main.cpp` is **3,904 lines**: session control, prediction glue, offline rules, grenades, drops, HUD wiring and rendering all live in one function body. `docs/architecture.md` already describes the `draw_<screen>(Context&)` split; only the screens have been moved out. |
| Logging | IMPLEMENTED | `engine/core` log with levels; the server logs stats once per second. |
| Configuration | IMPLEMENTED | Console cvars plus archive flag, saved to `%APPDATA%/open-strike/Open-Strike/openstrike.cfg`. Known caveat: `--exec` values are persisted to the user config. |
| Error handling | PARTIAL | Load failures log and continue; there are no crash dumps or crash handler [SRC grep: no `MiniDumpWriteDump`]. |
| Automation | IMPLEMENTED AND VERIFIED | `engine/networking/control_server.*`, game `--control` on 27900, Wrench on 27901, localhost only. [TEST] `ControlServer.*`; [RUN]. |

## 4. Renderer (`engine/renderer/d3d11_renderer.cpp`, 1,852 lines; `engine/shaders/d3d11_mesh.hlsl`, 305 lines)

| Feature | Status | Evidence |
|---|---|---|
| API | D3D11, forward renderer | `renderer.h:113-153` |
| PBR (base, normal, ORM; GGX, Smith, Schlick; sky-based environment specular) | IMPLEMENTED AND VERIFIED | `d3d11_mesh.hlsl`; [RUN] textured AK, AWP and USP-S in game (2026-12-06 screenshots) |
| Materials | IMPLEMENTED | One `Texture2DArray` of every layer in `assets/materials/` (`material_layers.h:27-97`), about 1.4 MB per 512 px layer. **Risk:** every material is resident at once; the layer count has a cap. |
| Texture compression (BC) | COMPLETELY MISSING | Documented as missing (`core-game-roadmap.md` M4.2) |
| sRGB correctness | UNVERIFIED | Listed in roadmap M4.2 as a task |
| Sun shadows | IMPLEMENTED | One 4,096² shadow map with PCF and slope bias (`d3d11_renderer.cpp:558-662, 917, 1201-1227`). There are no cascades, so shadows are soft far away. |
| Point / spot lights | DOCUMENTED BUT NOT IMPLEMENTED | `.wmap` lights load (`runtime_map.lights`), but the renderer has no light list [SRC grep: 0 hits]. |
| Tone mapping | IMPLEMENTED | ACES fit (`d3d11_mesh.hlsl:189`) |
| Post-processing | PARTIAL | Only a menu backdrop blur (`ps_down`, `ps_blur_h/v`, `ps_composite`, `d3d11_renderer.cpp:139-157`). No bloom, SSAO, TAA or SMAA. |
| Anti-aliasing | IMPLEMENTED | MSAA 1/2/4/8 |
| Frustum culling | IMPLEMENTED | Per world chunk (`visible_against_frustum`, `:180, 1309`) |
| Occlusion culling, PVS, instancing, LOD | COMPLETELY MISSING | [SRC grep] |
| GPU skinning | IMPLEMENTED AND VERIFIED | Characters, viewmodels (`set_skinned_players`, `set_viewmodel_joints`) |
| Viewmodel pass | IMPLEMENTED AND VERIFIED | A separate projection with its own depth handling, so the gun never clips into walls [RUN] |
| GPU timing / profiling | COMPLETELY MISSING | No timestamp queries |
| Shaders | Compiled at startup from HLSL source | A startup cost on every launch; no shader cache [SRC] |

Performance risks:
- No instancing, so each prop is its own draw.
- All materials stay resident.
- Startup compiles all shaders.
- No GPU timers, so a GPU bottleneck cannot be measured.

The only recorded number is about 1,780 FPS at 1600×900 on the dev machine [DOC: `core-game-roadmap.md` M4.1]. Today's screenshot showed 465 FPS at 2.15 ms, but the frame cap was set to 400–500, so it is not a benchmark.

## 5. Collision and physics (`engine/collision/collision.*`)

| Item | Status | Evidence |
|---|---|---|
| Static AABB boxes, slopes, convex brushes (plane lists) | IMPLEMENTED AND VERIFIED | `collision.h:37-72`; [TEST] movement tests (52) |
| Swept hull movement with iterative substeps for convex brushes | IMPLEMENTED AND VERIFIED | `collision.h:33-34` |
| Mesh (triangle) collision | COMPLETELY MISSING | glTF props in maps have no collision unless brushes are placed (roadmap M5.2 `UCX_` hulls) |
| Bullet geometry | NEEDS REFACTORING | The server builds bullet walls from **`brush.box` (the bounding box)** of every brush (`server/dedicated/main.cpp:194-198`). Players collide with the real convex shape, but bullets stop at its bounding box: a slanted ramp or a diagonal wall blocks bullets in empty air. |
| Player-vs-player collision | IMPLEMENTED on the server, **not in prediction** | `game_server.cpp:844` adds other players as boxes; `engine/networking/predicting_client.cpp:69-72` replays with the static world only. Body-blocking a teammate therefore always causes a prediction correction. |
| Per-tick world copy | NEEDS REFACTORING (performance) | `game_server.cpp:844` `CollisionWorld move_world = world_;` copies **all** brushes, slopes and convex plane lists **per player per tick**: 10 players × 128 Hz = 1,280 heap copies of the whole map per second. Fix: keep the static world const and pass a small dynamic-obstacle list. |
| Determinism | IMPLEMENTED for the same binary | Float maths with a fixed dt and the same code on client and server. Cross-compiler and cross-CPU determinism is not required or verified. |
| Rigid-body physics | PLACEHOLDER | Ragdoll (`game/maps/ragdoll.*`) and grenade bounces are custom; there is no general physics engine. That is fine for this genre. |
