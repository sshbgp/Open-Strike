# Development roadmap

Programme tracker for the work that turns Open-Strike into a complete competitive FPS. This file
owns phase status, task state and acceptance gates. It does not replace the subsystem guides:
when a fact belongs to a system, it lives in that system's guide and this file links to it.

| Topic | Authoritative document |
|---|---|
| Module layout, data flow | [architecture.md](architecture.md) |
| Renderer and performance | [performance.md](performance.md) |
| Assets, materials, Blender | [content-pipeline.md](content-pipeline.md) |
| Skeleton, animation, viewmodel | [3d-production-architecture.md](3d-production-architecture.md) |
| Weapons | [weapon-gold-standard.md](weapon-gold-standard.md), [weapon-playbook-for-agents.md](weapon-playbook-for-agents.md) |
| Map formats | [map-format.md](map-format.md) |
| Wrench | [wrench.md](wrench.md) |
| Movement | [movement.md](movement.md) |
| Online play | [online.md](online.md) |
| Steam | [steam-integration.md](steam-integration.md) |
| Testing and build | [building.md](building.md), [coding-conventions.md](coding-conventions.md) |
| Confirmed open gaps | [core-game-roadmap.md](core-game-roadmap.md) |

Status values: `NOT STARTED`, `AUDITING`, `IN PROGRESS`, `BLOCKED`, `IMPLEMENTED`,
`TESTING`, `VERIFIED`, `COMPLETE`. A phase is `COMPLETE` only when every acceptance
criterion below is met with recorded evidence.

## Programme status

| Phase | Name | Status |
|---|---|---|
| 0 | Project foundation and technical baseline | IN PROGRESS |
| 1 | Graphics instrumentation and renderer foundations | IN PROGRESS |
| 2 | Professional character pipeline | NOT STARTED |
| 3 | First-person weapon and animation system | NOT STARTED |
| 4 | Environment rendering and visibility | NOT STARTED |
| 5 | Visual effects and particle system | NOT STARTED |
| 6 | Audio and spatial sound | NOT STARTED |
| 7 | Wrench editor development | NOT STARTED |
| 8 | Map content and competitive level design | NOT STARTED |
| 9 | Gameplay completion and bot intelligence | NOT STARTED |
| 10 | Networking, security, dedicated servers | NOT STARTED |
| 11 | Demos, accounts, online services | NOT STARTED |
| 12 | Steam integration | NOT STARTED |
| 13 | User interface and game experience | NOT STARTED |
| 14 | Performance, compatibility, optimisation | NOT STARTED |
| 15 | Release readiness and QA | NOT STARTED |

Phases 2, 3 and 8 depend on the Phase 1 instrumentation and on each other's asset pipeline.
Phases 4, 7 and 9 depend on Phase 1. Phases 11–12 depend on Phase 10. Phase 14 depends on 1–13.

## Verified baseline (2026-12-08)

Verified with `git`, `wc`, the test binary and the source tree at the time of writing.

| Item | Value | Source |
|---|---|---|
| Branch / HEAD | `main` / `dc89814` "Fix nullable dropped weapon callback checks" | `git log -1` |
| Working tree | User work preserved: 33 modified viewmodel GLBs, renderer/client/UI edits, Blender tools, docs, and new untracked Phase 1 files. No staged changes. | `git status` |
| Code size | 53,297 lines of tracked `.cpp`/`.h` (the uncommitted Phase 1 code is additional) | `git ls-files`, `wc -l` |
| Test inventory | 456 `TEST(` macros across 39 source files | `tests/` |
| Windows tests | 456 passed, 0 failed (81 suites), release build | `ai-test`, 2026-12-08 |
| Linux server tests | 411 passed, 0 failed (68 suites), `linux-server-release` | `os_tests --gtest_brief=1`, 2026-12-08 |
| Engine | Briscard, C++26, Direct3D 11, SDL3 | `engine/` |
| Protocol | v22, UDP, 128 Hz authoritative server | `engine/networking/protocol.h` |
| Weapons | 27 `.osweapon` files plus built-in definitions | `assets/weapons/` |
| Viewmodels | 37 GLBs | `assets/models/viewmodels/` |
| Maps | 1 playable map plus the `render_bench.wmap` renderer scene | `assets/maps/` |
| Material layers | 162 at runtime (29 built-in + 133 discovered); 335 files in the material directory | D3D11 benchmark log, `assets/materials/` |
| Character | 1 procedural mannequin, 27,848 vertices, 50 bones, 41 clips | D3D11 load log |

Corrections to earlier notes: the viewmodel count is 37, the runtime material layer count is now
162, the character has 41 clips, and the Windows suite now contains 456 tests. The old 427-test
figure is historical.

### Graphics runtime baseline (2026-12-08)

Hardware/software: Windows, NVIDIA GeForce RTX 5070, `windows-gcc-release`, 1920×1080,
fullscreen-windowed. This is one RTX 5070 smoke baseline, not a scalable-quality or older-GPU
baseline.

Command:

