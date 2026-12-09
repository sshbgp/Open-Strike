# Viewmodel tasks

See `std-vm.md` for the frozen contract and target skeleton.

## Rules

- Original arms only. No CS:GO/CS2 models.
- 5 fingers, proper grips (rifle C-clamp, pistol two-hand, knife fist).
- Dedicated `game/viewmodel/` folder.

## Status

- Research and dimensions done.
- Hand mesh exists (`tools/blender/build_hand.py`).
- Finger contact improved.
- Remaining: thumbs, sleeves (CT/T), natural arm angles, per-weapon grip points.

## Target bones

`pelvis`, `spine_01..03`, `neck_01`, `head`, `clavicle_l/r`, `upperarm_l/r`, `lowerarm_l/r`, `hand_l/r`, fingers.

## Frozen offsets

Classic: 68 FOV, `2.5 0 -1.5`
