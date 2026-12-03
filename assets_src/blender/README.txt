# Blender viewmodel sources

This folder is for `.blend` templates and scripts that produce runtime glTF assets
under `assets/models/`.

## Planned template (`viewmodel_base.blend`)

- Armature `vm_rig`, Z-up in Blender, exported Y-up.
- Bone chain: `camera_root` -> `arms_root` -> upper arms -> forearms -> hands.
- Socket bone: `weapon_socket` (right hand or configured hand).
- Separate meshes:
  - `fp_arms` (shared arms/gloves)
  - `w_rifle`, `w_pistol` (third-person weapon meshes attached to sockets)
- Actions: `idle`, `walk`, `run`, `draw`, `fire`, `reload`, `inspect`.
- No root motion; viewmodel stays camera-space.

## Export

Use `tools/blender/export_viewmodel.py` from Blender's Scripting tab with the
armature and skinned meshes selected. Output goes to `assets/models/fp_<name>.glb`.

## Scale

Engine units are inches. Author in meters in Blender; the importer will convert
meters to engine units (x39.37). Keep a consistent scale and test one box against
map geometry before doing detail work.
