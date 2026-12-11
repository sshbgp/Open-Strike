# Viewmodel & Character

Target: CS2 Classic feel. Exact space and offsets must be preserved.

## Frozen contract

- Horizontal FOV on 4:3 (hor+)
- Classic preset: 68 FOV, offsets `2.5 0 -1.5`
- Axes: +X right, +Y forward, +Z up
- Eye origin in Blender

## Current problems

- `assets/models/characters/default.glb` is still development mannequin art, not a finished
  player character.
- First-person grip, clipping, and animation quality still need visual sign-off across the
  weapon roster; see [todo-vm.md](todo-vm.md).
- Upper-body aim/twist is not yet wired into the animation path.

## Target implementation

- Dedicated `game/viewmodel/` folder.
- Proper skeleton with UE-style bone names:
  - `pelvis`
  - `spine_01`, `spine_02`, `spine_03`
  - `neck_01`
  - `head`
  - `clavicle_l` / `clavicle_r`
  - `upperarm_l` / `upperarm_r`
  - `lowerarm_l` / `lowerarm_r`
  - `hand_l` / `hand_r`
  - finger bones
- Upper-body layering and aim twist.
- Foot planting where relevant.
- Per-weapon hand holds (rifle C-clamp, pistol two-hand, knife fist).
- Working arms + sleeves (separate CT and T versions).
- Hands: 5 fingers, 3 joints each, proper thumbs, no fingers inside the mesh.

## Commands

```
viewmodel_fov
viewmodel_offset_x / y / z
viewmodel_preset   # 1 Desktop, 2 Couch, 3 Classic
vm                 # print current settings
```

See `todo-vm.md` for open tasks.
See [blender-5.3.md](blender-5.3.md) for the authoring and export contract.
