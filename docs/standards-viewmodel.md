# Viewmodel Standards

Target: CS2 Classic feel. Exact space and offsets must be preserved.

## Space Contract (frozen)

- Horizontal FOV on 4:3 (hor+)
- Classic preset: 68 FOV, offsets `2.5 0 -1.5`
- Axes: +X right, +Y forward, +Z up
- Eye origin in Blender

## Current Problems

- Character model, skeleton, and viewmodel are broken.
- Mannequin fallback.
- Incomplete arms / hands / fingers / sleeves.

## Target Implementation

- Dedicated `game/viewmodel/` folder.
- Proper skeleton (UE-style bone names: pelvis, spine_01..03, neck_01, head, clavicle, upperarm, etc.).
- Upper-body layering, aim twist, foot planting where relevant.
- Per-weapon hand holds.
- Working arms + sleeves.

## Commands

- `viewmodel_fov`
- `viewmodel_offset_x` / `_y` / `_z`
- `viewmodel_preset` (1 Desktop, 2 Couch, 3 Classic)
- `vm` — print current settings

See `docs/TODO-viewmodel-arms.md` and `docs/viewmodel-arms-research.md` for open work.
