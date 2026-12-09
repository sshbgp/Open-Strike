# Viewmodel tasks

See `std-vm.md` for the frozen contract and target skeleton.

## Rules

- Original arms only. No CS:GO/CS2 models.
- 5 fingers, proper grips (rifle C-clamp, pistol two-hand, knife fist).
- Dedicated `game/viewmodel/` folder.

## Status

- Canonical humanoid hierarchy and viewmodel controller scaffold implemented. All 37 exported
  viewmodel rigs use `lowerarm_l/r`, regenerated in Blender, and are tested for weighted arm,
  hand, and five-finger/three-joint chains. The glTF loader maps legacy `forearm_l/r` joints.
- The client now renders the authored arms + hands + weapon rigs for all 37 viewmodel assets.
  The viewmodel controller feeds the live renderer with the configured FOV and offsets; its
  Classic defaults remain 68 FOV and `2.5 0 -1.5`. Rigs without arm/hand chains are rejected
  from the animated path instead of using the character mannequin.
- Blender now exports separate CT/T sleeve meshes with team-specific PBR base-color, normal, and
  ORM textures. The client selects the server-assigned team's geometry; gloves and fingers stay
  shared. Legacy shared sleeves retain the color-tint fallback.
- Blender authoring bakes natural arm angles and weapon-specific holds: rifle C-clamp, pistol
  two-hand, and one-handed knife fist. `assets_src/viewmodel_holds/` supports per-weapon tuning.
- Research and dimensions done.
- Hand mesh exists (`tools/blender/build_hand.py`).
- Finger contact improved.
- Remaining: visual QA of each grip and wiring upper-body aim/twist into animation.

## Target bones

`pelvis`, `spine_01..03`, `neck_01`, `head`, `clavicle_l/r`, `upperarm_l/r`, `lowerarm_l/r`, `hand_l/r`, fingers.

## Frozen offsets

Classic: 68 FOV, `2.5 0 -1.5`
