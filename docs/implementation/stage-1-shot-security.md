# Stage 1: server-authoritative shooting

- **Origin:** implemented on 2026-12-06 in commit `c298553`; that historical CI run passed format, Windows build/tests, and cppcheck.
- **Status:** the original shooting-security work and listed automated follow-ups are implemented; live multiplayer and performance checks remain open in §9.
- **Protocol:** the work began in v10, with the map fingerprint added in v12. This record was last current at v21, which added recipient-specific visibility flags; the protocol is now v22. Older clients and servers are rejected by version checks.
- **Related:** current protocol and server-authority choices are recorded in [architecture.md](../architecture.md). Test cases live in `tests/networking/`; historical results are in [stage-1-test-report.md](stage-1-test-report.md).

## 1. Original vulnerabilities and root causes

| ID | Vulnerability (v9) | Root cause |
|---|---|---|
| F-1 | The client chose the spread: `fire_context.rng_seed = shot.sequence` | The only per-shot number the server had was the client's packet counter |
| F-2 | Scope was trusted: `fire_context.scoped = shot.scoped` | The server had no scope state; scope was a per-shot client claim |
| F-3 | A bullet started at the client's origin if it was within 128 units of the server eye; NaN passed (`NaN > 128` is false) | The origin came from the packet; the tolerance check was the only guard |
| F-3b | Shots were resolved on arrival, against the server's *current* position | Inputs are queued and simulated one per tick, so on arrival the server state lagged the tick the client fired on |
| F-4 | Client predicted at 1/128 s whatever `--tick` the server ran | `ServerWelcome` had no tick rate |
| F-5 | No check that client and server have the same weapons | Weapon ids are catalog indices built from local `assets/weapons/*.osweapon` |
| F-9 | Whole collision world copied per player per tick | Other players were added to a copy of the map |
| F-11 (connect) | Every client joined with a permanent 1–3 tick input delay | Inputs sent before the welcome were re-sent in the first batches, stacking 2–4 commands in a one-per-tick queue that never drains |
| F-12 (money) | Every client received every enemy's money | One snapshot for everybody |

## 2. How shooting works now

```
client: input tick T (movement + zoom flag) ──► server queue ──► tick: simulate input T,
client: shot {sequence, client_tick=T, view direction, predicted eye, weapon id}       record history,
        ──► arrival: replay / tick-range checks ──► session.actions (FIFO with reload/select/drop)
                                                     │ waits until input T has been simulated
                                                     ▼
                       handle_shot: alive + live round → direction → weapon id → server eye at T
                       (origin tamper check) → scope state at T → server seed → try_fire
                       (rate/ammo/reload) → lag-compensated resolve from the server eye
```

### Origin (`game_server.cpp` `handle_shot`)

- The bullet starts at **the server's eye position for the shot's input tick**: `history_.rewind(shooter, server_tick_for(T))`, plus `eye_height(state)`, so crouching is handled.
- The eye is inside the server-validated player hull. Map collision keeps that hull out of walls, so the origin can never be behind a wall or around a corner.
- The client's origin is used only as a tamper check. A finite value is required by the deserializer, and the server rejects anything more than 64 units from its eye.
- Honest clients predict the same position, so they lose nothing.

Why this is correct rather than "just use the eye":
- Weapons have no muzzle offset in gameplay; the v9 server also traced from the eye. There is no muzzle-obstruction rule to preserve.
- The only open question was **which tick's eye**. Resolving the shot after its own input tick has been simulated gives exactly the position the client fired from, including movement in the same tick.

### Ordering (`PendingAction`, `process_actions`)

- Shots are queued and resolved in `tick()`, after all players have moved and been recorded, once `last_processed_client_tick >= shot.client_tick`.
- Reload, weapon select and drop requests go into the same FIFO queue. "Fire, then reload" and "fire, then switch" therefore happen in the client's order (test `ShotThenSwitchKeepsClientOrder`).
- Buy, plant and defuse are still handled on arrival. They do not interact with a pending shot.

### Randomness

- Seed = `shot_secret ^ player_id·K1 ^ shots_accepted·K2`, passed to the existing `Weapon::try_fire`, which also mixes in its own shot counter.
- `shot_secret` is random per server process, or `GameServerConfig::shot_seed_secret` for reproducible tests and debugging. It is never sent.
- The counter advances only on **accepted** shots. Rejected shots consume nothing: `try_fire` returns before changing any state.
- Nothing in the packet affects the seed (tests: `ClientSequenceDoesNotChangeSpread`, `ServerSecretDecidesSpreadReproducibly`).
- Fire modes: the catalog has only RPM-limited fire (no semi/burst fields exist). Every weapon is limited by `next_fire_time` on server time, so two shots on the same tick are refused.

### Scope

