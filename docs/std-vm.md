# Viewmodel

Target: CS2 Classic feel. Exact space and offsets must be preserved.

## Frozen contract

- Horizontal FOV on 4:3 (hor+)
- Classic preset: 68 FOV, offsets `2.5 0 -1.5`
- Axes: +X right, +Y forward, +Z up
- Eye origin in Blender

## Current problems

- Character model, skeleton, and viewmodel are broken.
- Mannequin fallback.
- Incomplete arms / hands / fingers / sleeves.

## Target

- Dedicated `game/viewmodel/` folder.
- Proper skeleton (UE-style bone names: pelvis, spine_01..03, neck_01, head, clavicle, upperarm, etc.).
- Upper-body layering, aim twist.
- Per-weapon hand holds.
- Working arms + sleeves (CT and T versions).

## Commands

```
viewmodel_fov
viewmodel_offset_x / y / z
viewmodel_preset   # 1 Desktop, 2 Couch, 3 Classic
vm                 # print current settings
```

See `todo-vm.md` for open tasks.
