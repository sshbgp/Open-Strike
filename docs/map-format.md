# Map formats and conventions

Open-Strike maps have two forms:

| File | Role | Produced by |
|---|---|---|
| `.wmap` | Editable JSON source | Wrench, or `openstrike_map_compiler` from TrenchBroom `.map` |
| `.bsp` (OSBSP1) | Validated, checksummed runtime package | `openstrike_bsp_compiler`, or Wrench's Playtest |

The client and server load either. Shipping maps use `.bsp`; `.wmap` is convenient while
iterating. OSBSP1 is an original format, unrelated to Valve/Source BSP.

## Units and conventions

- **1 unit = 1 inch.** Blender content is authored in metres and scaled by 39.37.
- Z is up. A brush's `x, y, z` is its minimum corner; `w, d, h` its size along X, Y, Z.
- Player hull: 32 × 32, 72 tall standing / 54 crouched; eyes at 64 / 46.
- Spawns are placed at the **feet**; `angle` is the initial yaw in degrees.
- Grid 16 or 8 for blockouts, 1 for detail.
- Prefixes by game mode: `de_` (bomb defusal), `aim_` (aim training), `kz_` (climb),
  `surf_`. Use original names and layouts — never recreate Valve maps.

## `.wmap` (version 2)

```json
{
  "format": "openstrike-wmap",
  "version": 2,
  "name": "de_example",
  "author": "you",
  "layers": [{"id": "default", "name": "Default", "visible": true, "locked": false}],
  "objects": [ ... ]
}
```

Every object has `id` (stable UUID), `kind`, `name`, `layer`, `group`, `hidden`,
`locked`, and `x, y, z`. Version 1 documents are migrated on load.

### Object kinds

| `kind` | Extra fields | Meaning |
|---|---|---|
| `brush` | `w, d, h`, `material`, optional `slope_height`, `planes`, `faces` | Solid world geometry |
| `terrorist_spawn` / `counter_terrorist_spawn` | `angle` | Attacker / defender spawn point |
| `bombsite_a` / `bombsite_b` | `w, d, h`, `property` (site letter) | Bomb plant volume |
| `buyzone` | `w, d, h`, `property` = `both` \| `T` \| `CT` | Buy volume |
| `timer_zone` | `w, d, h`, `property` = `start` \| `end` | Climb/surf timer trigger |
| `light` | `color`, `intensity`, `radius` | Point light |
| `prop_static` | `model`, `angle`, `scale` | Static glTF/GLB model |
| `bot_spawn` | `angle`, `property` = `static` \| `strafe` | Aim-training target |

Objects may also carry `properties`: a list of `{"key", "value"}` pairs for custom metadata.

### Brushes

- **Box:** `x, y, z, w, d, h`. `slope_height` raises the top along +X.
- **Convex solid:** additionally `planes`, a list of `{"nx", "ny", "nz", "distance"}` in
  world space. A point `p` is inside when `dot(n, p) <= distance` for every plane. At
  least four planes enclosing a volume are required; otherwise the box is used.
- **Per-face textures:** `faces`, parallel to `planes` (same order and length):

```json
"faces": [
  {"material": "brick", "offset_u": 0.0, "offset_v": 0.0,
   "scale_u": 1.0, "scale_v": 1.0, "rotation": 0.0}
]
```

  An empty `material` uses the brush's `material`. UVs are world-aligned: the face is
  projected along its dominant axis, one texture tile per 64 units, then rotated
  (degrees), divided by scale and shifted by the offset (in tiles). Scales are clamped
  to 0.01–100 on load.

### Special materials

`clip`, `playerclip` and `nodraw` brushes collide but are not drawn. Maps whose art
comes from glTF props use `clip` brushes for collision.

## OSBSP1 package (`.bsp`)

```powershell
openstrike_bsp_compiler.exe assets\maps\default.wmap assets\maps\default.bsp
```

The compiler loads and validates the `.wmap`, builds a deterministic axis-aligned
brush BSP tree, and writes the package. All integers are little-endian.

| Field | Size (bytes) | Meaning |
|---|---:|---|
| magic | 8 | `OSBSP1\0\0` |
| version | 4 | `1` |
| payload_size | 4 | Length of the embedded `.wmap` JSON |
| node_count | 4 | Number of BSP nodes |
| brush_index_count | 4 | Number of leaf brush indices |
| payload_checksum | 8 | FNV-1a of the payload |
| tree_checksum | 8 | FNV-1a of nodes + brush indices |
| payload | payload_size | The validated `openstrike-wmap` JSON |
| nodes | node_count × 24 | BSP nodes (below) |
| brush_indices | brush_index_count × 4 | Brush indices referenced by leaves |

BSP node (24 bytes): `front` int32 (−1 = leaf), `back` int32 (−1 = leaf),
`first_brush` uint32, `brush_count` uint32, `axis` uint8, 3 bytes padding,
`distance` float32.

The loader rejects wrong magic or version, truncated sections, oversized counts and
checksum mismatches. Not yet included: compiled visibility (PVS), lightmaps, navmesh.
The server currently filters opponent snapshots with runtime wall/smoke line-of-sight checks;
this is independent of the OSBSP1 brush-centre tree and does not provide renderer occlusion.

## Importing from TrenchBroom

1. In TrenchBroom, create a map (Quake or Valve 220 format) and load
   `assets/maps/openstrike.fgd` as the entity definition file.
2. Entity classes: `info_player_terrorist`, `info_player_counterterrorist`,
   `func_bomb_target` (`site` = A/B), `func_buyzone` (`team` = both/T/CT), `light`,
   `prop_static`, `func_detail` (render-only).
3. Convert and play:

```powershell
openstrike_map_compiler.exe assets\maps\os_example.map assets\maps\os_example.wmap
openstrike.exe --map assets\maps\os_example.wmap
```

Convex brushes import as convex solids; entities, zones, lights and props are preserved.
