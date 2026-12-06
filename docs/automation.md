# Automation (control ports)

The game and Wrench can be driven by tools (and by AI agents) without screenshots: each opens a
TCP port on **127.0.0.1 only**, takes one command per line and answers one JSON line.

| App    | Port  | Enabled |
|--------|-------|---------|
| Game   | 27900 | `--control` on the command line |
| Wrench | 27901 | always (editor, local only) |

Code: `engine/networking/control_server.{h,cpp}` (polled on the main thread each frame).

## Game
- `state` → map, position, velocity, grounded, yaw/pitch, health, weapon, ammo/reserve, current
  viewmodel clip and time.
- `start_mode deathmatch default` starts a mode like the menu does.
- Any other line runs as a console command (`give ak47`, `sv_cheats 1`, `quit`); the reply holds
  the console output it produced.
- Held buttons: `+attack`/`-attack`, `+attack2`, `+forward`, `+back`, `+moveleft`, `+moveright`,
  `+jump`, `+duck`, `+walk`, `+reload`, `+use`, `+inspect` (also usable in the console and binds).

## Wrench
`state` (map, dirty, object count, selection, Model Inspector state with clips and socket
positions), `objects`, `inspect <glb>`, `clip <name>`, `time <seconds>`, `play`, `pause`,
`select <id>`, `open <map>`, `save`, `show <movement_lab|weapon_maker>`, `quit`. Inspector state
includes the asset validator's `errors`/`warnings` for the open model.

## Tools
- `tools/briscard/briscard_ctl.py game "state"` / `wrench "inspect ..."` / `launch game --map aim_range`
- `tools/briscard/briscard_mcp.py`: MCP server (tools `game`, `wrench`, `launch`), registered in
  `.mcp.json` for Claude Code.
