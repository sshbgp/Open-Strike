# Open-Strike core game roadmap

This is the one roadmap for the game. **Gameplay benchmark: CS:GO. Graphics benchmark: CS2.** Open-Strike builds both itself and copies no Valve code or assets. When gameplay and visuals conflict, gameplay wins.

**Status labels:**
- **Tested**: implemented, with automated tests and/or checked in the running game.
- **Partial**: works, but is missing pieces.
- **Placeholder**: stands in for the real thing.
- **Missing**: not implemented.
- **Blocked**: waiting on something else.

"Matches CS:GO" is never claimed without a measurement.

Audit date: 2026-12-05. 235 tests pass. Below, "game" means checked in the running client or server, and "unit" means covered by GoogleTest.

## Audit summary

| Area | Status | Evidence |
|---|---|---|
| Movement: Source-style ground/air acceleration, friction 5.2, stop speed 80, accel 5.5, air accel 12 with 30 u/s wish cap, gravity 800, jump 301.99 u/s, crouch 0.34×, walk 0.52×, step 18, walkable normal 0.7, bhop speed cap 1.1×, fixed 1/128 s step | Tested (unit: 50 movement tests; game) | `engine/movement/movement.h`, `tests/movement/` |
| Counter-strafing / acceleration curves measured against CS:GO numbers | Partial: parameters match the documented cvars; no side-by-side measurement against CS:GO recorded | |
| Collision: boxes, convex brushes, ground plane, hull sweeps, steps, slopes | Tested | `engine/collision/` |
| Client prediction + reconciliation, snapshot interpolation, clock sync | Tested (unit + game: `pred err 0.00` online) | `engine/networking/` |
| Weapons: damage, RPM, magazine/reserve, reload, spread (first shot / per shot / max / recovery), moving, jumping and crouch inaccuracy, recoil pattern + recovery, pellets, penetration, armour, hit groups ×4 | Tested (unit) | `engine/weapons/` |
| Spray patterns | Hand-authored aim-point tables per weapon (rifle, Glock-17, USP-S, shotgun, AWP); `.osweapon` files carry their own | `weapon_catalog.cpp` |
| Weapon switch / draw time | Missing: switching is instant | |
| Hitboxes | Partial: 4 groups on a box/capsule set (`make_player_hitboxes`), not attached to the animated skeleton | `combat.h` |
| Lag compensation (server rewinds hitboxes) | Tested (unit) | `lag_compensation.*` |
| Round flow: warmup, freeze, live, round end, halftime, match end; MR12 first to 13; overtime MR3 | Tested (unit 16) | `game/rules/match.*` |
| Economy: start $800, max $16,000, kill rewards per weapon, loss bonus, plant bonus | Tested (unit) | |
| Bomb plant/defuse, bombsites, buy zones, buy menu | Tested (unit + game offline) | |
| Grenades (HE/flash/smoke) | Partial: client-side and offline only, **not simulated by the server** | `engine/weapons/grenade.*` |
| Scoreboard, kill feed, HUD | Buy menu is the five-column shop. Health and ammo use the team colour. Not viewed in a running frame | `game/ui/` |
| Spectator | Placeholder: free camera only while dead offline | |
| Dedicated server, 128 Hz, rate limiting, packet size checks | Tested (unit + game) | `server/` |
| Handshake against spoofed addresses | **Tested, fixed today**: challenge cookie (protocol v6) | `game_server.cpp`, `SpoofedPacketsCannotClaimSlots` |
| Third-person: skinned mannequin, 12 clips, state machine with cross-fades, weapon socket | Tested (unit + game) | `animation_state_machine.*` |
| First-person: animated rig (draw/idle/fire/reload/reload_empty/inspect), reload stretched to gameplay time; static fallback with procedural motion | Tested for the rifle (unit + game); other weapons still static | `game/maps/viewmodel_animator.*` |
| Renderer: D3D11, forward shading, sun shadow map with PCF, ACES or Reinhard, analytic sky + aerial haze, MSAA, anisotropic filtering, player contrast, normal-map parallax, spatial upscale at FSR 1 scales | Tested (unit rules + shader compile). Not viewed in a running frame | `engine/renderer/` |
| **PBR materials: base colour + normal + ORM (AO/roughness/metal), GGX + environment specular, Blender → game** | **Tested, new today** (unit + game screenshot of the textured rifle) | see Pillar 4 |
| SSAO, bloom, SMAA/TAA, reflections beyond the sky, GI/baked lighting, particles beyond basic effects, LOD, occlusion culling, instancing, BC texture compression, GPU timers | Missing | |
| Bots: movement, aim, smoke/flash awareness | Partial (offline only) | `game/bots/` |

