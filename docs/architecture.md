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
                   main.cpp (loop, viewports), inspector, asset_panel, weapon_maker, toolbar,
                   ui_widgets, map_tools, scene (render upload/picking), playtest, document/compiler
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

## Simulation and networking

1. The platform layer samples keyboard state (physical scancodes) and raw mouse deltas.
2. The client builds timestamped movement commands and predicts movement locally at
   a fixed **128 Hz**, independent of frame rate.
3. Commands go to the server over UDP (protocol version 11; inputs carry look pitch and the
   wanted scope; new clients first answer a server challenge cookie so spoofed addresses cannot
   take slots). The welcome tells the client the server's tick rate (it predicts at that rate)
   and its weapon-catalog hash (a mismatch is refused). The server simulates movement, combat
   and the match authoritatively.
   Shots are resolved by the server after their input tick has been simulated: from its own eye
   position, its own scope state and its own secret spread seed; the client's spread is cosmetic.
   See [implementation/STAGE_1_SHOT_SECURITY.md](implementation/STAGE_1_SHOT_SECURITY.md).
4. Snapshots return to clients, one per team (the other team's money is hidden). The local player is reconciled (replay of unacknowledged
   commands); remote players are interpolated between snapshots.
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
use, fuses (HE/flash 1.6 s, smoke when it settles), HE damage falloff (98 → 0 over 350 units) and
flashbang strength (distance, view angle, walls). `game/client/grenades.*` handles equipping
(key 4 cycles HE → Flash → Smoke), rendering of grenades, smoke clouds and blasts, and the
white-out. `main()` applies detonations: HE damages bots and the player, flashes blind the
player and bots (`Bot::blind_until`), and bots cannot see through smoke (`TickContext::smokes`).
That local path is used offline only.

Online, the server owns grenades (protocol v11, `server/simulation/game_server.cpp`):
- **Buying:** `BuyRequest` items 250–252 buy HE, flash and smoke, with the prices and carry limits in `engine/weapons/grenade.h` (1 HE, 2 flashes, 1 smoke).
- **Throwing:** `ThrowRequest` carries only the type, aim, lob flag and input tick. Like a shot, it waits for that input tick and is thrown from the server's eye and velocity at that tick. The server checks a carried grenade, life, live round, a 0.9 s throw cooldown and the aim; after a throw, gun fire is blocked for 0.5 s.
- **Simulation:** the server steps grenades with `step_grenade` every tick. On detonation it applies HE damage (walls block it; kills are credited to the thrower with a $300 reward) and flash strength per player (from the server's view angles and line of sight), and keeps smoke for `kSmokeDuration`.
- **Snapshots:** they list grenades (flying, exploded or smoking), each player's grenade counts (hidden from the other team) and a flash serial and strength.
- **Client:** `GrenadeSystem::sync_network` renders the server's grenades and plays their sounds; the client blinds itself when its flash serial changes.
- **Not yet on the server:** smoke does not block anything (there are no server bots, and players are not hidden in smoke), and molotov and decoy don't exist.
