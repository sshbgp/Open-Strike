# Open-Strike maps

Wrench `.wmap` files are the editable sources. Production maps compile to the
original Open-Strike OSBSP1 `.bsp` package. The default client map is
`de_foundry.bsp`, compiled from `de_foundry.wmap`; `de_blockout.bsp` and
`de_greybox_arena.bsp` are also compiled. The `.wmap` files remain editable sources.
`wrench_map.wmap` is the default Wrench document. All maps
use `dev_grey`/`dev_orange` development materials and original blockout props.
`de_greybox_arena.wmap` is a larger test arena.

```powershell
.\build\windows-gcc-debug\tools\bsp_compiler\openstrike_bsp_compiler.exe `
  assets\maps\de_foundry.wmap assets\maps\de_foundry.bsp
```

OSBSP1 is our own documented package (magic `OSBSP1`, embedded validated map JSON,
brush BSP tree, checksums), not a Valve/Source BSP.

TrenchBroom
`.map` sources use `openstrike.fgd` and can be converted with
`openstrike_map_compiler`; imported convex brushes currently become world-space
AABBs, while entities, zones, lights and prop models are preserved.

## Units and conventions

- 1 engine unit = 1 inch (the movement code uses Source-style units).
- Player hull: 32 x 32 wide, 72 standing / 54 crouched; eye 64 / 46.
- Spawn origins are at the **feet**; set `angle` for initial yaw.
- Use grid 16 or 8 for blockouts; 1 unit for detail.
- T/CT spawns: `info_player_terrorist`, `info_player_counterterrorist`.
- Bombsites: `func_bomb_target` brushes with `site` = A or B.
- Buy zones: `func_buyzone` brushes with `team` = both/T/CT.
- Detail: `func_detail` (render-only) or `prop_static` for glTF props.
- Build original layouts. Do not copy Valve/CS map geometry.

## Creating a map

1. Install TrenchBroom (winget `TrenchBroom.TrenchBroom`).
2. Open TrenchBroom, choose **File > New Map** with the **Quake** (or Valve 220)
   format.
3. Load `assets/maps/openstrike.fgd` as the game/entity definition.
4. Block out a room/spawn/bombsite/buy-zone; use the entity classes above.
5. Save as `assets/maps/os_<name>.map`.
6. Convert and play:

```powershell
.\build\windows-gcc-debug\tools\map_compiler\openstrike_map_compiler.exe `
  assets\maps\os_<name>.map assets\maps\os_<name>.wmap
.\build\windows-gcc-debug\game\client\openstrike.exe `
  --map assets\maps\os_<name>.wmap
```

## Naming

- `os_<name>.map` for source maps.
- `os_<name>.osmap` for compiled maps.
- Use game-mode prefixes (`de_`, `kz_`, `surf_`) with original names; do not reuse Valve map names or layouts.
