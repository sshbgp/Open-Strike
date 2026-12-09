# Non-CS2 feature status

The competitive client should expose only the standard CS2-style movement and match flow.

## Removed or hidden

| Feature | Status |
|---------|--------|
| Alternate movement profiles | Removed; client, server, and movement lab always use the standard rules. Legacy `--profile` arguments warn and are ignored. |
| Auto bunnyhop, unrestricted bunnyhopping, deadstrafe | Removed from movement rules and runtime controls. Jump remains edge-triggered and speed-capped. |
| Surf/KZ sessions, timers, checkpoints, and commands | Removed from client session flow. `surf_`, `kz_`, and `bhop_` map names no longer select special modes. |
| `timer_zone` map metadata | Still parsed for legacy file compatibility, but no runtime timer consumes it. |
| Movement Lab Surf/Climb presets | Removed; the air-acceleration control is limited to the standard range. |

## Retained

| Feature | Status |
|---------|--------|
| `aim_` / `training_` maps and `bot_spawn` entities | Retained for practice sessions. |
| Training panel and cheat helpers | Practice-oriented; continue to gate gameplay cheats with `sv_cheats`. |
| Competitive rules (MR12, bomb, economy) | Retained. |

Update this list when the status of a feature changes.
