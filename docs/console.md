# Developer console

Press **`~`** (the key below Esc) to open or close the console; Esc also closes it.
While it is open the mouse is released and gameplay input is paused.

- **Tab** completes the current command or cvar; **Up/Down** walk the suggestion list,
  or command history when there are no suggestions.
- Suggestions show each cvar's current value, and its default when different.
- Output colours: white = output, blue = your command, green = success, amber = warning,
  red = error. Engine log messages appear live.
- Drag the title bar to move the window.

`sv_cheats` starts at 0 and is never saved (like CS); type `sv_cheats 1` per session for
cheat-protected cvars and commands.

The complete list of commands and cvars with defaults is in
[console-reference.md](console-reference.md), generated from the source.

## Everyday commands

| Command | Effect |
|---|---|
| `map <name>` / `changelevel <name>` | Start a local game on a map (`maps` lists them) |
| `connect <ip:port>` / `disconnect` | Join or leave a server |
| `status`, `users` | Server, map and player information |
| `help [name]`, `find <text>` | Help and search |
| `cvarlist`, `cmdlist` | List everything |
| `reset <cvar>`, `toggle <cvar>` | Restore a default / flip a boolean |
| `exec <file>` | Run a config file |
| `host_writeconfig` | Save settings and bindings now |
| `quit` | Exit |

## Key bindings

```text
bind                     list all bindings
bind <key>               show what a key does
bind <key> <action>      e.g.  bind "F" "+use"
unbind <key>             remove one binding
unbindall / binddefaults clear all / restore defaults
key_findbinding <action> show the key for an action
```

Actions: `+forward`, `+back`, `+moveleft`, `+moveright`, `+jump`, `+duck`, `+speed`,
`+attack`, `+reload`, `+use`, `+buy`, `+scoreboard`, `toggleconsole`. Quote key names
with spaces (`bind "Left Shift" "+speed"`). Bindings use physical key positions, so they
work the same on QWERTY and AZERTY. Mouse1 always fires; `+attack` may also be bound.

## Configuration files

Loaded in this order (later wins):

1. Built-in defaults.
2. `<user-config>/openstrike.cfg` — saved settings and bindings (written by the game).
3. `<user-config>/autoexec.cfg` — your own overrides (never written by the game).
4. `--exec "<commands>"` from the command line.

`<user-config>` is SDL's per-user preference folder for `open-strike/Open-Strike`
(on Windows, `%APPDATA%\open-strike\Open-Strike\`). The game logs the resolved paths at
startup. Settings save on clean exit and with `host_writeconfig`; saves are atomic.

Config syntax: `//` comments (also inline), `#` comments at line start, `;` separates
commands, quoted strings support `\"`, `\\`, `\n`, `\r`. `exec` nests up to 16 files deep
and reports the line of any failing command.

## Performance-related cvars

- `fps_max` (default 400, `0` = uncapped, max 1000) caps the game; it is locked while
  connected to a server, as in CS2.
- `fps_max_ui` caps menus, settings and the console.
- `vsync 1` syncs to the display; leave it `0` for the lowest latency and use `fps_max`.
- `cl_showfps 1` draws a green `299 fps on maps/name.bsp` line at the top left (yellow under 60, red under 50). `2` adds a smoothed value and the low and high. `net_graph 1` is the readout at the bottom of the screen (right by default; `net_graphpos` 0/1/2 is left/right/center, `net_graphheight` is pixels up from the bottom).
- `r_perf_overlay 1` adds CPU and GPU frame times (average and p99) plus FPS and the 1% low. See [performance.md](performance.md). It is off by default and does not issue GPU queries while off.

## Launch options

```powershell
openstrike.exe --console                 # open the console at startup
openstrike.exe --exec "sensitivity 2.0; cl_showfps 1"
openstrike.exe --map assets\maps\default.bsp
openstrike.exe --connect 127.0.0.1:27015
```

### Keyboard layouts (automatic)

- Movement and default binds use physical key positions, so AZERTY gets ZQSD with no setup.
- Every key name shown (settings, menu hints, `key_findbinding`) is the name on the player's own
  layout: the menu shows `²  console` on AZERTY, `~  console` on QWERTY.
- Typed binds use layout letters like CS (`bind a +jump` = the key printed A). Saved configs keep
  physical names (they start with `cl_bind_layout 0`); after loading, `cl_bind_layout` is 1.
