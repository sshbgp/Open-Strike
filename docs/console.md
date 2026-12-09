# Console

Press `~` to open or close.

See `std-console.md` for the target standard (colors, commands, quiet launch).

## Current behavior

- Tab completes commands
- Up/Down for history
- Colors: white output, blue command, green success, amber warning, red error
- `sv_cheats` starts at 0 and is never saved

## Everyday commands

```
map <name>          connect <ip:port>     disconnect
status              help                  find <text>
cvarlist            cmdlist               exec <file>
host_writeconfig    quit
```

## Bindings

```
bind <key> <action>
unbind <key>
binddefaults
```

## Configs

Loaded in order (later wins):

1. Engine defaults
2. User config (`openstrike.cfg`)
3. `autoexec.cfg` (if present)
4. `--exec` from command line

See `std-config.md` for the target modular structure.
