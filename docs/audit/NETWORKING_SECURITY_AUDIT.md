# Networking and security audit

Commit `9e085c0`, 2026-12-06. Protocol version 9 (`engine/networking/protocol.h:17`). Defensive findings only.

## 1. Protocol

Every packet starts with `u32 magic, u8 version, u8 type`. Little-endian, with a bounds-checked `ByteReader`.

| Type | Dir | Server handler | Validation |
|---|---|---|---|
| 3 client_hello | C→S | `handle_packet` | Name ≤ 32 on the wire, truncated to 10. **The name's characters are not filtered** (control characters reach logs and the HUD). |
| 14 server_challenge | S→C | — | Stateless cookie: `hash(secret, address, port, 10 s window)`; the current or previous window is accepted (`game_server.cpp:109-113`). [TEST `SpoofedPacketsCannotClaimSlots`] |
| 4 server_welcome | S→C | — | player id, tick, time. **No tick rate, map id or content hash.** |
| 1 input_command / 10 input_batch | C→S | `handle_input_command` | Sequence must increase; `client_tick` may not go back more than 1; finite yaw; pitch within ±89; queue ≤ 64 |
| 11/12 time_ping/pong | both | RTT EWMA, 0 ≤ rtt ≤ 2 s | |
| 5 shot_request | C→S | `handle_shot` | See §3: seed, scope and origin problems |
| 6 buy_request | C→S | `handle_buy` | Zone, team, `weapon_available_to`, price, money, buy time |
| 7 plant_request | C→S | `handle_plant` | Phase, team, bombsite, ≤ 128 from the server position, `has_bomb`. **Instant.** |
| 8 defuse_request | C→S | `handle_defuse` | Phase, team, ≤ 64 from the bomb. **Instant, no kit.** |
| 9 reload_request | C→S | `handle_reload` | `start_reload` rules |
| 13 select_weapon | C→S | `handle_select_weapon` | slot ≤ 2 and owned |
| 15 drop_request | C→S | inline | alive, not melee; the dropped list is capped at 32 |
| 2 world_snapshot | S→C | — | Full state of every player, bomb and drops at 128 Hz |

Global guards (`game_server.cpp:180-201`):
- packet size ≤ `max_packet_bytes`;
- known type;
- per-session rate limit `max_packets_per_second` (a 1 s window);
- only a completed handshake owns a session.

Fuzzing:
- Truncation, wrong version and garbage are tested [TEST `Protocol.*`].
- **There is no randomized fuzz test.**

## 2. Session model

- A session is identified by **IP:port only** (`find_session`). There is no session token after the handshake.
  - An off-path attacker cannot spoof replies, but an on-path one (shared NAT, Wi-Fi) can inject packets as a player.
  - A NAT rebinding drops the player until the 10 s timeout.
- There is no disconnect packet.
- There is no authentication or account (Steam is planned in `docs/steam-integration.md`).
- Snapshots go to every session at the snapshot rate. There is no delta compression and no per-client visibility.

Estimated size: about 90 bytes per player plus up to 32 × 19 bytes of drops.
- 10 players: about 1.5 KB × 128 Hz ≈ **190 KB/s per client**, about 1.9 MB/s server upload.
- The roadmap target is < 64 KB/s (M7.5).
- **Not measured** [UNVERIFIED].

## 3. Server authority matrix

| State | Authoritative? | Evidence / gap |
|---|---|---|
| Movement | Yes | Server simulates from inputs; `validate_tick` |
| Move speed per weapon | Yes | Server fills `max_speed` |
| Fire rate, ammo, reload | Yes | `try_fire(server_time_)` |
| Spread randomness | **No** | Seed = client `shot.sequence` (`game_server.cpp:647`) |
| Scope accuracy | **No** | `shot.scoped` copied (`:646`) |
| Shot origin | **Weak** | Up to 128 units from the server eye; NaN passes (`:18, :632`) |
| Shot direction (aim) | Client (inherent to FPS) | Normal; aim-bots need statistical detection, not protocol fixes |
| Damage, health, armour, kills | Yes | `resolve_shot` on the server |
| Weapon switching | Yes (instant) | |
| Grenades | **Not implemented on server** | Absent online |
| Economy, purchases | Yes | `handle_buy` + `Match::try_buy` |
| Bomb | Yes, but instant plant/defuse | |
| Round and match state | Yes | `Match` |
| Weapon catalog identity | **No check** | Positional ids, no hash |

