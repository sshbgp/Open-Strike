# Gameplay audit: movement, shooting, recoil, rules, grenades

Commit `9e085c0`, 2026-12-06. Labels as in [ENGINE_AUDIT.md](ENGINE_AUDIT.md).

## 1. Movement (`engine/movement/movement.*`, `movement_validation.*`)

| Item | Status | Evidence |
|---|---|---|
| Ground acceleration and friction (Source-style), stop speed, air acceleration with 30 u/s wish cap, gravity 800, jump 301.99, crouch 0.34×, walk 0.52×, 18-unit steps, walkable normal 0.7 | IMPLEMENTED AND VERIFIED | `movement.cpp:142-213`; [TEST] 52 movement tests |
| Weapon speed cap (knife 250, pistols 240, rifles 215, AWP 200) | IMPLEMENTED AND VERIFIED | `MovementInput::max_speed`, filled by the server from its own loadout (`game_server.cpp`, tick loop) [TEST `WeaponSpeed`] [RUN, earlier session] |
| 128 Hz fixed step | VERIFIED | Client `main.cpp:290`; server `--tick` default 128 [RUN 128 ticks/s] |
| Server-authoritative movement | VERIFIED | The client sends only `wish_dir`, buttons, yaw and pitch (`protocol.cpp:35-55`). The server simulates; `validate_tick` is a second check (`game_server.cpp:862`). A NaN `wish_dir` becomes "no input" (`movement.cpp:205-210`). |
| Speed hack by sending more commands | MITIGATED | One command is consumed per tick and the queue is capped at 64 (`game_server.cpp:539`). |
| **Command queue latency** | NEEDS REFACTORING | The queue drains one command per tick. If the client clock runs slightly fast, or after a burst, up to 64 commands (0.5 s) wait, and that **input delay persists** until a gap occurs. There is no queue-depth control and no time dilation. Not runtime-measured. |
| Prediction matches server | PARTIAL | Matches the lab `AuthoritativeServer` at zero latency [TEST `PredictionMatchesAuthoritativeServerAtZeroLatency`]. **No test drives the real `GameServer` with `PredictingClient`.** Known divergence: the server adds other players as collision boxes, prediction doesn't. |
| Client tick vs server tick | NEEDS REFACTORING | The client hard-codes 1/128 (`main.cpp:290`); the server accepts `--tick 16..512` (`server/dedicated/main.cpp:70`). There is no tick rate in `ServerWelcome`, so `--tick 64` breaks prediction silently. |
| Counter-strafe and acceleration measurements against reference values | DOCUMENTED BUT NOT IMPLEMENTED | Roadmap M1.1 |
| Ladders, water, surface friction | COMPLETELY MISSING | Roadmap M1.2 |

## 2. Shooting pipeline

Flow:
1. The client calls `Weapon::try_fire` locally (`main.cpp:2735-2750`).
2. `NetworkClient::send_shot(origin, direction, client_tick, scoped)` sends the shot.
3. The server handles it on packet arrival (`GameServer::handle_shot`, `game_server.cpp:613-718`), in this order:
   1. phase and alive check;
   2. normalise the direction;
   3. origin check;
   4. `weapon.try_fire(server_time_)`, which enforces fire rate, ammo and reload on the server;
   5. rewind targets to the client's tick (clamped to RTT + 50 ms, at most 200 ms);
   6. `resolve_shot` per pellet;
   7. apply health and armour, drop the weapon on death, and credit `match_.on_player_killed`.