- The client sends the scope it wants as `InputCommand::zoom` (input flag bit 3) on every input. `ShotRequest::scoped` no longer exists.
- When the server simulates an input it sets `session.scoped` (`apply_zoom_input`), but only if the player is alive, holds a weapon with a zoom FOV and is not reloading.
- The scope ends on release, weapon switch, drop, reload, death and respawn (`reset_scope`).
- **Scope-in time:** a shot is scoped only after the scope has been held for `kScopeInSeconds` = 0.1 s, counted in client input ticks (`scope_settled`, `engine/weapons/scope.h`).
- **One scoped shot per scope:** after a scoped shot the zoom must be released and pressed again (`last_scoped_shot_tick`, `scope_needs_release`).
- The state is recorded per input tick (`scope_history`). A shot is judged by the scope **on its own tick**, not by later inputs that were simulated before it was resolved. An earlier draft did the latter and turned every legitimate scoped AWP shot into a no-scope shot, because the client leaves the scope right after firing. The test caught it.
- The client applies the same `scope_settled` rule to its local, cosmetic accuracy, so the predicted spread size matches the server's.

### Validation (rejections increment `shots_rejected` and never consume ammo)

| Check | Where |
|---|---|
| Wrong protocol version, truncated packet, trailing bytes, non-finite origin or direction | `deserialize_shot_request` (packet never parsed) |
| Replay: `sequence` not greater than the last one | arrival |
| `client_tick` more than 16 ticks ahead of the newest input, or more than 256 behind the newest simulated input | arrival |
| More than 32 queued actions | arrival |
| Shot whose input never arrives (256 ticks) | `process_actions` |
| Round not live, shooter dead | `handle_shot` |
| Direction length outside 0.5–2, or steeper than the 89° pitch clamp | `handle_shot` |
| `weapon_id` ≠ server active weapon | `handle_shot` |
| Client origin more than 64 units from the server eye | `handle_shot` |
| Fire rate, empty magazine, reloading | `Weapon::try_fire` (server time) |
| Invalid select slot (> 2 at parse; empty slot at run) | parser / `handle_select_weapon` |

## 3. Client prediction and reconciliation

- **Movement:** unchanged (prediction plus replay of unacknowledged inputs). The client now predicts at the server's rate from `ServerWelcome::tick_rate`: `PredictingClient::set_tick_seconds`, and `rules.fixed_dt` in `main.cpp`.
- **Inputs before the welcome:** predicted but not sent, so no stale inputs queue up on the server.
- **Shots:**
  - The client still fires instantly: tracer, sound, recoil, viewmodel, ammo counter.
  - Its spread is **cosmetic**, from a local seed.
  - The server's damage result is the only one that counts, and it reaches the client as health, kills and ammo in snapshots.
  - The client cannot know the server's spread. That is deliberate: if it could, a cheat could pre-compensate aim ("no-spread").
  - Consequence: a tracer can show a slightly different spread from the server's. The spread *size* matches, because both sides use the same `try_fire` inputs and the same scope rule; only the random offset within it differs.
- **Weapon state:** the client mirrors the server's inventory, ammo and reload flag from snapshots (unchanged).
- **Tick rate:** the client predicts at the welcome's rate.
- **Weapon catalog:** `ServerWelcome::catalog_hash` must equal the client's `weapon_catalog_hash()`. Otherwise the client stops, sets `incompatible()`, and logs "server has different weapon data".

## 4. What clients receive

| Data | Own team | Opponents |
|---|---|---|
| Position, velocity, aim, health, armour, alive, weapon ids, ammo/reserve, reloading | full state | full state only when visible; otherwise coarse position/velocity and active weapon/magazine only while audible, or cleared when not audible |
| Scoreboard and death identity | sent | retained |
| Money | sent | **`kMoneyHidden` (-1)**; the scoreboard shows "-" |

The original implementation serialized one snapshot per team. Protocol v21 now builds one
visibility-filtered snapshot per recipient; full enemy state is gated by sampled wall/smoke line
of sight, and hidden audible enemies carry only quantized movement plus the weapon/ammo fields
needed for positional audio.

Remaining disclosure:
- **Compiled PVS is still missing.** The current runtime line-of-sight test does not cull renderer chunks and is not precomputed by the map compiler.
- **Audible enemies retain coarse position/velocity and active weapon/magazine count** within the shared 4,500-unit gunshot range. This preserves spatial footstep/shot audio while avoiding exact hidden coordinates.

## 5. Files changed