## Pillars and milestones

Priority runs P0 (next) to P3 (later). Each milestone lists what it needs (Needs), the work (Tasks), the checks (Tests), what counts as finished (Done when) and its priority.

### 1. Core movement and physics
**M1.1 Movement reference measurements (P0)**
- Needs: none.
- Tasks: add `tools/movement_lab` scenarios for: time from 0 to 250 u/s; stopping time from 250; counter-strafe time to accurate speed (< 34% of max speed); jump distance standing / running; crouch-jump height; strafe-jump gain per jump.
- Tests: one unit test per scenario, compared against CS:GO reference values.
- Done when: every scenario is within 2% of the reference table in `docs/movement.md`.
- Done (2026-12-06), standing-jump clearance has a documented 1.5 u gap: `tests/movement/movement_measurement_tests.cpp` against the independent model `tools/movement_lab/reference_model.py`.

**M1.2 Surface properties (P2)**
- Tasks: per-material friction (ladders, water and slippery surfaces later).
- Done when: a map material can set friction, with a unit test.

### 2. Shooting and weapon mechanics
**M2.1 Authored spray patterns (P0)**
- Tasks:
  - Store `recoil_pattern` as a list of points in `.osweapon` files, with an editor in Weapon Maker's existing pattern view.
  - The built-in rifle gets a hand-authored 30-shot pattern.
- Tests: the pattern round-trips through the file; the server and the client produce the same view punch for the same shot index.
- Done when: a 30-shot spray of the rifle reproduces its pattern within 0.05° (no random spread).
- Done (2026-12-06): pattern playback rules in `Weapon` (`engine/weapons/weapon.cpp`). Past the last
  sample the final kick repeats (no wrap to shot 1), and the pattern position recovers in proportion
  to the aim, so taps spaced by full recovery always use the first kick and a half-recovered spray
  resumes mid-pattern. Recovery only starts one fire interval after the last shot, so a full
  spray climbs the whole authored path (the old 0.35 s burst reset is gone). The M4A4, Glock-18,
  USP-S, Nova, AWP and Zeus keep hand tables. Every other gun has its own shape in `spray_author.h`,
  stored on the `.osweapon`. Tests: `WeaponCatalog.RifleSprayReproducesTheAuthoredPattern`,
  `WeaponCatalog.EachGunKeepsItsOwnSpray`, `Weapon.RecoilPatternHoldsItsLastKickPastTheEnd`,
  `Weapon.RecoveredAimRestartsThePattern`, `Weapon.PartlyRecoveredAimResumesMidPattern`.

**M2.2 Accurate-speed rule and inaccuracy curves (P0)**
- Tasks: inaccuracy interpolates from standing to running between 34% and 100% of max speed (the CS:GO model), with landing and ladder penalties.
- Tests: unit tests on the curve.
- Status (2026-12-06): **speed curve and landing done. No ladders exist.** Moving inaccuracy is 0 at or below 34% of that weapon's `move_speed`, then linear to `moving_inaccuracy` at max speed. Touchdown adds `jumping_inaccuracy` and fades it over 0.25 s, from the shot's tick in lag-compensation history. Tests: `Weapon.MovingInaccuracyStartsAtAccurateSpeed`, `Weapon.LandingInaccuracyFadesAndDoesNotStackInTheAir`, `ShotSecurity.LandingWidensTheNextShot`.
- Done when: the measured first-shot spread at 0%, 34% and 100% speed matches the weapon data.