| Item | Status | Evidence / problem |
|---|---|---|
| Fire rate, ammo, reload on server | IMPLEMENTED AND VERIFIED | `weapon.cpp:105-110`; [TEST] weapon and server tests |
| Spread (first shot, per shot, max, recovery), moving, jumping and crouch modifiers | IMPLEMENTED AND VERIFIED | `weapon.cpp:105-130` [TEST] |
| Accurate-speed threshold (inaccuracy starts at about 34% of max speed) | PARTIAL | `weapon.cpp:112`: inaccuracy is **linear from 0 to 250 u/s**, so even walking adds inaccuracy. Roadmap M2.2. |
| **Spread seed chosen by client** | P0 SECURITY | `game_server.cpp:647` `fire_context.rng_seed = shot.sequence`. The sequence comes from the client and is not checked for monotonicity, so a modified client can try sequence numbers and send the one whose spread lands at the crosshair ("no-spread"). Fix: the server derives the seed from its own counter, e.g. `hash(server_secret, player_id, shots_fired, server_tick)`. |
| **`scoped` flag trusted** | P0 SECURITY | `game_server.cpp:646` copies `shot.scoped`. The no-scope penalty (`weapon.cpp:122-124`, +4°) is skipped by any client that claims scoped. The server has no scope state. Fix: a `zoom` button in `InputCommand` and server-side scope state with a scope-in time. |
| **Origin tolerance 128 units** | P1 SECURITY | `game_server.cpp:18, 632`: a shot may start 128 units (about 3.3 m) from the server eye, which allows shooting around corners or through thin walls from a fake position. A NaN origin also passes, because `NaN > 128` is false. Fix: use the server eye position (rewound) as the origin; reject non-finite vectors. |
| Client and server spread disagree | P1 CORRECTNESS | The client seeds with `now*1000 ^ sim_tick*K` (`main.cpp:2739`); the server seeds with `shot.sequence`. Tracers and impacts the player sees follow a different spread than the server's. |
| Shot timing | PARTIAL | Shots are processed at packet arrival, not in tick order. There are no sub-tick timestamps (roadmap M7.3). |
| Hitboxes | PARTIAL | Four stacked axis-aligned boxes (`combat.cpp:131-153`), not attached to the skeleton (roadmap M2.4). The head box is a 16-unit cube on the body centre: it does not follow head bob, lean or crouch animation. |
| Penetration | IMPLEMENTED | Thickness × resistance against `penetration_power*64` (`combat.cpp:211-218`). Uses **bounding boxes** of brushes (see engine audit). |
| Armour and helmet | PARTIAL | `CombatTarget::helmet` defaults to `true` (`combat.h:26`), so any armour protects the head. There is no separate Kevlar-only versus Kevlar+helmet purchase. |
| Lag compensation | IMPLEMENTED AND VERIFIED | `lag_compensation.*`, history of 2 s [TEST 3] |
| Projectiles | Grenades only (client-side, see §5) | |
| Weapon switch / deploy time | COMPLETELY MISSING | 0 references to `deploy` [SRC grep]; switching is instant (`game_server.cpp` `handle_select_weapon`). |

## 3. Recoil

- Patterns are stored per weapon as `std::vector<RecoilSample>` (`weapon_def.h`).
- Built-in weapons get theirs from **one generator**, `make_recoil(shots, kick, sway, bias, climb_shots)` (`weapon_catalog.cpp:16-31`).
- The AK-47 file (`assets/weapons/ak47.osweapon`) stores 30 explicit points. Their shape (pitch rising 0.19 → 0.30 over the first shots) matches the generator's output, so it is a generated pattern saved to disk, not an authored one.
- Recovery is a constant degrees-per-second value (8, or 12 for pistols).
- Recoil is applied on the server to the shot direction (`pellet_directions`), so it is authoritative. The client applies matching view punch locally.

| Weapon | Recoil source | Individually authored? |
|---|---|---|
| USP-S, Glock-17 | `make_recoil` with 5 parameters | No (generic) |
| Default Rifle | `make_recoil` | No |
| AK-47 | 30 points in its file, generator-shaped | No (placeholder) |
| Pump Shotgun, AWP | 1-shot pattern | Not applicable |
| M9 Bayonet, Butterfly | none | Not applicable |

**Every spraying weapon uses generic or placeholder recoil** (roadmap M2.1). Pattern reset on release and an "aim punch" when hit are not implemented [SRC grep].

## 4. Competitive rules (`game/rules/match.*`, 16 tests)

