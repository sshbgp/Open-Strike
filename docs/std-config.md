# Configs

## Files

```
cfg/
  openstrike.cfg          auto-loaded
  practice.cfg
  binds.cfg
  viewmodel.cfg
  performance.cfg
  modes/
    competitive.cfg
    casual.cfg
  server/
    server.cfg
```

## Load order

1. Engine defaults
2. Mode config (if applicable)
3. User / saved settings
4. `openstrike.cfg` (auto)
5. Manual `exec <file>`

## Rules

- `openstrike.cfg` only for persistent overrides (viewmodel, binds, performance).
- Practice commands go in `practice.cfg` and are run manually.
- Cvars that should persist use an archive flag.
- Cheat-only cvars require `sv_cheats 1`.
- Provide a way to write current archived settings (like `host_writeconfig`).

## Example openstrike.cfg

```
exec binds
exec viewmodel
exec performance
```

## Example viewmodel.cfg

```
viewmodel_fov 68
viewmodel_offset_x 2.5
viewmodel_offset_y 0
viewmodel_offset_z -1.5
viewmodel_preset 3
```
