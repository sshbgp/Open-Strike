# Non-CS2 features

Things currently in the code that are **not** in CS2. Decide to keep, hide, or remove.

## Movement

| Feature | Location | Notes |
|---------|----------|-------|
| `MovementProfile::csgo_inspired` | `engine/movement/movement.h` | Old profile |
| `MovementProfile::openstrike_experimental` | `engine/movement/movement.h` | More air control, faster pace |
| `auto_bhop` | `engine/movement/movement.h` | Auto bunnyhop (CS2 has speed cap) |
| `enable_bunnyhopping` | `engine/movement/movement.h` | Removes jump speed cap |
| `apply_deadstrafe` | `engine/movement/movement.h` | Optional Source quirk |

Default should be CS2-style movement only.

## Map / game modes

| Feature | Location | Notes |
|---------|----------|-------|
| `surf_` maps | `game/client/main.cpp`, `wmap_loader.h` | Surf mode |
| `kz_` / `bhop_` maps | `game/client/main.cpp`, `wmap_loader.h` | Climb / KZ mode |
| `aim_` / `training_` maps | `wmap_loader.h` | Aim training maps |
| `timer_zone` entity | `docs/map-format.md` | Climb/surf timer |
| `bot_spawn` entity | `docs/map-format.md` | Aim-training targets |
| SessionMode::surf / SessionMode::kz | `game/client/main.cpp` | Non-competitive modes |

CS2 has no surf or KZ. Aim training is practice-only.

## UI / practice

| Feature | Location | Notes |
|---------|----------|-------|
| Training panel | `game/ui/training.cpp` | aim_botz-style panel |
| Practice / infinite ammo helpers | various | Keep only behind `sv_cheats` |

## Recommendation

- **Remove or hide**: surf, KZ, experimental movement profiles, auto_bhop, deadstrafe.
- **Keep behind cheats**: aim training bots, noclip, god, infinite ammo.
- **Keep**: competitive rules (MR12, bomb, economy) — these match CS2.

Update this list when you remove or decide on a feature.
