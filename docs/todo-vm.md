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
  ORM textures. The cloth maps now use a finer woven surface; the sleeve profiles have a tapered
  shoulder finish, team-specific cuff shaping, and low-profile reinforcement panels. All 37
  viewmodel GLBs were regenerated in the live Blender session. The client selects the
  server-assigned team's geometry; gloves and fingers stay shared. Legacy shared sleeves retain
  the color-tint fallback. All 37 pass the asset and muzzle-placement tests; the dual-Berettas
  build skips Blender 5.3's malformed micro-bevel on its Boolean-cut slide and frame.
- Blender authoring bakes natural arm angles and weapon-specific holds: rifle C-clamp, pistol
  two-hand, and one-handed knife fist. `assets_src/viewmodel_holds/` supports per-weapon tuning.
- Live Blender review covered the AK rifle hold and Glock two-hand hold; the Glock fingertip
  contact solve reported 1.3-1.5 mm skin gaps on both hands.
- Research and dimensions done.
- Hand mesh exists (`tools/blender/build_hand.py`).
- Finger contact improved.
- The default character source and export now use all five three-joint finger chains. This
  corrects the former two-joint skeleton, but the exported body remains placeholder mannequin
  art and is not final character-model sign-off.
- The Blender export add-on now requires Blender 5.3.0 or newer and validates canonical
  viewmodel and character bone chains. See [blender-5.3.md](blender-5.3.md).
- Distal nail detail now uses supported finger-surface loops instead of open overlay patches;
  the hand builder reports and rejects open/non-manifold edges. This is a topology check, not
  visual sign-off: realistic silhouette and no-clipping grip review remain open.
- Remaining: visual QA across the full weapon roster and wiring upper-body aim/twist into
  animation.

## Target bones

`pelvis`, `spine_01..03`, `neck_01`, `head`, `clavicle_l/r`, `upperarm_l/r`, `lowerarm_l/r`, `hand_l/r`, fingers.

## Frozen offsets

Classic: 68 FOV, `2.5 0 -1.5`
