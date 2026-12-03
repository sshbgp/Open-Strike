"""
Open-Strike viewmodel exporter (run inside Blender's Scripting tab).

Usage:
  1. Select the armature + meshes that make up the viewmodel.
  2. Run this script.
  3. Output: assets/models/vm_<name>.glb

Conventions:
  - One armature named "vm_rig" (recommended).
  - A bone named "weapon_socket" for attaching a separate weapon model.
  - Actions: idle, walk, run, draw, fire, reload, inspect.
  - No root motion; camera-space viewmodel.
  - 30 or 60 fps actions; loop idle/walk/run.
"""

import os

import bpy

PROJECT_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUTPUT_DIR = os.path.join(PROJECT_ROOT, "assets", "models")


def main():
    selected = list(bpy.context.selected_objects)
    armatures = [o for o in selected if o.type == "ARMATURE"]
    if not armatures:
        raise RuntimeError("Select the viewmodel armature before exporting.")
    armature = armatures[0]

    if not any(o.type == "MESH" for o in selected):
        raise RuntimeError("Select at least one skinned mesh with the armature.")

    bone_names = {b.name for b in armature.data.bones}
    if "weapon_socket" not in bone_names:
        print(
            "WARNING: no 'weapon_socket' bone; weapon attachment will need a fallback."
        )

    actions = sorted({a.name for a in bpy.data.actions})
    print("Actions:", ", ".join(actions) if actions else "(none)")
    for required in ("idle",):
        if required not in actions:
            print(f"WARNING: missing recommended action '{required}'.")

    os.makedirs(OUTPUT_DIR, exist_ok=True)
    name = armature.name.removeprefix("vm_rig") or "viewmodel"
    output = os.path.join(OUTPUT_DIR, f"vm_{name}.glb")

    bpy.ops.export_scene.gltf(
        filepath=output,
        export_format="GLB",
        use_selection=True,
        export_apply=True,
        export_animations=True,
        export_animation_mode="ACTIONS",
        export_skins=True,
        export_yup=True,
        export_cameras=False,
        export_lights=False,
    )
    print(f"Exported {output}")

    scene_scale = bpy.context.scene.unit_settings.scale_length
    if abs(scene_scale - 1.0) > 1e-6:
        print(f"NOTE: Blender unit scale is {scene_scale}; document the conversion.")


if __name__ == "__main__":
    main()