**M2.3 Draw / switch / reload timing (P1)**
- Tasks: `deploy_seconds` per weapon on the server; firing is blocked until deployed; quick-switch behaviour.
- Tests: server tests that firing is rejected during deploy.
- Status (2026-12-06): **done.** `WeaponDef::deploy_seconds` (catalog defaults: knife 0.5 s, pistol 0.8 s, rifle/shotgun 1.0 s, sniper 1.25 s; editable in `.osweapon` and the Weapon Maker; part of the catalog hash). `Weapon::deploy` runs on every equip: switch, buy, drop and spawn. It cancels a reload and never shortens a pending wait, so quick-switching cannot skip an AWP bolt cycle. The client's `LocalLoadout` predicts the same draw. Tests: `Weapon.Deploy*`, `Weapon.CatalogDrawTimesByClass`, `LocalLoadout.SwitchPredictsTheServerDrawTime`, `ShotSecurity.SwitchedWeaponCannotFireUntilDrawn`, `ShotSecurity.QuickSwitchDoesNotSkipTheBoltCycle`.
- Done when: switching takes the configured time and the client predicts it.

**M2.4 Skeleton-attached hitboxes (P1)**
- Needs: Pillar 3, M3.1.
- Tasks: hitbox capsules per bone, driven by the server-side animation pose (lower body from the movement state); lag compensation stores the pose.
- Done when: a crouching or jumping target is hit where the model is drawn, within 1 unit.

**M2.5 Server-side grenades (P0)**
- Tasks: reuse `engine/weapons/grenade.*` on the server; add throw and snapshot packets; HE damage, flash and smoke on the server; bots read the server's smokes.
- Tests: networked throw/detonate tests.
- Done when: grenades work online, and the server decides damage and blindness.

### 3. Player models and animations
**M3.1 Animated first-person viewmodel (core done 2026-12-05)**: runtime animator, GPU-skinned viewmodel pass, rifle rig with 6 clips, validators. Remaining:
- Needs: the Blender add-on (done).
- Tasks:
  - Skinned arms with clips `idle draw fire reload reload_empty inspect`, driven by the client's weapon state. Visual only: animation timing never gates gameplay.
  - Export through the add-on's new type `viewmodel_rig`.
- Tests: validator checks the clips; state-machine unit tests.
- Done when: the rifle plays draw, fire and reload in game, synced to the server's reload time.

**M3.2 Third-person upper/lower body split (P1)**
- Tasks: lower body follows movement (with strafe directions); upper body follows aim pitch and weapon actions.
- Done when: running while reloading shows both.

**M3.3 Character variants and LODs (P2)**
- Tasks: several meshes share one skeleton and clip set; `_LOD1` / `_LOD2` meshes inside the GLB.