## 4. Vulnerabilities, ranked

| Sev | ID | Issue | Location | Defensive fix | Test to add |
|---|---|---|---|---|---|
| P0 | S-1 | Client chooses the spread seed (no-spread cheat) | `game_server.cpp:647` | The server derives the seed from its own counter and a secret; the client predicts only cosmetically | Two shots with different `sequence` values and the same server state give the same server direction |
| P0 | S-2 | Scope state trusted | `game_server.cpp:646` | Add `zoom` to `InputCommand`; server scope state plus scope-in delay; ignore `shot.scoped` | An unscoped AWP shot with `scoped=true` still gets the no-scope spread |
| P1 | S-3 | Origin tolerance 128 units; NaN origin and direction accepted | `:18, :619-634` | Origin = server rewound eye position (or tolerance ≤ 8 units); reject non-finite vectors in `deserialize_shot_request` | NaN origin rejected; a 20-unit offset is clamped or rejected |
| P1 | S-4 | No content check (weapon catalog, map) | `ServerWelcome` | Add a catalog hash, map hash and tick rate to the welcome; the client refuses on mismatch | Mismatched hash → refused |
| P1 | S-5 | Every player's position, money and weapon is sent to everyone (wallhack and economy information) | `build_snapshot` | Per-client snapshots: hide enemy money; PVS / line-of-sight culling of enemies (after the compiler emits PVS) | An enemy behind a solid wall is not in the snapshot |
| P1 | S-6 | Command queue can hold 0.5 s of input, causing persistent latency | `:539` | Drop the oldest commands when the queue exceeds N (about 4–8) relative to expected; time dilation | Simulated clock drift keeps the queue ≤ 8 |
| P2 | S-7 | Player name not sanitised | `:222` | Allow printable UTF-8 only, trim, reject empty | Control characters stripped |
| P2 | S-8 | Session = IP:port only | `find_session` | A random 64-bit session token in the welcome, echoed in every packet | A packet with a wrong token is ignored |
| P2 | S-9 | Shots processed at arrival, outside tick order | `handle_packet` | Queue shots and process them in `tick()` with the command they belong to (needed for sub-tick, M7.3) | |
| P2 | S-10 | No randomized fuzzing of deserializers | `protocol.cpp` | A GoogleTest fuzz loop (random bytes and mutated valid packets, 100k iterations) | |
| P3 | S-11 | Local control ports accept any local process | `control_server.*` (localhost only, game needs `--control`; **Wrench always listens on 27901**) | Make Wrench's port opt-in too, or require a token file | |

Already handled well:
- the challenge cookie;
- per-session rate limits;
- size limits;
- server-side fire rate, ammo, money and movement;
- the dropped-weapon cap;
- bounds-checked readers;
- the rewind clamp (≤ 200 ms).

## 5. Timing (128 Hz)

- Average rate: verified [RUN].
- Per-tick jitter: not measured. There is no `timeBeginPeriod(1)` or high-resolution waitable timer (`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`), so expect bursts. Add one, plus a tick-time histogram to the stats line.
- Client interpolation: [TEST 5].
- Clock sync: [TEST 4].
- Lag compensation: [TEST 3].
- Snapshot rate: default 128 Hz; configurable with `--snapshot-rate`.

## 6. Dedicated server

| Item | Status |
|---|---|
| Headless Windows executable `openstrike_server.exe` | VERIFIED [RUN] |
| Linux build | **Contradiction:** `docs/online.md`, `docs/steam-integration.md` and roadmap M7.2 plan it; the project decision on 2026-12-05 made the repo Windows-only. The decision needs to be restated in those docs. |
| CLI configuration (`--port --tick --snapshot-rate --max-clients --freeze-time --map …`) | Implemented |
| Config file, RCON, admin commands, map rotation, bans | COMPLETELY MISSING |
| SIGINT/SIGTERM clean shutdown | Implemented (`main.cpp:28, 101-103`) |
| Crash recovery, watchdog | Missing (rely on a service manager) |
| Metrics | Once-per-second log line (clients, tick, packets); no tick-time or bandwidth figures |
| Bots on server | Missing |
| Deployment scripts | Missing |
