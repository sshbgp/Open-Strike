# Open-Strike master development roadmap

Based on [MASTER_TECHNICAL_AUDIT.md](MASTER_TECHNICAL_AUDIT.md) (commit `9e085c0`, 2026-12-06). It keeps the milestone ids of [core-game-roadmap.md](core-game-roadmap.md) (M x.y) and re-orders them by dependency.

**Why the order differs from the suggested 1–10 stages:**
- Shot security and server/client agreement come first. Every later gameplay feature (grenades, the bomb, new weapons) adds packets to the same shot and inventory paths. Fixing the trust model after adding them would mean redoing them.
- Content production (Stages 5–7) runs in parallel once the server-side gameplay contracts are stable.

Priorities:
- **P0:** critical security, correctness or architectural blocker.
- **P1:** essential gameplay and multiplayer.
- **P2:** production and content.
- **P3:** polish.

## Stage 1: Trustworthy shooting and netcode correctness (P0/P1)

> **Progress, 2026-12-06** (commit `c298553`, CI passed; then an uncommitted follow-up the same day. **Stage 1 is not complete.** Checklist in [report §9](implementation/STAGE_1_SHOT_SECURITY.md). Linux `linux-server-release`: `os_tests` 319/319. Windows `ai-test` was not run for the follow-up.)
>
> **Done:**
> - item 1 (server seed);
> - item 2 (server scope with 0.1 s scope-in);
> - item 3 (server eye origin, non-finite rejection, shots resolved at their input tick);
> - item 4 (tick rate, weapon-catalog hash, and map fingerprint in the welcome; protocol v12);
> - item 5 (other players' boxes in prediction);
> - item 6 (catch-up only while inputs applied are behind ticks simulated; a gap holds the last wish and does not double-step the late command);
> - item 7 (tick-lateness histogram; Windows asks for a 1 ms timer). The five-minute p99 measurement is still open;
> - item 8 (no per-tick world copy: about 220 → about 30 µs per tick);
> - item 9 (convex bullet tracing, after `5078c6d`);
> - enemy money hidden;
> - inputs no longer sent before the welcome;
> - randomized protocol fuzz (`ShotSecurity.FuzzedPacketsDoNotCrashOrChangeState`);
> - `PredictingClient` against `GameServer` through `SimulatedNetwork` at 0/50/100 ms and 2% loss, prediction error under 0.1 while walking into another player.
>
> **Still open in Stage 1:**
> - the five-minute two-client runtime, including the tick-lateness p99 under 1 ms;
> - per-client position culling: **deferred to Stage 7** (needs PVS), not a Stage 1 blocker.
>
> A command that fills a hole within 4 ticks is inserted in order (`RejectsDuplicatesAndOutOfOrderCommands`). A duplicate or an older tick is still rejected. 100 legitimate glock shots are accepted and 100 shots with each forged field (origin, direction length, direction pitch, weapon id) are rejected (`LegitimateShotsAreAcceptedAndForgedFieldsAreRejected`). Linux `os_tests` 347/347. Windows `ai-test` was not run.

**Objectives:** the server, not the client, decides every random and state-dependent part of a shot. Prediction matches the real server.

**Work:**
1. Server-derived spread seed (F-1).
2. Zoom in `InputCommand` and server scope state (F-2).
3. Server eye origin; reject non-finite shot vectors (F-3).
4. `ServerWelcome` carries the tick rate, weapon-catalog hash and map hash; the client refuses a mismatch (F-4, F-5).
5. Predictor includes other players' boxes (F-4).
6. Input queue depth control (F-11).
7. High-resolution server timer plus a tick-time histogram (F-10).
8. Static world no longer copied per tick (F-9).
9. Bullets traced against convex brush planes (F-8).

**Dependencies:** none.

**Deliverables:** protocol v10, updated `docs/online.md` and `architecture.md`.

**Automated tests:**
- seed independence from `sequence`;
- `scoped=true` ignored without zoom;
- NaN shot rejected;
- hash mismatch refused;
- `GameServer` + `PredictingClient` integration through `SimulatedNetwork` at 0/50/100 ms and 2% loss, with prediction error under 0.1 unit when walking into another player;
- ramp penetration test;
- protocol fuzz test.

**Runtime tests:**
- two clients plus a dedicated server on localhost;
- the tick histogram p99 is under 1 ms late.

**Done when:** all of the above pass in `ai-test` and CI, and a 5-minute two-client session shows prediction error ≈ 0 and no rejected legitimate shots.

## Stage 2: Competitive match completeness (P1)

**Objectives:** a full bomb-defusal round is playable online.

**Work, in dependency order:**
1. ~~Bomb entity: carrier in the snapshot, dropped on death or timeout, pick-up, drop key.~~ Done 2026-12-06, protocol v13. Linux `os_tests` 324/324. Plant and defuse are still instant.
2. ~~Timed plant (hold use, 3.125 s, cancel on move or release).~~ Done 2026-12-06, protocol v14. Linux `os_tests` 325/325. Defuse is still instant.
3. ~~Timed defuse (10 s, 5 s with a kit) and a defuse-kit purchase.~~ Done 2026-12-06, protocol v15. Linux `os_tests` 327/327. The kit is not dropped for a teammate to pick up.
4. ~~Weapon deploy time (M2.3).~~ Done 2026-12-06; see `core-game-roadmap.md` M2.3.
5. ~~Kevlar-only versus Kevlar+helmet.~~ Done 2026-12-06, protocol v16. Linux `os_tests` 329/329. Kevlar is $650. Kevlar + helmet is $1000, or $350 to add the helmet.
6. ~~Team and spectate packet; server spectator state; spectator HUD (M6.1).~~ Done 2026-12-06, protocol v17. Linux `os_tests` 330/330. First person, free camera and overview. A dropped spectator slot on the map is still open.
7. ~~Disconnect packet.~~ Done 2026-12-06, protocol v18. Linux `os_tests` 333/333. A living player drops the bomb and both guns. An emptied live team loses. The 10 s timeout still does not end the round.
8. ~~Offline mode runs `game::Match` with bots (F-13), so competitive play works offline.~~ Done 2026-12-06. `start_mode competitive` hosts a local server. Objective bots plant and defuse. They do not shoot. The Windows client was not compiled here.

**Dependencies:** Stage 1 (inventory and packet path).

**Automated tests:**
- server tests for each rule: plant cancelled by movement, defuse time with and without a kit, bomb dropped on carrier death, firing blocked during deploy.

**Runtime tests:** a scripted full round through the control port with two clients.

**Done when:** a round can be won by plant + explosion, defuse, elimination and time, online and offline.

## Stage 3: Server grenades and utility (P1), M2.5

> **Progress, 2026-12-06** (started early at the owner's request; Stage 1 still has open items):
> - **Implemented and tested:** items 1, 2, 4 and the HE/flash part of 3 (`GrenadeServer.*`, `GrenadeProtocol.*` in `tests/networking/grenade_server_tests.cpp`). A runtime run with the dedicated server and two `net_client`s (`--throw-tick`) bought, threw and damaged both players through the server.
> - **Implemented:** a throw delayed 50 ms on `SimulatedNetwork` is not applied early, then damages the other player (`GrenadeServer.ThrowThroughSimulatedNetworkDamagesTheOtherPlayer`). Molotov, incendiary and decoy are on the server (protocol v19). Smoke blocks bot sight and flashbangs.
> - **Not tested in the game client by a person:** the online throw, buy cards and rendering in `game/client` are built but not manually played.

**Work:**
1. `throw_request` (the server uses its own eye position and view).
2. Grenade entities and detonations in snapshots.
3. ~~HE damage, per-player flash strength, smoke volumes on the server (blocking bot vision).~~ Done 2026-12-06. A bloomed smoke blocks bot sight and flashbangs. Bullets and HE still pass through. The cloud blocks from 0.6 s after it pops until the last 1.5 s.
4. Grenade purchases and inventory (at most 4, one per type).
5. ~~Then molotov / incendiary (fire area, damage over time, extinguished by smoke) and decoy.~~ Done 2026-12-06, protocol v19. Linux `os_tests` 341/341. Fire ignores armor. A smoke puts the patch out, including one that pops the same tick. A decoy turns an idle objective bot that can see it. Offline practice still does not apply molotov damage locally.

**Dependencies:** Stages 1 and 2 (inventory, purchases).

**Tests:**
- server tests: throw → bounce → detonate damage;
- flash behind a wall gives 0;
- smoke blocks bot line of sight;
- ~~a networked throw test through `SimulatedNetwork`.~~ Done 2026-12-06. A 50 ms delay holds the throw, then the other player takes damage.

**Done when:** all six grenade types work online with the server deciding damage and blindness.

## Stage 4: Weapon system and roster (P1/P2)

**Work:**
1. ~~Authored spray patterns plus a Weapon Maker pattern editor (M2.1).~~ Done 2026-12-06. Each catalog gun has its own spray. The M4A4, Glock-18, USP-S, Nova, AWP and Zeus stay as hand tables. The other guns use `spray_author.h` and the pattern is stored in the `.osweapon` file. Weapon Maker already plots and edits the pattern.
2. ~~Accurate-speed inaccuracy curve (M2.2).~~ Done 2026-12-06. Moving inaccuracy is 0 until 34% of the weapon's max speed, then linear. Landing adds the airborne penalty and fades it over 0.25 s. There is no ladder, so there is no ladder penalty.
3. Skeleton-attached hitboxes driven by the server pose (M2.4; needs the Stage 5 skeleton).
4. Per-weapon sounds (sample-based, with the synthesized sounds kept as fallback). A synthesized `shot_<id>` clip is generated for every catalog gun, and `assets/audio/shot_<id>.wav` replaces it. Category clips remain the fallback. `shot_smg.wav`, `shot_lmg.wav` and `shot_zeus.wav` are authored samples. The other guns still use the synth. The synth is not in the Linux server suite. The Windows client compiled, and those wavs were not played.
5. ~~Roster expansion with one template per category: pistols, SMGs, rifles, snipers, shotguns, machine guns, Zeus.~~ The competitive side split is in the catalog (decision 27). The Zeus is equipment, both teams, $200, one charge, 160-unit range, and it is not dropped.
6. ~~Remove orphan assets; make the AK-47 and the Default Rifle distinct, or retire one.~~ The rifles are distinct as of 2026-12-06. AK-47 is attackers only (36 damage, 600 rpm, $2700). The defender carbine is the M4A4 (`rifle`, 33 damage, 666 rpm, $3100). The generic `pistol`, `sniper` and `knife` glbs are gone. Character clips still use the hold types `pistol`, `sniper` and `knife`.

**Dependencies:** Stage 1 (catalog hash), part of Stage 5.

**Tests:**
- pattern round-trip;
- server and client give the same punch per shot index;
- curve tests;
- one catalog test per new weapon;
- validator clip and socket rules per category.

**Done when:** every catalog weapon has an authored pattern, a dedicated sound, a viewmodel rig and a world model, and passes the validator.

## Stage 5: Characters, viewmodels and animation (P2)

**Work:**
1. Team character variants on the shared skeleton (M3.3), at least 2 per side.
2. Upper/lower body split (M3.2).
3. Third-person throw, plant and defuse clips.
4. Viewmodel grenade and bomb rigs.
5. Holster and dry-fire for all guns.
6. Glove models.
7. Animation events (shell eject, sounds).
8. Bone hitboxes (shared with Stage 4).

**Done when:** every first- and third-person action in the character audit's coverage tables has a clip, and the validator enforces it.

## Stage 6: Asset production pipeline (P2)

**Work:**
1. Fix the WSL/mirror split (single source or a sync-back step).
2. Asset manifest with hashes.
3. BC7/BC5 texture compression and sRGB correctness (M4.2).
4. `UCX_` prop collision → convex brushes (M5.2).
5. LOD export.
6. Modular prop and weapon part generators.
7. Run the validator in CI.

## Stage 7: Maps and Wrench (P2)

**Work:**
1. Point lights in the renderer.
2. Lightmap/AO bake in the compiler (M4.4).
3. PVS / portals (also feeds the Stage 1 follow-up: anti-wallhack snapshot culling, F-12).
4. Nav-mesh bake (M5.3) → bots online (M9.1).
5. Linked prefabs.
6. Competitive map checks.
7. The first competitive map (M5.1).

## Stage 8: Audio, UI and presentation (P2/P3)

**Work:**
1. Audio occlusion and elevation cues; surface footsteps.
2. ~~Restyle the HUD and buy menu to the CS2 layout (five columns, team-coloured vitals).~~ Pause uses the same amber as the menu. Settings was already that sheet. Not viewed in a running frame.
3. Match results, scoreboard statistics (ADR, MVP).
4. Post-processing chain (M4.3) and particles and decals (M4.6).

## Stage 9: Performance (P1 instrumentation, P2 optimisation)

Instrumentation is needed from Stage 1 onward:
1. CPU scoped timers.
2. GPU timestamps.
3. `--benchmark` frame-time report.
4. Server tick histogram and bandwidth counters.
5. A 10-client load test in CI (M8.1, M8.2).

Then optimise:
1. delta snapshots (M7.5);
2. instancing, occlusion culling and LOD (M4.7);
3. shader cache.

**Done when:** budgets are measured and enforced in CI. There are no FPS promises without measurements.

## Stage 10: Server operations and release (P3)

**Work:**
1. Server config file, RCON and admin commands, map rotation.
2. Crash dumps.
3. Metrics.
4. Decide Linux versus Windows server hosting (restate the decision in the docs).
5. Steam integration (`docs/steam-integration.md`).

## Top 20 tasks

| # | Task | Priority | Stage |
|---|---|---|---|
| 1 | ~~Server-derived spread seed~~ (done, `c298553`) | P0 | 1 |
| 2 | ~~Server-side scope state~~ (done) | P0 | 1 |
| 3 | ~~Shot origin from the server eye; reject non-finite vectors~~ (done) | P1 | 1 |
| 4 | ~~Welcome carries tick rate, catalog hash and map hash~~ (done, protocol v12) | P1 | 1 |
| 5 | ~~`GameServer` + `PredictingClient` at 0/50/100 ms and 2% loss~~ (done on Linux). ~~Forged-field shot batch~~ (done, Linux `os_tests`) | P1 | 1 |
| 6 | ~~Player boxes in prediction~~ (done) | P1 | 1 |
| 7 | ~~Bullet tracing against convex brushes~~ (done, `5078c6d`) | P1 | 1 |
| 8 | Tick histogram and Windows 1 ms timer (done). Five-minute p99 under 1 ms not measured | P1 | 1/9 |
| 9 | ~~Remove the per-tick collision-world copy~~ (done) | P1 | 1 |
| 10 | ~~Input queue depth control~~ (done). A command that fills a hole within 4 ticks is kept | P1 | 1 |
| 11 | ~~Bomb entity (carry, drop, pick up)~~ (done, protocol v13) | P1 | 2 |
| 12 | Timed plant and timed defuse done (protocol v15). A dropped kit on the ground is still open | P1 | 2 |
| 13 | ~~Weapon deploy time~~ (done) | P1 | 2 |
| 14 | ~~Offline competitive mode on `game::Match`~~ (done, local server + objective bots) | P1 | 2 |
| 15 | ~~Server-side grenades~~ (protocol v19, including a delayed throw through `SimulatedNetwork`) | P1 | 3 |
| 16 | ~~Authored spray patterns plus pattern editor~~ (done) | P1 | 4 |
| 17 | Client smoke test and asset validator in CI | P1 | 9/6 |
| 18 | Per-client snapshot filtering (enemy money done; positions need PVS) | P2 | 1/7 |
| 19 | Point lights plus lightmap bake | P2 | 7 |
| 20 | Team character variants | P2 | 5 |

## First feature to implement

**A recorded shot for every gun.** Sprays are per gun now (decision 13). `shot_smg.wav`, `shot_lmg.wav` and `shot_zeus.wav` are authored samples. The other guns still use the synth. The five-minute two-client p99 is still unmeasured. The new meshes are original blockouts, not finished sculpts.

## Test commands

```bash
ai-test                       # build windows-gcc-release + run os_tests.exe (all must pass)
ai-build                      # build only
# asset validation (Windows mirror):
/mnt/c/Users/siR/OpenStrikeBuild/src/build/windows-gcc-release/tools/asset_validator/openstrike_asset_validator.exe assets
# runtime: dedicated server + game with the control port
openstrike_server.exe --port 27115 --map assets/maps/default.bsp --freeze-time 0
python3 tools/briscard/briscard_ctl.py launch game --map default
python3 tools/briscard/briscard_ctl.py game state
# CI equivalent (Windows, MSYS2):
cmake --preset windows-gcc-debug -DOS_WARNINGS_AS_ERRORS=ON && cmake --build --preset windows-gcc-debug && ctest --preset windows-gcc-debug
```
