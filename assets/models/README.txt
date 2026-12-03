# Open-Strike models

`vm_knife.glb`, `vm_m9.glb` and `vm_ak47.glb` are original/CC0 combined viewmodels:
one skinned arm mesh, a 3-joint rig, and `idle`, `walk`, `fire`, `reload` clips.
The M9 and AK variants attach CC0 weapon meshes from `external/` to the generated arm
rig.

Regenerate them with Blender 5.3:

```powershell
%USERPROFILE%\tools\blender-5.3.0\blender-5.3.0-windows-x64\blender.exe `
  --background --python tools/blender/create_viewmodel.py
```

Switch at runtime in the console:

```text
viewmodel knife
viewmodel m9
viewmodel ak47
```

The engine loads them with cgltf and CPU-skins them. Production viewmodels should use
the shared `vm_rig` / `weapon_socket` conventions in `docs/CONTENT_WORKFLOW.txt`.
