# Architecture

Open-Strike is a game built on **Briscard**, a standalone C++26 engine (`engine/`, `server/`,
`editor/wrench/`, `tools/`); the game itself lives in `game/`. It does not use Unreal, Unity or
Godot. Gameplay code is deterministic and headless; rendering and platform code sit on
top of it and never own gameplay state.

## Repository layout

```
engine/          Reusable engine libraries (no game rules)
  core/            math, logging, clock, RNG, frame stats
  collision/       AABB and convex-brush collision world
  movement/        deterministic player movement + validation
  weapons/         weapon definitions, catalog, recoil/spread, hitscan, damage
  networking/      protocol, UDP sockets, prediction, interpolation, lag compensation
  input/           platform-free input frames and key bindings
  console/         console commands, cvars, config files
  platform/        SDL3 window, events, raw mouse, native surfaces
  renderer/        Direct3D 11 renderer behind the renderer API
  shaders/         HLSL source (compiled at startup)
  audio/           SDL3 mixer + synthesized default sounds (gunshots with reverb and action clack, footsteps); positional: pan, distance falloff, per-voice low-pass for distance and behind-the-listener
game/            The game itself
  client/          client executable
                     main.cpp            startup, session control, main loop
                     client_options.*    command-line options and endpoint/config-path helpers
                     main_menu.cpp       front-end menu        settings_screen.cpp  settings
                     console_window.cpp  developer console     widgets.cpp          shared UI widgets
                     effects.cpp         tracers/particles     meshes.cpp           glTF -> render meshes
  maps/            .wmap/.bsp loading, render geometry, glTF, skinned models, TrenchBroom import
  rules/           match flow: rounds, bomb, economy, buy window, halftime
  bots/            practice and aim-training bots
  ui/              HUD, scoreboard, buy menu, front end, training UI
server/          Dedicated server
  simulation/      multi-client authoritative game server
  dedicated/       server executable
editor/wrench/   Wrench map and weapon editor
                   main.cpp (editor loop and viewports), startup (CLI/headless commands),
                   document_actions (undo, selection and map edits), inspector, asset_panel,
                   weapon_maker, toolbar, ui_widgets, map_tools, scene (render upload/picking),
                   playtest, document/compiler
tools/           Command-line tools and Blender/content scripts
tests/           GoogleTest suite, one folder per module
assets/          Runtime content (maps, materials, models, fonts, prefabs, weapons)
assets_src/      Source files for generated assets
scripts/         Build, run and maintenance scripts
docs/            Documentation
```

## Module dependencies

| Library | Depends on |
|---|---|
| `os_core` | — |
| `os_input`, `os_sim`, `os_game_rules`, `os_mapdoc` | `os_core` (+ nlohmann/json for `os_mapdoc`) |
| `os_weapons`, `os_net` | `os_sim`, `os_core` |
| `os_game_bots` | `os_sim`, `os_weapons`, `os_core` |
| `os_game_ui` | `os_imgui`, `os_weapons`, `os_core` |
| `os_server` | `os_game_rules`, `os_net`, `os_weapons`, `os_sim`, `os_core` |
| `os_wrench_core` | `os_mapdoc`, `os_weapons`, `os_core` |

Design rules:

- `os_core`, `os_sim`, `os_weapons`, `os_net` and `os_game_rules` have no renderer,
  window or audio dependency. The dedicated server links only these, so it runs headless.
- The renderer consumes presentation data; it never reads or writes authoritative state.
- Wrench's document, geometry and compiler code (`os_wrench_core`) is separate from
  the editor UI (`wrench` executable), so it is unit-tested headlessly.

## Player-facing UI

The client lobby and pause menu share presentation primitives from `game/ui/front_end.*`;
settings remain in `game/client/settings_screen.cpp`. Match HUD, scoreboard, buy menu and
training controls are separate draws under `game/ui/`. These screens read client presentation
state and issue existing actions or cvar updates; they do not own match simulation.

The lobby only lists modes supported by the available maps. Surf and Climb remain in the
codebase but are not exposed in the mode selector until dedicated maps are available.

## Simulation and networking

