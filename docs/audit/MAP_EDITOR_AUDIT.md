# Map system and Wrench audit

Commit `9e085c0`, 2026-12-06.

## 1. Formats and loading

| Item | Status | Evidence |
|---|---|---|
| `.wmap` (JSON source) | IMPLEMENTED AND VERIFIED | `game/maps/wmap_loader.*` [TEST 6], `docs/map-format.md` |
| `.bsp` (OSBSP1, original format with a brush BSP tree) | IMPLEMENTED AND VERIFIED | `game/maps/bsp.*`, `tools/bsp_compiler`, `tools/map_compiler` [TEST map pipeline 28] |
| TrenchBroom `.map` import | IMPLEMENTED | `trenchbroom_import.*` |
| Brushes: AABB and convex (planes), per-face material and alignment | IMPLEMENTED | `docs/architecture.md`; `editor/wrench/brush_geometry.*` [TEST 10] |
| Entities: spawns, bombsites, buy zones, lights, props | IMPLEMENTED (lights not rendered) | `runtime_map` |
| Runtime map validation | IMPLEMENTED | `validate_runtime_map` (logged by the server) |
| Content | **One map**: `assets/maps/default.{wmap,bsp}` (internal name `de_blockout`; 17 brushes, 3+3 spawns, 2 bombsites, 4 props, 2 lights) [RUN server log] | `de_foundry` and `de_greybox_arena` were deleted on 2026-12-06 |

## 2. Wrench capabilities (`editor/wrench`, 7,149 lines; `main.cpp` alone 2,493)

Present [SRC + `docs/wrench.md` + RUN screenshots]:
- 2D and 3D viewports, grid snap;
- block, vertex and clip brush tools;
- entity tools;
- layers, visgroups, outliner, inspector;
- undo/redo (document tests);
- asset browser with import;
- prefabs (copied, not linked);
- Validate Map, compile, Playtest;
- Weapon Maker, Model Inspector, Movement Lab;
- control port automation.

Missing for professional competitive map production:

| Missing | Why it matters |
|---|---|
| Lightmaps / baked AO / light probes (compiler bake step) | Map lights don't render at all today; indoor areas are lit by sun and sky only |
| PVS / portals from the compiler | Needed for occlusion culling **and** anti-wallhack snapshot culling (S-5) |
| Prop collision (`UCX_` hulls → convex brushes) | glTF props are walk-through and shoot-through |
| Navigation mesh bake | Bots online and offline pathing |
| Linked prefabs (instances) | Editing a modular kit piece updates every copy |
| Displacements / terrain, decals, overlays | Visual detail |
| Map gameplay checks: spawn line-of-sight, rotate times, bombsite sizes, buy-zone coverage | Competitive balance checks |
| Texture-browser material assignment with PBR preview per face | Faster texturing |
| Multi-map project and map rotation | Currently a single map |

**Verdict:** Wrench can produce blockouts that play correctly. It cannot yet produce a lit, optimised, release-quality competitive map. Lighting bake, PVS and prop collision are the three blockers.