| File | Change |
|---|---|
| `engine/networking/protocol.{h,cpp}` | v10 shooting validation and zoom input; later welcome/catalog/map checks and v21 visibility flags; `kMoneyHidden`; `ByteReader::finite_vec3` |
| `server/simulation/game_server.{h,cpp}` | Shot secret, `PendingAction` queue, `process_actions`, `apply_zoom_input`, `scope_history`, `server_tick_for`, `handle_shot`, recipient-specific snapshots, welcome fields, no per-tick world copy |
| `engine/collision/collision.h` | `truncate_boxes` (remove temporary obstacles, keep capacity) |
| `engine/weapons/scope.h` | `kScopeInSeconds`, `scope_in_ticks`, `scope_settled` (shared by client and server) |
| `engine/weapons/weapon_catalog.{h,cpp}` | `weapon_catalog_hash()` |
| `engine/networking/network_client.{h,cpp}`, `predicting_client.{h,cpp}` | Zoom input, weapon id in shots, welcome checks, server tick rate, no inputs before the welcome |
| `game/client/main.cpp` | Sends zoom and weapon id, scope-in rule for local accuracy, prediction at the server rate, catalog hash, incompatibility log |
| `game/ui/hud.cpp` | Hidden money shows "-" |
| `server/dedicated/main.cpp` | Stats line: shots received/accepted/rejected and input queue depth |
| `tools/net_client/main.cpp` | New `send_shot` signature |
| `tests/…` | New `shot_security_tests.cpp` (27 tests: 24 `ShotSecurity`, 2 `ShotSecurityLoopback`, 1 `GameServerPerf`); updated server and protocol tests |

## 6. Performance

- **Server tick, 10 players, 2,000-box map, release** (`GameServerPerf.TenPlayerTickCost`, 3 runs each):
  - before: 217 / 219 / 225 µs;
  - after: 27 / 28 / 31 µs, and 34–38 µs in a later run.
  - This is about 6–8× faster, from removing the per-player map copy.
- **Shot path:** no per-shot heap allocation was added. The queue is a deque of small structs. The scope lookup walks at most 256 samples from the newest end, normally 1–2.
- **Remaining allocation:** `pellet_directions` (pre-existing).
- **Snapshots:** current packet-view path serializes once per recipient into pre-reserved buffers and remains allocation-free after warm-up. Visibility-ray CPU cost has not been benchmarked.

## 7. Remaining risks and follow-up (recorded in the roadmap)

1. **Input queue after jitter** (F-11). **Fixed for a burst that arrives in order:** one extra command per tick only while `inputs_applied + 1 < ticks_simulated`. A tick with no command holds `last_input` and advances `covered_client_tick`; the late command is acknowledged without a second step. **Still open:** a command that arrives after a newer sequence is rejected (`RejectsDuplicatesAndOutOfOrderCommands`), so ±10 ms jitter that reorders packets can drop an input.
2. **Prediction ignores other players' bodies** (F-4 remainder). **Fixed.** `PredictingClient` adds the other alive players from the latest snapshot as temporary hulls, matching `GameServer::tick`. `ShotSecurity.PredictionMatchesWhileWalkingIntoAnotherPlayer` stays under 0.1 unit at 0/50/100 ms and 2% loss.
3. **Server tick pacing** (F-10). **Histogram added** (`engine/core/tick_histogram.h`); the dedicated server logs p99 and max each second, and on Windows calls `timeBeginPeriod(1)`. **Not measured:** a five-minute run with p99 lateness under 1 ms.
4. ~~Bullets use brush bounding boxes~~ (F-8): **fixed** after `5078c6d`. Server walls carry the brush's planes (`maps::combat_wall`, `ray_vs_convex`); slope brushes now also block above their base box, which they did not before.
5. **Compiled PVS and renderer occlusion** remain open. Runtime snapshot filtering now avoids exact opponent coordinates behind walls/smoke, except for the documented coarse audio state (see §4).
6. **Aim is the client's** (inherent to FPS). Aimbots need statistical detection, not protocol checks.
7. **Late shots:** if a shot arrives after later inputs, its origin is still correct (history), but the target rewind uses the existing RTT clamp (≤ 200 ms). Sub-tick timestamps remain roadmap M7.3.
8. **Scope-in time 0.1 s is a new balance rule.** Quick-scopes faster than that are no-scope shots (the client shows the same). Tune `kScopeInSeconds` if it feels wrong.
9. **Not verified:** a real match with several human players, packet loss and reordering on a real network, and bandwidth.

## 8. Stage 1 follow-up status (updated 2026-12-07; current protocol v21)