1. The platform layer samples keyboard state (physical scancodes) and raw mouse deltas.
2. The client builds timestamped movement commands and predicts movement locally at
   a fixed **128 Hz**, independent of frame rate.
3. Commands go to the server over UDP (protocol version 22; inputs carry look pitch, the use bit, and the
   wanted scope; new clients first answer a server challenge cookie so spoofed addresses cannot
   take slots, and `ServerWelcome` issues a per-session `session_generation`). The welcome tells the client the server's tick rate (it predicts at that rate),
   its weapon-catalog hash and the static-collision fingerprint (a mismatch is refused). The
   server simulates movement, combat and the match authoritatively.
   Shots are resolved by the server after their input tick has been simulated: from its own eye
   position, its own scope state and its own secret spread seed; the client's spread is cosmetic.
   Moving inaccuracy is 0 until 34% of that weapon's max speed, then linear to full. A landing
   adds the airborne penalty and fades it over 0.25 s. There is no ladder.
   See [implementation/STAGE_1_SHOT_SECURITY.md](implementation/STAGE_1_SHOT_SECURITY.md).
4. Snapshots return per recipient. Teammates and spectators receive full player state; opponents are fully disclosed only when the server sees them through static walls and active smoke. Otherwise, positional audio may use a quantized position and the active weapon/magazine count inside gunshot range; distant opponents have no position, movement or loadout data. Scoreboard and death identity remain available, while opponent money and grenades stay hidden. Snapshots also say who carries the bomb and, when it is on the ground, where it lies. The local player is reconciled (replay of unacknowledged
   commands) and predicts against the other players' hulls from that snapshot, the same boxes the server adds for the tick. Remote players are interpolated between snapshots.
5. Hit registration uses lag compensation: the server rewinds player hitboxes to what
   the shooter saw.
6. The renderer draws the interpolated world, GPU-skinned characters and the viewmodel.

## Maps

- Maps are authored in Wrench as `.wmap` JSON (or imported from TrenchBroom `.map`).
- Brushes are axis-aligned boxes or arbitrary convex solids (planes), each face with
  its own material and texture alignment.
- `openstrike_bsp_compiler` packages a validated `.wmap` with a brush BSP tree into the
  original OSBSP1 `.bsp` format. Clients and servers load either format.
- Collision is built from brushes; render geometry is built separately and split into
  culling chunks. Art can also come from glTF props placed in the map.

Formats are documented in [map-format.md](map-format.md).

## Invariants

- Simulation is independent of frame rate and rendering.
- The server is authoritative for position, damage, economy and round state; client
  input is validated, never trusted.
- Map collision is separate from render geometry.
- Every dependency is pinned and keeps its own licence (see `NOTICE`).
- All content is original or permissively licensed (see `docs/third-party-assets.md`).

## Splitting large screens

Screens are moved out of `main()` as `draw_<screen>(<Screen>Context&)` functions. The context
struct holds references to the state `main()` owns, so behaviour stays identical; add a member
when a screen needs more state.

## Grenades

