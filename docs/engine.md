# Engine notes

Briscard: C++26, D3D11, basic PBR (GGX/Smith/Schlick).

## Current gaps

- No dynamic local lights
- No SSAO
- No light probes
- Basic shadows only
- No proper lightmaps yet
- Weapon and map lighting still need work

## Map format

Current: OSBSP1 `.bsp` (brush tree).  
Long-term: move away from classic BSP. Prefer mesh-based or BVH.  
Editable format remains `.wmap` (JSON).

## Priorities

1. Fix viewmodel / character / skeleton
2. Finish weapon geometry and detail
3. Improve lighting (dynamic lights, SSAO, probes)
4. Clean console + config system
5. Map format direction
