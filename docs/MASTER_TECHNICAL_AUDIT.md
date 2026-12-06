# Open-Strike master technical audit

- **Repository:** `main` @ `9e085c0386e1aadfd2b954db5872ad8c225b705c`, clean working tree, 2026-12-06.
- **Scope:** read-only investigation of the engine (Briscard), game, server, Wrench, tools, assets, tests and CI. No source, asset, config or existing doc was changed. Only `docs/audit/*`, this file and `docs/MASTER_DEVELOPMENT_ROADMAP.md` were added.

Detail files:
- [Engine](audit/ENGINE_AUDIT.md)
- [Gameplay](audit/GAMEPLAY_AUDIT.md)
- [Weapons](audit/WEAPON_AUDIT.md)
- [Characters and animation](audit/CHARACTER_ANIMATION_AUDIT.md)
- [Asset pipeline](audit/ASSET_PIPELINE_AUDIT.md)
- [Networking and security](audit/NETWORKING_SECURITY_AUDIT.md)
- [Maps and Wrench](audit/MAP_EDITOR_AUDIT.md)
- [UI and audio](audit/UI_AUDIO_AUDIT.md)
- [Performance](audit/PERFORMANCE_AUDIT.md)
- [Build and testing](audit/BUILD_TESTING_AUDIT.md)