### 4. Rendering and graphics
**M4.1 PBR material pipeline (done 2026-12-05)**
- Per material: `<key>.png` (base colour), `<key>_normal.png` (DirectX convention), `<key>_orm.png` (glTF packing).
- The shader uses GGX distribution, Smith visibility, Schlick Fresnel, and environment specular from the analytic sky (Karis' fit), with AO applied to indirect light.
- Defaults without maps are a rough non-metal (the old look).
- The Blender add-on writes all three maps from a textured Principled BSDF on export.
- Verified: the rifle in game; frame rate unchanged (about 1,780 FPS before and after at 1600×900).

**M4.2 Texture quality (P0)**
- Tasks:
  - BC7 / BC5 compression (offline in the add-on or validator, using a CC0/MIT encoder or a home-made one);
  - 1024 px material option;
  - correct sRGB handling (base colour stored as sRGB, maps as linear).
- Done when: VRAM per layer is 4× lower and textures have no visible banding.

**M4.3 Post-processing chain (P1)**
- Tasks: an HDR render target, bloom, SSAO (GTAO), SMAA or TAA (choose by input-latency cost) and a sharpen pass, each with a quality setting.
- Tests: a GPU timestamp overlay (`r_perf_overlay`, see [performance.md](performance.md)).
- Done when: each pass costs ≤ 0.3 ms at 1080p on the dev GPU and can be turned off.

**M4.4 Lighting (P1)**
- Tasks: cascaded shadow maps (2–3 cascades); point lights from the map, forward+ or a clustered light list; baked lightmaps/AO for static geometry (a Wrench bake step).
- Done when: indoor areas are lit by map lights and shadows stay sharp at 10–40 m.

**M4.5 Reflections (P2)**: box-projected cubemap probes placed in Wrench.

**M4.6 Effects (P1)**: particle system with GPU sprites (sparks, dust, muzzle smoke); volumetric smoke grenade (a voxel volume, also used for gameplay sightlines on the server); bullet-hole decals.

**M4.7 Scale (P2)**: instancing for props, frustum + occlusion culling (portals/PVS from the compiler), LOD selection.

### 5. Maps and environment production
- **M5.1 (P1):** the first competitive map, built from modular prefab pieces with a PBR material set.
- **M5.2 (P1):** `UCX_` collision hulls for Blender props, turned into convex brushes by the compiler.
- **M5.3 (P2):** nav-mesh baking (for bots), spectator camera entities, map bounds.

### 6. Competitive gameplay systems
- **M6.1 (P1):** spectator mode online (first person / free / overview) for dead players and spectators.
- **M6.2 (P1):** full competitive buy menu restyle, plus a scoreboard with money, K/D/A, ADR and MVP.
- **M6.3 (P2):** demo recording (server snapshot stream) and playback.

### 7. Multiplayer and networking
- **M7.1 (P0, done):** challenge-cookie handshake (protocol v6).
- **M7.2 (P0):** Linux dedicated server build plus Docker/systemd for the VPS (see `docs/online.md`).
- **M7.3 (P1):** sub-tick input timestamps (shots and movement keys stamped within the tick, applied by the server).
- **M7.4 (P1):** server browser via a small master server.
- **M7.5 (P2):** delta-compressed snapshots and bandwidth measurement (target < 64 KB/s per client at 128 Hz with 10 players).

### 8. Performance and optimization
- **M8.1 (P0):** frame-time budget: CPU and GPU frame time for 10 players on the default map; p99 below 4 ms (250+ FPS) on the dev machine. Tracked by `--frames` benchmark runs, with results in `docs/performance.md`.
- **M8.2 (P1):** server tick budget: 10 players at 128 Hz under 2 ms per tick, checked by `network_simulator` in CI.

### 9. Bots and testing
- **M9.1 (P1):** bots online (driven by the server).
- **M9.2 (P2):** nav-mesh pathing (needs M5.3).
- **M9.3 (P1):** automated in-game smoke test: start a session headless for N frames and check it exits with no errors (already possible with `--frames`; wire it into `ai-test`).

### 10. Steam integration and distribution (postponed)
Plan: `docs/steam-integration.md`. Nothing in that plan is built until Pillars 1–3 reach their P0/P1 milestones. Packaging (zip/installer) is P2.

## Implementation order (next sessions)

1. M2.5 Server-side grenades.
2. M2.1 / M2.2 Spray patterns and inaccuracy curves.
3. M1.1 Movement measurements.
4. M7.2 Linux server.
5. M4.2 Texture compression and sRGB.
6. M3.1 Animated viewmodel.
7. M4.3 Post-processing.

Gameplay and graphics alternate.