| System | Status | Evidence |
|---|---|---|
| Round phases: warmup, freeze, live, round end, halftime, match end | IMPLEMENTED AND VERIFIED | `match.cpp:128-212` [TEST] |
| MR12 (24 rounds, first to 13), halftime side swap, economy reset | VERIFIED | `MatchConfig::max_rounds=24`, `match.cpp:182-205` |
| Overtime MR3 (6 rounds, 4 to win, $10,000, swap after 3) | VERIFIED | `match.cpp:166-172, 215-230` |
| Economy: $800 start, $16,000 cap, win $3,250/$3,500, loss ladder $1,400 + $500 (max $3,400), kill rewards per weapon, plant $300 | VERIFIED | `match.h:45-60` [TEST] |
| Buy zones, buy time (20 s), buy blocked after plant | VERIFIED | `match.cpp` `can_buy`; server checks zone and team (`game_server.cpp` `handle_buy`) |
| Team selection | PARTIAL | The server auto-balances (`choose_team`). There is no packet to choose a team or spectate. |
| Bomb carrier | PARTIAL | The first attacker at round start (`match.cpp:120-126`). **No bomb entity**: when the carrier dies, the bomb vanishes for the round (`on_player_killed` never reassigns it). Snapshots don't say who carries it. |
| **Plant** | PLACEHOLDER | **Instant**: one `plant_request` plants (`match.cpp` `plant_bomb`). There is no 3.2 s plant timer, cancel on move, or must-hold-use rule. |
| **Defuse** | PLACEHOLDER | **Instant**: one `defuse_request` wins the round. There is no 10 s / 5 s timer and no defuse kit (0 references). |
| Elimination and time-expiry wins | VERIFIED | [TEST `Match.TimeExpiryGivesCounterTerroristsTheRound`, …] |
| Scoreboard, kill feed | IMPLEMENTED | `game/ui/hud.cpp`; kills, deaths and ping in snapshots |
| Match statistics (ADR, MVP, assists) | COMPLETELY MISSING | |
| Spectator | PLACEHOLDER | Free camera while dead offline only (`main.cpp`); nothing on the server |
| Disconnect | PARTIAL | No disconnect packet; a player is removed after a 10 s timeout (`game_server.cpp` tick). |
| Offline competitive mode | COMPLETELY MISSING | The client never instantiates `game::Match` (see engine audit E-1). |

Implementation order for the missing pieces:

```
bomb entity (drop / pickup / carrier in snapshot)
   └─> timed plant + timed defuse (hold use, cancel on move/damage)
          └─> defuse kit purchase (economy item) ──> HUD progress bars
team / spectate packet ──> server spectator state ──> spectator HUD
server grenades (see §5) ──> grenade purchases + inventory slot
```

## 5. Grenades (`engine/weapons/grenade.*`, `game/client/grenades.*`)

| Type | Simulation | Server | Online | Status |
|---|---|---|---|---|
| HE | Flight, bounces, 1.6 s fuse, 98 → 0 damage over 350 units | No | No | PARTIAL (client and offline only) |
| Flashbang | Strength by distance, view angle and walls | No | No | PARTIAL |
| Smoke | Settles, then a cloud; bots can't see through it | No | No | PARTIAL |
| Molotov / incendiary | | | | COMPLETELY MISSING |
| Decoy | | | | COMPLETELY MISSING |

- There is **no grenade packet type** (`protocol.h:20-36`) and the server has 0 grenade references [SRC grep]. Online, grenades do nothing.
- The pure simulation in `engine/weapons/grenade.*` has no renderer dependency, so the server can reuse it directly (roadmap M2.5).
- Missing pieces:
  - `throw_request`: slot, the server checks inventory, and the throw comes from the server's eye position and view direction;
  - grenade entities in snapshots;
  - detonation events in snapshots;
  - server-side HE damage and flash strength per player;
  - server smoke volumes, to block shots and bot vision;
  - grenade purchases and an inventory slot.
- Grenade tests: 5 [TEST], for the simulation only.

## 6. Bots (`game/bots/bots.*`, 7 tests)

- Offline only.
- Bots have movement, aim, and smoke and flash awareness, but no navigation mesh.
- The server has 0 bot references, so there are no bots online (roadmap M9.1).
