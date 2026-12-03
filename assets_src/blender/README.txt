# Blender viewmodel sources

This folder is for `.blend` templates and scripts that produce runtime glTF assets
under `assets/models/`.

## Planned template (`viewmodel_base.blend`)

- Armature `vm_rig`, Z-up in Blender, exported Y-up.
- Bone chain: `camera_root` -> `arms_root` -> upper arms -> forearms -> hands.
- Socket bone: `weapon_socket` (right hand or configured hand).
- Separate meshes:
  - `vm_arms` (shared arms/gloves)
  - `vm_knife`, `vm_rifle` (weapon meshes; attach to socket)
- Actions: `idle`, `walk`, `run`, `draw`, `fire`, `reload`, `inspect`,
  `knife_slash`, `knife_stab`.
- No root motion; viewmodel stays camera-space.

## Export

Use `tools/blender/export_viewmodel.py` from Blender's Scripting tab with the
armature and skinned meshes selected. Output goes to `assets/models/vm_<name>.glb`.

## Scale

Engine units are inches. Author in meters in Blender; the importer will convert
meters to engine units (x39.37). Keep a consistent scale and test one box against
map geometry before doing detail work.
