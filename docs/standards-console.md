# Console Standards

Own command names and clean output. CS2 behavior as reference only (no CS 1.6 / CS:S).

## Launch Header (on open)

```
Open-Strike <version>
config loaded
[optional ERROR / WARNING lines]
Type 'help' for commands
```

## Colors

| Color | Meaning | Prefix |
|-------|---------|--------|
| Red | Error | `ERROR` |
| Yellow | Warning | `WARNING` |
| Cyan / White | Info | (none or `INFO`) |
| Green | Success / set | (none) |

Always prefix problems with `ERROR` or `WARNING` and give the full path of missing files.
End with a summary when there are issues: `2 errors, 1 warning`.

## Core Commands

| Command | Purpose |
|---------|---------|
| `status` | Map, tick, players, FPS, ping |
| `perf` | FPS + frame time |
| `net` | Ping, loss, tick |
| `pos` | Position + angles |
| `weapon` | Current weapon stats |
| `vm` / `viewmodel_*` | Viewmodel FOV and offsets |
| `help` / `find` / `cvarlist` | Discovery |
| `sv_cheats` | Enable practice commands |
| `noclip` / `god` / `give` / `ammo` / `practice` | Practice tools |
| `bot_add` / `bot_kick` | Bots |

## Rules

- Quiet by default. Only show useful information.
- Echo user input.
- Print clear results for cvar changes.
- Practice commands require `sv_cheats 1`.
- Own names preferred over exact CS2 copies where it improves clarity.

See existing `docs/console.md` and `docs/console-reference.md` for current implementation.
