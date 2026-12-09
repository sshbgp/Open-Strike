# Engine

Briscard: C++26, D3D11, basic PBR (GGX/Smith/Schlick) in `d3d11_mesh.hlsl`.

## Lighting — current state

- Sun + analytic sky only
- Basic PCF shadows
- ORM occlusion
- No dynamic local lights
- No SSAO
- No light probes
- No proper lightmaps

Weapon and map lighting still look unfinished.

## Lighting — target

- Dynamic local lights (point / spot)
- SSAO
- Light probes / ambient
- Better shadows
- Proper lightmaps for maps
- Improved weapon lighting in first person

## Map format

- Editable: `.wmap` (JSON)
- Compiled today: OSBSP1 `.bsp` (brush tree)
- Long-term: stop using classic BSP. Prefer mesh-based or BVH.
- Suggested compiled extension: `.omap` or `.omapc`

## Other gaps

- Viewmodel / character / skeleton broken (see `std-vm.md`)
- Weapon geometry still has square-ish areas and missing micro-detail
- Console output is inaccurate / noisy (see `std-console.md`)

## Priorities

1. Fix viewmodel / character / skeleton
2. Finish weapon geometry and external detail
3. Improve lighting (dynamic lights, SSAO, probes)
4. Clean console + config system
5. Move away from classic BSP
