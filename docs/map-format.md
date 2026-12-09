# Map formats

| File | Role |
|------|------|
| `.wmap` | Editable JSON source |
| `.bsp` (OSBSP1) | Current compiled format |

Long-term: stop using classic BSP. Prefer mesh-based or BVH.  
Suggested future extension: `.omap` or `.omapc`. See `engine.md`.

## Units

- 1 unit = 1 inch
- Blender metres → 39.37 scale
- Z is up
- Player hull: 32×32, 72 tall standing / 54 crouched

## `.wmap`

JSON with brushes (box or convex), spawns, bombsites, buyzones, lights, props.

## OSBSP1 (current)

Compiled package with brush tree. Original format, not Valve BSP.

See the full format details in the previous version if needed for implementation.