| Item | Code today | Classification | Reason |
|---|---|---|---|
| Player collision in prediction | `PredictingClient` adds other players' hulls from the snapshot, then truncates them, same as `GameServer::tick` | **Done** (Linux tests) | `ShotSecurity.PredictionMatchesWhileWalkingIntoAnotherPlayer` |
| Input queue jitter | Catch-up is bounded by `inputs_applied` / `ticks_simulated`. A gap holds `last_input`. A command that fills a hole within 4 ticks is inserted; a duplicate or an older tick is rejected | **Done** (Linux tests) | `JitterBurstDrainsWithinASecond`, `ExtraInputsCannotOutrunTheServerClock`, `RejectsDuplicatesAndOutOfOrderCommands` |
| Server tick pacing | `TickHistogram` in the dedicated-server stats line. Windows calls `timeBeginPeriod(1)`. The loop still sleeps 1 ms | **Measurement code done. Five-minute p99 not run** | `TickHistogram.PercentileIgnoresASingleSpike` |
| Convex bullet collision | **Implemented and tested** | Done | `ConvexBullets.*` |
| Map fingerprint in the welcome | `ServerWelcome::map_hash` is `collision_fingerprint` of the static world. Protocol v12. The client refuses a mismatch | **Done** (Linux tests) | `MapHashFollowsTheCollisionWorld`, `ClientRefusesServerWithADifferentMap` |
| Protocol fuzz test | 100,000 random datagrams plus a one-byte mutation of every packet type | **Done** (Linux tests) | `FuzzedPacketsDoNotCrashOrChangeState`. A packet that still parses is allowed to change state |
| Enemy position filtering | v21 filters full opponent state by runtime wall/smoke line of sight; audible hidden opponents retain quantized movement and limited weapon data | **Runtime filtering implemented**; compiled PVS and renderer occlusion remain open | See §4 and [architecture.md](../architecture.md) |
| `GameServer` + client under latency/loss | `SimulatedNetwork` at 0/50/100 ms and 2% loss, walking into another player, error under 0.1. A hole within 4 ticks is filled. 100 legitimate shots accepted; forged origin, direction and weapon id rejected | **Done** (Linux tests) | The five-minute two-client run is not done |

## 9. Stage 1 completion checklist

Each line is a pass/fail check. Checked lines were run on the Linux server suite on 2026-12-06 unless the line names another run. Unchecked lines have not been run.

**Automated (`ai-test` and CI)**
- [x] Shot authority, scope, validation, weapon state, ordering, replay tests (`ShotSecurity.*`), all passing at `c298553`.
- [x] Tests fail when the v9 seed, origin and scope behaviour is restored (done once, locally).
- [x] Map hash mismatch is refused (`ClientRefusesServerWithADifferentMap`, `MapHashFollowsTheCollisionWorld`). Linux server suite, 2026-12-06. Windows `ai-test` not run.
- [x] Fuzz test: 100,000 random datagrams plus one-byte mutations of every packet type through `GameServer::handle_packet`. No crash. Packets that fail to parse do not change session state. No NaN after a following tick (`FuzzedPacketsDoNotCrashOrChangeState`). Linux server suite, 2026-12-06.
- [x] Convex tracing (`ConvexBullets.*`): a shot through an angled pillar's empty bounding-box corner hits; the pillar face and a ramp face above its base box stop the bullet; box brushes unchanged. Two of the four tests fail with the old bounding-box code.

**Client/server integration (real `GameServer` + `NetworkClient` or `PredictingClient`)**
- [x] Through `SimulatedNetwork` at 0, 50 and 100 ms with 0% and 2% loss: walking into another player keeps the acknowledged prediction error under 0.1 unit (`PredictionMatchesWhileWalkingIntoAnotherPlayer`). Linux server suite, 2026-12-06.
- [x] A command that arrives after a newer unprocessed sequence is inserted when its client tick is within 4 ticks (`RejectsDuplicatesAndOutOfOrderCommands`). ±10 ms at 128 Hz is about two ticks. A duplicate and a tick older than 4 are rejected. In-order bursts still drain (`JitterBurstDrainsWithinASecond`). Linux server suite, 2026-12-06. A walk under continuous ±10 ms jitter was not a separate run.
- [x] 100 legitimate glock shots at a stationary player are accepted (0 rejected). 100 shots with an origin 500 units off, a direction of length 4, a straight-up direction, and the wrong weapon id are all rejected (`LegitimateShotsAreAcceptedAndForgedFieldsAreRejected`). A spare counter-terrorist keeps the round live. Linux server suite, 2026-12-06.

**Runtime (dedicated server + two clients on localhost; scripted through `net_client` and the control port)**
- [ ] Five minutes, two clients moving and shooting: no crash, no disconnect, `vf0` throughout, average prediction correction under 0.1 unit when not touching another player.
- [ ] Shots: accepted / rejected counts logged; every rejection has a known reason (round over, dead, rate); 0 legitimate rejections.
- [ ] Tick pacing: a per-tick lateness histogram over the five minutes at 128 Hz, then at 64 Hz; p99 lateness under 1 ms, rate within ±1 tick/s.
- [ ] Input queue depth reported per second stays at 0–1, with no standing value.

**Still open:** a real human multiplayer run over the internet (a release check), compiled PVS, and renderer occlusion. Runtime opponent snapshot filtering is implemented in protocol v21; see §4.
