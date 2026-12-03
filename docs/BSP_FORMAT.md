# Open-Strike OSBSP1 Map Package

Open-Strike uses an original compiled map container with the `.bsp` extension.
It is **not** a Valve/Source BSP and does not read Valve assets or formats.

## Compiler

```powershell
.\build\windows-gcc-debug\tools\bsp_compiler\openstrike_bsp_compiler.exe `
  assets\maps\os_foundry.wmap assets\maps\os_foundry.bsp
```

The compiler:

1. Loads and validates the `.wmap` source.
2. Builds a deterministic axis-aligned brush BSP tree.
3. Embeds the validated map JSON plus the tree and brush-index order.
4. Writes payload and tree FNV-1a checksums.

Runtime maps may still be loaded directly from `.wmap` for fast iteration.
Production/default maps use `.bsp`. Wrench Map > Playtest compiles the current
document to a sibling `.bsp` before launching the server/client.

## Binary layout

All integers are little-endian.

| Field | Size | Meaning |
|---|---:|---|
| magic | 8 | `OSBSP1\0\0` |
| version | 4 | currently `1` |
| payload_size | 4 | embedded `.wmap` JSON byte count |
| node_count | 4 | BSP node count |
| brush_index_count | 4 | leaf brush-index count |
| payload_checksum | 8 | FNV-1a of embedded JSON |
| tree_checksum | 8 | FNV-1a of nodes + brush indices |
| payload | variable | original validated `openstrike-wmap` JSON |
| nodes | node_count × 24 | brush BSP nodes |
| brush_indices | brush_index_count × 4 | runtime brush indices |

Node layout (24 bytes):

| Field | Size |
|---|---:|
| front | 4 (int32, -1 for leaf) |
| back | 4 (int32, -1 for leaf) |
| first_brush | 4 |
| brush_count | 4 |
| axis | 1 |
| padding | 3 |
| distance | 4 (float32) |

## Validation

The loader rejects wrong magic/version, truncated sections, oversized counts, and
payload/tree checksum mismatches. The asset validator also checks `.bsp` packages.

## Not yet included

- Compiled PVS/leaf visibility.
- Lightmaps.
- Navmesh.
- External asset dependency cooking.