> **Update 2026-12-06 (Stage 1 implemented in `c298553`; CI passed; not tested with real players):**
> - **Fixed:** F-1, F-2, F-3, F-4 (tick rate and spread-size consistency), F-5 (weapon catalog; map hash still open), F-9, and part of F-12 (enemy money).
> - **F-8 fixed** after `5078c6d` (convex and slope bullet tracing, `ConvexBullets.*`).
> - **Root cause found and fixed** for the connect-time part of F-11.
> - **Still open at that commit:** F-4 (player boxes in prediction), F-5 (map hash), F-10 (measurement), F-11 (jitter), F-12 (positions; deferred to Stage 7).
>
> **Update later 2026-12-06 (uncommitted; Linux server suite 319/319; Windows `ai-test` not run):**
> - **F-5 map hash:** welcome carries `collision_fingerprint` (protocol v12). A mismatch is refused.
> - **F-4 player boxes:** `PredictingClient` steps against other players' hulls from the latest snapshot. Walking into a stationary player stays within 0.1 unit at 0/50/100 ms and 2% loss (`ShotSecurity.PredictionMatchesWhileWalkingIntoAnotherPlayer`).
> - **F-11 catch-up:** one extra input only while `inputs_applied + 1 < ticks_simulated`. A gap holds `last_input` and a late command at or below `covered_client_tick` does not move again. A burst before the first wish drains to at most one queued command. Reordered commands are still rejected.
> - **F-10 measurement:** `TickHistogram` plus, on Windows, `timeBeginPeriod(1)`. The dedicated-server stats line logs tick lateness p99 and max. A five-minute p99 under 1 ms has not been measured.
> - **Fuzz:** `ShotSecurity.FuzzedPacketsDoNotCrashOrChangeState` (100,000 random packets plus one-byte mutations). Invalid packets do not change session state.
> - **Still open:** F-12 positions (Stage 7), reorder under jitter, the forged-field shot batch, and the five-minute two-client runtime.
>
> **Update later 2026-12-06 (uncommitted; Linux server suite 324/324; Windows `ai-test` not run):**
> - **Bomb entity (F-7, carry/drop/pick-up only):** the carrier is in the snapshot, death and timeout drop the bomb at the body, another terrorist picks it up inside 48 units, and G drops it when the knife is out. Protocol v13. A timeout does not end the round.
> - **Plant hold (protocol v14):** 3.125 s of use, still, on a bombsite (CS2's 200 ticks at 64 Hz). Movement or release resets it. A `plant_request` cannot finish it.
> - **Defuse hold (protocol v15):** 10 s, or 5 s with a $400 kit (CT only, kept on survival, cleared on death, not dropped). A `defuse_request` cannot finish it.
> - **Kevlar versus helmet (protocol v16):** kevlar is $650 and does not cover the head. Kevlar + helmet is $1000, or $350 when kevlar is already worn. A broken vest removes the helmet.
> - **Spectate (protocol v17):** `team_request` joins a team or spectator. Dead players follow a living teammate. The client has first person, free camera and overview.
> - **Disconnect and offline competitive (protocol v18):** `disconnect` removes the player immediately and can end a live round. `start_mode competitive` hosts the same server locally. Objective bots plant and defuse; they do not shoot.
> - **Smoke sight:** a bloomed smoke blocks `bot_can_see` and flashbangs. Bullets and HE pass through. Objective bots still walk and plant; they do not turn toward a goal they cannot see. Linux `os_tests` 335/335. Windows `ai-test` not run. The game client was not compiled here.
> - **Molotov, incendiary and decoy (protocol v19):** fire lasts 7 s, ignores armor, and a smoke puts it out. A decoy turns an idle objective bot that can see it. Linux `os_tests` 341/341. Windows `ai-test` not run. The game client was not compiled here.
> - **Roster:** the AK-47 is attackers only. The built-in rifle is the Defender Rifle and is defenders only, with different damage, rate, price and first-shot spread. Compact SMG and Squad Gun are catalog templates on the rifle mesh. Linux `os_tests` 348/348. Windows `ai-test` not run. The game client was not compiled here. Per-weapon `shot_<id>` synth clips are not in the Linux suite.
> - **Zeus (protocol v20):** equipment slot, both teams, $200, one charge, 160-unit range, not dropped. A shot at 50 units hits; a shot at 400 units misses. Linux `os_tests` 349/349. Windows `ai-test` not run. The game client was not compiled here.
> - **SMG and Squad Gun meshes:** each has its own world mesh and viewmodel rig. `shot_smg.wav` and `shot_lmg.wav` are authored samples. Linux `os_tests` 350/350. Windows `ai-test` not run. The game client was not compiled here, so those wavs were not played. The Zeus has its own short pronged mesh and `shot_zeus.wav`.
> - **Windows release:** `windows-gcc-release` compiled the client and `ctest` passed 393/393, with the source tree as the working directory so file weapons load. Linux `os_tests` stayed 350/350. The new shot wavs were not played.
> - **Reorder, spread and the shot batch:** a command that fills a hole within 4 ticks is inserted. Moving inaccuracy is 0 until 34% of the weapon's max speed. Landing adds the airborne penalty and fades it over 0.25 s; there is no ladder. A throw delayed 50 ms on `SimulatedNetwork` damages the other player only after the delay. 100 legitimate shots are accepted and forged origin, direction and weapon id are rejected. Linux `os_tests` 347/347. Windows `ai-test` not run. The game client was not compiled here. The five-minute two-client p99 is still unmeasured.
> - Checklist: [STAGE_1_SHOT_SECURITY.md §8–9](implementation/STAGE_1_SHOT_SECURITY.md).
>
> Evidence: [implementation/STAGE_1_TEST_REPORT.md](implementation/STAGE_1_TEST_REPORT.md). The findings below are kept as written at `9e085c0`; the status table in section 3 is updated.

## How evidence is labelled

| Label | Meaning |
|---|---|
| [DOC] | Claimed by documentation |
| [SRC] | Read in source code (path:line given) |
| [TEST] | Covered by a test that was **executed**: 269/269 locally on 2026-12-06 and in CI run 47618476182 |
| [RUN] | Observed in a running program: today's 12 s dedicated-server run, the asset validator run, and control-port checks from earlier today |
| [UNVERIFIED] | Not checked |

What was **not** executed: a multi-client online match, bandwidth and frame-time benchmarks, packet-loss runs, Blender scripts in CI.

## 1. Executive summary

Open-Strike is a real, working, server-authoritative FPS foundation. It is not a prototype shell.
- **Movement** is complete and well tested (52 tests).
- **Weapons, rules and the dedicated server** are mostly in place.
- **Competitive rounds and economy** exist online.
- **The rendering and asset pipeline** produce textured, animated weapons end to end.

The gap to a competitive game is concentrated in four places:

1. **Shot security:** the server trusts the client's spread seed and scope flag, and allows a 3 m shot-origin offset.
2. **Missing match mechanics:** grenades are not on the server; plant and defuse are instant; there is no bomb entity, defuse kit, deploy time or spectator.
3. **Content breadth:** 8 of about 40 roster roles, one map, one character model, no recorded sounds, procedural animations and generic recoil.
4. **Production infrastructure:** no lighting bake, PVS, prop collision, benchmarks or end-to-end network tests.

## 2. Architecture (actual)

```
SDL3 platform ─ input ─┐
                       ├─ client (game/client/main.cpp, 3,904 lines)
D3D11 renderer ────────┤     • offline: own rules for DM/TDM/duel/practice (no game::Match)
SDL3 audio (synth) ────┤     • online: PredictingClient + SnapshotInterpolator ── UDP ──┐
ImGui UI ──────────────┘                                                                 │
                                                                                         ▼
                                   openstrike_server ── GameServer (128 Hz) ── Match (rules/economy/bomb)
                                                         ├─ MovementSimulator + CollisionWorld (brushes)
                                                         ├─ Weapon / resolve_shot / LagCompensation
                                                         └─ DroppedWeapons
Wrench editor ── os_wrench_core (document, brushes, compiler) ── .wmap → .bsp
Blender (headless scripts / live bridge) ── GLB + PBR PNG ── assets/ ── validator / Model Inspector / hot reload
```

Assessment:
- The library split (`os_core`, `os_sim`, `os_weapons`, `os_net`, `os_game_rules` with no graphics dependencies) is sound for a competitive FPS and lets the server run headless.
- The weak points are the monolithic client `main.cpp`, offline play bypassing `game::Match`, and positional weapon ids with no content handshake.

## 3. Status by system

| System | Status | Key evidence | Detail |
|---|---|---|---|
| Fixed 128 Hz simulation (client and server) | 1 VERIFIED (average) / 8 pacing | Server 128 ticks/s [RUN]. Tick-lateness histogram is logged; Windows uses a 1 ms timer. Five-minute p99 not measured | Engine §3 |
| Movement and collision | 1 VERIFIED | 52 tests | Gameplay §1 |
| Client prediction and reconciliation | 1 VERIFIED in tests | Follows the server tick rate. Other players' hulls are in the prediction step. Walking into a player stays within 0.1 unit at 0/50/100 ms and 2% loss (Linux). Reorder under jitter is still rejected | Gameplay §1 |
| Shooting (fire rate, ammo, damage, lag compensation) | 1 VERIFIED | `handle_shot` | Gameplay §2 |
| Shot validation | 2 IMPLEMENTED BUT NOT RUNTIME VERIFIED online (Stage 1; unit, loopback and local process tests pass) | Server seed, server scope, server eye origin, ordered actions | [Stage 1](implementation/STAGE_1_SHOT_SECURITY.md) |
| Recoil | Authored | hand-authored aim-point tables per weapon (2026-12-06) | Gameplay §3 |
| Hitboxes | 3 PARTIAL | Stacked boxes, not skeletal | Gameplay §2 |
| Bullet penetration geometry | 8 NEEDS REFACTORING | Uses brush bounding boxes | Engine §5 |
| Match flow, MR12, overtime, economy | 1 VERIFIED | 16 tests | Gameplay §4 |
| Bomb plant/defuse | 3 PARTIAL | Carried, dropped, picked up. Plant is 3.125 s. Defuse is 10 s, or 5 s with a kit (protocol v15). The kit is not dropped | Gameplay §4 |
| Grenades | 1 VERIFIED on the server (all six types, protocol v19) | HE, flash, smoke, molotov, incendiary, decoy. Offline practice still applies only HE and flash locally | Gameplay §5 |
| Weapon catalog | 3 PARTIAL | Positional ids. Welcome carries the catalog hash and the map fingerprint (since protocol v12; current protocol is v20); a mismatch is refused | Weapons |
| Weapon drop/pickup | 1 VERIFIED | Tests + online run | Weapons |
| Weapon switch/deploy time | 6 MISSING | 0 references | Gameplay §2 |
| Weapon Maker | 3 PARTIAL | No pattern editor or asset binding | Weapons §4 |
| Third-person character | 3 PARTIAL | 1 model, 41 clips, no team variants, no IK | Characters |
| First-person viewmodels | 2 IMPLEMENTED (procedural clips) | 11 rigs | Characters |
| Blender → game pipeline (weapons) | 1 VERIFIED | Scripts + validator + hot reload | Pipeline |
| Character/prop pipeline | 3 PARTIAL | Not scripted; no prop collision or LOD | Pipeline |
| Renderer core (PBR, shadows, MSAA, skinning) | 1 VERIFIED | Screenshots | Engine §4 |
| Point lights, post-processing, occlusion culling, LOD, BC textures | 5/6 MISSING | | Engine §4 |
| Maps / Wrench | 3 PARTIAL | Blockout-ready; no bake, PVS or prop collision; 1 map | Maps |
| Audio | 3 PARTIAL | Synthesized only; no occlusion | UI/Audio |
| HUD/menus | 2/3 | New menu; other screens in the old style; no spectator or results screens | UI/Audio |
| Dedicated server operations | 3 PARTIAL | No config file, RCON or metrics | Network §6 |
| Bots | 3 PARTIAL | Offline only | Gameplay §6 |
| Offline competitive mode | 6 MISSING | Client never uses `game::Match` | Engine §2 |
| Build/CI | 1 VERIFIED | CI green at `9e085c0` | Build |
| Performance instrumentation | 6 MISSING | No GPU timers, tick histogram or benchmark | Performance |

## 4. Critical findings (detailed)

**F-1 (P0) Client-chosen spread seed.**
- Where: `server/simulation/game_server.cpp:647` (`fire_context.rng_seed = shot.sequence`).
- Problem: `shot.sequence` comes from the client and is not validated, so the client controls where the server's spread puts each bullet.
- Fix: a server-side seed, `hash(secret, player_id, weapon shots_fired, server_tick)`.
- Test: the same shot with different sequence numbers gives the same server direction.

**F-2 (P0) Trusted scope flag.**
- Where: `game_server.cpp:646`.
- Problem: the no-scope penalty (`weapon.cpp:122-124`) can be bypassed.
- Fix: send the zoom button in `InputCommand`; the server tracks scope state and scope-in time.

**F-3 (P1) Shot origin.**
- Where: `game_server.cpp:18, 632`.
- Problem: a 128-unit tolerance, and NaN passes.
- Fix: use the server's rewound eye position, and reject non-finite vectors in `deserialize_shot_request`.

**F-4 (P1) Prediction and server disagree.**
- Problem:
  - the server collides players with each other (`:844`), the predictor does not (`predicting_client.cpp:69`);
  - client and server spread seeds differ (`main.cpp:2739` versus `:647`);
  - the client tick is fixed at 1/128 while the server tick is configurable (`server/dedicated/main.cpp:70`).
- Fix: add player boxes to prediction, put the server-derived seed in the snapshot (or show cosmetic-only client spread), and send the tick rate in the welcome.

**F-5 (P1) No content handshake.**
- Problem: weapon ids are catalog indices from local files (`weapon_catalog.cpp:151-175`), and nothing checks that the client and server match.
- Fix: add catalog, map and tick-rate fields to `ServerWelcome` and refuse on mismatch.

**F-6 (P1) Grenades are client-only.**
- Problem: `protocol.h:20-36` has no grenade packet.
- Fix: reuse `engine/weapons/grenade.*` on the server (roadmap M2.5).

**F-7 (P1) Instant plant and defuse, and no bomb entity.**
- Where: `match.cpp` `plant_bomb` / `defuse_bomb`; the carrier is lost on death.

**F-8 (P1) Bullets use brush bounding boxes.**
- Where: `server/dedicated/main.cpp:194-198`.
- Problem: slanted brushes block bullets in empty space.
- Fix: ray against the convex planes, as collision already does.

**F-9 (P1) Per-tick collision-world copy.**
- Where: `game_server.cpp:844`.

**F-10 (P1) Server tick pacing.**
- Problem: no high-resolution timer (`server/dedicated/main.cpp:301`).

**F-11 (P1) Input queue up to 64 commands.**
- Where: `:539`.
- Problem: latency can persist after bursts or clock drift.

**F-12 (P2) Every player's money and position goes to everyone.**
- Where: `build_snapshot`.
- Problem: wallhack and economy information leak.

**F-13 (P2) Offline play bypasses `game::Match`.**
- Problem: there is no offline competitive mode, and the same rules are duplicated by hand.
- Addressed 2026-12-06 for competitive: `start_mode competitive` hosts `GameServer` on localhost, so the round rules are the server's. Deathmatch, duel and the aim range still use the local bot loop. Objective bots plant and defuse; they do not shoot.

**F-14 (P2) `game/client/main.cpp` is 3,904 lines.**

**F-15 (P2) Docs drift.**
- `architecture.md` says protocol 8 (the code is at 9).
- `online.md`, `steam-integration.md` and roadmap M7.2 plan a Linux server against the Windows-only decision of 2026-12-05.

**F-16 (P2) Orphan and leftover assets.**
- The generic `pistol`, `sniper` and `knife` GLBs were removed. Catalog ids are the meshes.
- `ak47.glb` carries 9 `Armature.003|…` clips.
- The AK-47 and "Default Rifle" have identical stats.

## 5. Coverage snapshots

- **Weapons:** 11 catalog guns (2 pistols, 2 rifles, 1 SMG, 1 shotgun, 1 machine gun, 1 sniper, 2 knives, 1 Zeus).
  - The SMG, the machine gun and the Zeus have their own meshes.
  - 6 grenade types on the server (protocol v19). Offline practice still damages with HE and flash only.
  - Defuse kit is buy item 253. The Zeus is the equipment slot (protocol v20) and is not dropped.
  - Synthesized `shot_<id>` clips exist. `shot_smg.wav`, `shot_lmg.wav` and `shot_zeus.wav` are authored samples. The other guns have no wav yet.
  - Details: [WEAPON_AUDIT](audit/WEAPON_AUDIT.md).
- **Characters:** 1 model for both teams, 41 third-person clips. Missing: plant, defuse, throw, team variants, IK, skeletal hitboxes.
- **Viewmodels:** 11 rigs. Only the AK has holster, dry-fire and idle variations. No grenade or bomb viewmodels. Gloves are colours only.

## 6. Documentation consistency

| Doc | Claim | Reality |
|---|---|---|
| `architecture.md:72` | "protocol version 8" | v9 (`protocol.h:17`) |
| `architecture.md:73` | Server simulates "at the same fixed tick" | Only when the server runs at its default `--tick 128`; nothing enforces it |
| `core-game-roadmap.md:23` | Prediction "Tested" | Tested against the lab server, not `GameServer` |
| `core-game-roadmap.md:35` | "Dedicated server, 128 Hz … Tested" | Average rate true; pacing not measured |
| `online.md:13`, `steam-integration.md:47-64`, roadmap M7.2 | Linux server build | Contradicts the Windows-only decision; needs an explicit decision (a Windows server is fine for a VPS running Windows) |
| `core-game-roadmap.md:38` | "other weapons still static" | Outdated: all 11 viewmodels are rigged now |

The existing `core-game-roadmap.md` is accurate on most other points and remains the milestone reference. `MASTER_DEVELOPMENT_ROADMAP.md` re-orders it using this audit.