```powershell
openstrike.exe --benchmark --frames 240 --benchmark-warmup 60 `
  --benchmark-out C:\Users\siR\OpenStrikeBuild\render_bench_verified.json
```

Benchmark mode loads `assets/maps/render_bench.wmap`, freezes input, turns VSync/frame caps/the
perf overlay off, and pins native resolution, 4x MSAA, 4096 shadows, 8x filtering, high shader
detail, HDR, and the 64 MiB hero budget. User config and `autoexec.cfg` run before those pins;
an explicit `--exec` still runs last and can override them for an experiment.

Result: 180 measured frames after 60 warm-up frames; 1650.68 average FPS; 1400.95 1% low;
0.606 ms wall-clock average frame; 0.090 ms CPU; 0.448 ms GPU; 41 draw calls; 110,183 triangles.
Per-pass GPU averages: shadow 0.065 ms, world 0.321 ms, characters 0.025 ms, viewmodel 0.013 ms,
post 0.013 ms, UI 0.011 ms. The report records actual renderer state: 4x MSAA, 1.0 render scale,
4096 shadow map, 526,245,608 texture bytes (501.9 MiB), 47,255,488 mesh bytes (45.1 MiB), 162
material layers, and 24 hero layers. Hero textures loaded as 24 colour + 8 normal slices using
42.7 MiB of the 64 MiB budget.

This is still a smoke scene, not a representative competitive-scene budget: 13 brushes, 16
culling chunks, three props and four targets. It does exercise the world, shadow, character,
viewmodel, post and UI passes. Controlled screenshot capture and a representative map-scale scene
are still required before these numbers become a visual or production performance gate.

### Server runtime baseline (2026-12-08)

`GameServerPerf.TenPlayerTickCost` runs 10 connected players over a 2,000-box collision world at
128 Hz. It excludes 64 warm-up ticks, measures 512 ticks, and builds every recipient's
visibility-filtered snapshot each tick. On the Linux release host: 29.5 µs average simulation,
6.2 µs snapshot generation, 62.2 µs p99 total, 76.9 µs max. The 128 Hz tick budget is 7,812.5 µs;
the test asserts the simulation and total p99 stay below it.

This measures authoritative simulation and snapshot CPU cost, not socket send/receive, production
map visibility, full 5v5 combat, or a dedicated host. The steady-state zero-allocation test remains
`GameServer.WarmTickActionsAndSnapshotViewsDoNotAllocate`.

## Existing systems (verified in source)

- Authoritative 128 Hz simulation, client prediction/reconciliation, lag compensation,
  recipient-specific visibility-filtered snapshots, challenge cookies and rate limits
  (`server/simulation/game_server.*`, `engine/networking/`, protocol v21).
- Movement, collision, shooting, spread/recoil tables, penetration, hitgroups, armour/helmet,
  all grenade types, bomb plant/defuse, economy, MR12 + overtime (`engine/movement`,
  `engine/weapons`, `game/rules`, `server/simulation`).
- Dedicated server on Windows and Linux with systemd deployment (`server/dedicated`,
  `deploy/linux`).
- D3D11 forward renderer: PBR (GGX + ORM), normal maps, parallax, BC7/BC5 material cache,
  MSAA, FSR1-style upscale, ACES/Reinhard tonemap, one directional shadow map, separate
  viewmodel pass (`engine/renderer`, `engine/shaders`).
- Whole-frame CPU and GPU timing behind `r_perf_overlay`, 1% low tracking
  (`engine/core/frame_stats.h`, `game/client/perf_overlay.h`).
- Wrench map/weapon editor with playtest, prefabs, model inspector and Blender round-trip
  (`editor/wrench`).
- Blender asset pipeline, weapon trace gate and asset validator (`tools/blender`,
  `tools/dev/weapon_pipeline.sh`).

## Incomplete systems

| System | State | Evidence |
|---|---|---|
| Bots | Offline nav+A* bots (`game/bots`) and server combat bots (`add_bot(..., combat=true)`) | `game/bots`, `server/simulation/game_server.cpp` |
| Surf / KZ | Physics modes exist, no maps and no menu exposure | `game/client/main_menu.h` |
| Renderer verification | No renderer or shader tests; no recorded GPU baseline before Phase 1 | `tests/` |
| Lighting | Static map lights baked to per-vertex colour, not lightmaps | `game/maps/map_geometry.cpp` |
| Shadows | One 4096 shadow map, no cascades | `engine/renderer/d3d11_renderer.cpp` |
| Particles / smoke | CPU quads and a billboard smoke ball | `game/client/effects.cpp`, `grenades.cpp` |
| Audio | Synth + WAV overrides, no occlusion/HRTF/soundscapes | `engine/audio` |
| Characters | Grey capsule mannequin with 4 flat materials | `tools/blender/build_defaults.py` |
| Viewmodel arms | MPFB arms with a low-detail hand, no glove, no authored per-weapon holds | `tools/blender/fp_arms.py` |
| Weapon content | AK-47 and AWP meet the gold standard; Glock in progress (paused by user) | `docs/weapon-gold-standard.md` |
| Wrench | No material/particle/animgraph/post-FX editor, no VIS or light bake | `docs/wrench.md` |

## Missing systems

Sub-tick input, ladders, demo record/playback, server browser, matchmaking/ranks/leaderboards,
Premier pick-ban, parties, voice chat, anti-cheat beyond authority, stats/achievements, SSAO,
reflections/probes, PVS, occlusion culling, LODs, dynamic point/area lights, lightmaps,
HDR float target + bloom, water, audio occlusion/HRTF, particle definitions/editor,
material/particle/post-FX authoring, workshop/sharing, Steam, localisation, controller support.

## Phase 0 tasks

| # | Task | Status |
|---|---|---|
| 0.1 | Re-audit repository and record verified baseline | VERIFIED |
| 0.2 | Re-run the Windows test suite and record the count | VERIFIED |
| 0.3 | Verify the Linux dedicated-server preset builds and tests | VERIFIED |
| 0.4 | Record documentation drift and fix it | TESTING |
| 0.5 | Create the phase/task tracker (this file) | VERIFIED |
| 0.6 | Establish the graphics benchmark scene and report | TESTING (Phase 1) |
| 0.7 | Establish a gameplay/server benchmark scenario | VERIFIED |
| 0.8 | Establish automated regression checks in CI | NOT STARTED |

## Phase 1 tasks

| # | Task | Status |
|---|---|---|
| 1.1 | Per-pass GPU timestamp instrumentation | VERIFIED |
| 1.2 | Draw-call and triangle counters per pass | VERIFIED |
| 1.3 | Texture/asset memory reporting | VERIFIED |
| 1.4 | 1024 px hero texture path, budgeted and opt-out | VERIFIED |
| 1.5 | Reproducible renderer benchmark with JSON report | VERIFIED |
| 1.6 | Dedicated graphics test scene with fixed camera/lighting | VERIFIED |
| 1.7 | Screenshot capture for controlled visual comparison | IMPLEMENTED |
| 1.8 | Record the baseline and document limitations | VERIFIED |

## Acceptance criteria and test requirements

Every phase inherits these:

- `ai-test` passes; new logic has a unit test that fails without it (`tests/`, GoogleTest).
- Protocol changes bump `kProtocolVersion` and add decode-reject tests.
- Changed files pass `clang-format --dry-run --Werror`; `cppcheck` stays clean; the Linux server
  preset still configures, builds and tests.
- No per-tick heap allocation in the server path (`GameServer.WarmTick...DoNotAllocate`).
- Behaviour changes are recorded in `docs/technical-decisions.md`; subsystem guides are updated
  in the same change.
- A task is not `COMPLETE` on compilation alone; its acceptance check is executed and recorded
  here.

Phase 0 acceptance: Windows and Linux builds pass, the test count is recorded, benchmark scenes
are reproducible, and baseline CPU/GPU/memory/server numbers are written down with the hardware.

Phase 1 acceptance: a repeatable benchmark writes a JSON report; CPU/GPU/memory numbers are
measurable; the 512 px path is unchanged; hero textures are proven with a controlled comparison;
no rendering regression.

## Performance budgets

Targets to validate in Phase 1 and enforce from Phase 4 on. They are budgets, not measured
facts, until the baseline section records real hardware numbers.

| Metric | Budget | Where measured |
|---|---|---|
| Frame CPU time (1080p, release) | ≤ 4.0 ms average | `--benchmark` JSON |
| Frame GPU time (1080p, release) | ≤ 6.9 ms average (144 Hz) | `--benchmark` JSON |
| 1% low FPS | ≥ 0.7 × average FPS | `--benchmark` JSON |
| Resident material memory | ≤ 320 MB, hero ≤ 64 MB | `r_texmem`, JSON |
| Dedicated server tick p99 | ≤ 3.9 ms (50% of 7.81 ms) | server benchmark |
| Steady-state server allocations | 0 in the measured tick | unit test |
| Client start to menu (warm cache) | ≤ 8 s | startup log |
| Map load (default map, warm cache) | ≤ 3 s | `Loaded map` log |

## Known technical risks

1. **No renderer test coverage.** Shader edits are only proven by launching the Windows build;
   CI cannot compile HLSL. Every renderer task must end with a real run.
2. **Texture budget.** 135 layers are resident; raising resolution globally would multiply
   memory. Hero textures must stay manifest-driven and capped.
3. **Content is the visible ceiling.** Two gold-standard weapons and a placeholder character
   dominate perceived quality more than any renderer feature.
4. **Single map.** Visibility, navigation and performance work cannot be judged at scale until a
   second map exists.
5. **64-bone limit.** Do not raise it without measured requirements from the character rig.
6. **Stale documentation.** Several docs carry outdated counts; verify before quoting.

## Session log

### 2026-12-08 — Phase 0 baseline and Phase 1 start

- Re-verified HEAD, branch, working tree, test count and asset counts.
- Found and corrected the material-layer count (135) and viewmodel count (37).
- Started Phase 1 with the instrumentation and hero-texture work.
