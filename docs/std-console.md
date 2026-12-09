# Console

Own command names. Clean output. No CS 1.6 / CS:S references.

## On launch

```
Open-Strike <version>
config loaded
[ERROR / WARNING lines if any]
Type 'help' for commands
```

Only show problems. Do not spam every loaded file.

## Colors

| Color | Prefix | Meaning |
|-------|--------|---------|
| Red | `ERROR` | Failed to load (missing file) |
| Yellow | `WARNING` | Non-critical problem |
| Cyan | | Info |
| Green | | Success / value set |

Always give the full path of missing files. End with a summary when there are issues:
`2 errors, 1 warning`.

## Core commands

| Command | Purpose |
|---------|---------|
| `status` | Map, tick, players, FPS, ping |
| `perf` | FPS + frame time |
| `net` | Ping, loss, tick rate |
| `pos` | Position + angles |
| `weapon` | Current weapon stats |
| `vm` | Print viewmodel settings |
| `viewmodel_fov` | Set FOV |
| `viewmodel_offset_x/y/z` | Set offsets |
| `viewmodel_preset` | 1 Desktop, 2 Couch, 3 Classic |
| `help` / `find` / `cvarlist` | Discovery |
| `sv_cheats` | Enable practice commands |
| `noclip` / `god` / `give` / `ammo` / `practice` | Practice tools |
| `bot_add` / `bot_kick` | Bots |

## Rules

- Quiet by default.
- Echo user input.
- Print clear results for cvar changes.
- Practice commands require `sv_cheats 1`.
- Own names preferred when clearer than CS2.