`engine/weapons/grenade.*` is the pure simulation: throw velocity (750 u/s plus 1.25× the
thrower's velocity), flight with gravity 800, bounces through the same swept collision players
use, fuses (HE/flash/decoy 1.6 s, smoke when it settles, molotov and incendiary on landing or at 2 s), HE damage falloff (98 → 0 over 350 units), fire damage (40/s → 0 over 120 units, armor ignored) and
flashbang strength (distance, view angle, walls). `game/client/grenades.*` handles equipping
(key 4 cycles HE → Flash → Smoke), rendering of grenades, smoke clouds and blasts, and the
white-out. `main()` applies detonations: HE damages bots and the player, flashes blind the
player and bots (`Bot::blind_until`), and bots cannot see through smoke (`TickContext::smokes`).
That local path is used offline only.

`game/client/camera_feel.h` holds the render-only view feel: aim punch (the view follows
`view_recoil_tracking` of the spray recoil), a per-shot kick by weapon class, explosion shake and
the ejected shell launch. It never changes aim; hits still come from yaw/pitch plus weapon recoil.

Online, the server owns grenades (added in protocol v11; the current protocol is v22, `server/simulation/game_server.cpp`):
- **Buying:** `BuyRequest` items 250–252 buy HE, flash and smoke. Item 248 is a molotov (terrorists, $400), 247 an incendiary (counter-terrorists, $600) and 246 a decoy (either team, $50). Prices and carry limits are in `engine/weapons/grenade.h` (1 HE, 2 flashes, 1 smoke, 1 molotov, 1 incendiary, 1 decoy). Item 253 buys a defuse kit ($400, counter-terrorists only). Item 254 buys kevlar ($650, body only). Item 249 buys kevlar and a helmet ($1000, or $350 if kevlar is already worn). Headshots ignore armor without the helmet. Armor breaking, or dying, removes the helmet. `team_request` (protocol v17) joins terrorist, counter-terrorist or spectator. A dead player or spectator follows a living teammate in first person; mouse 1 cycles the target and mouse 2 switches to a free camera or a top-down overview. The HUD reads SPECTATING. Leaving a live team drops the bomb and can end the round. `disconnect` (protocol v18) removes the player immediately: the bomb and both guns drop, and an emptied live team loses. Offline competitive (`start_mode competitive`) runs that same server on 127.0.0.1. Its bots walk to plant or defuse; they do not shoot.
- **Throwing:** `ThrowRequest` carries only the type, aim, lob flag and input tick. Like a shot, it waits for that input tick and is thrown from the server's eye and velocity at that tick. The server checks a carried grenade, life, live round, a 0.9 s throw cooldown and the aim; after a throw, gun fire is blocked for 0.5 s.
- **Simulation:** the server steps grenades with `step_grenade` every tick. On detonation it applies HE damage (walls block it; kills are credited to the thrower with a $300 reward) and flash strength per player (from the server's view angles and line of sight), and keeps smoke for `kSmokeDuration`.
- **Snapshots:** they list grenades (flying, exploded, smoking, burning or decoying). Each player's six grenade counts travel as 2 bits in one uint16 (hidden from the other team), plus a flash serial and strength.
- **Client:** `GrenadeSystem::sync_network` renders the server's grenades and plays their sounds; the client blinds itself when its flash serial changes.
- **Smoke:** once the cloud has bloomed (0.6 s) and until it thins (the last 1.5 s), `GameServer::bot_can_see` is false through it. Objective bots still walk and plant; they only turn to face a goal they can see. A flash behind the cloud does not blind. Bullets and HE are not blocked. Opponent snapshots are also hidden through active smoke.
- **Fire:** a molotov or incendiary burns for 7 s. Anyone whose feet are inside 120 units takes up to 40 damage per second, less toward the edge, and armor does not reduce it. A smoke whose centre is inside the smoke radius puts that patch out before the damage, including a smoke that pops on the same tick. A kill credits the thrower $300.
- **Decoy:** after the 1.6 s fuse it makes a noise every 0.4 s for 15 s. An objective bot who is not planting, defusing or fetching the bomb looks toward a decoy it can see. Bots decide before grenades tick, so the look happens on the next tick.
- **Offline practice** still applies HE and flash locally. Molotov damage and decoy noise are decided by the server, including the local competitive listen server. The client draws a fire or decoy as a coloured quad and reuses an existing sound.

## Bomb

The bomb lives on `game::Match` (`BombState`, `MatchPlayer::has_bomb`). The server drops it when the carrier dies in a live round or times out, at that player's feet. Another living terrorist within `kBombPickupRadius` (48 units) picks it up on the server tick; the dropper has to step outside that radius first. Counter-terrorists cannot pick it up. G drops the gun in hand, and drops the bomb when the knife or the Zeus is out. The Zeus is equipment (protocol v20) and is not dropped. Snapshots carry the carrier flag and the dropped position. The HUD shows "C4" to the carrier and the dropped bomb to the terrorist team. Planting takes `plant_time` (3.125 s, CS2's plant) of use held still on a bombsite; movement or release cancels it, and a missing command only pauses it. The snapshot reports `plant_progress`. Defusing takes 10 s of use held still within 64 units of the bomb, or 5 s with a kit. Movement or release cancels it, and a missing command only pauses it. A defuse packet cannot finish it. The snapshot reports `defuse_progress` and which players own a kit. The kit is not dropped on death.
