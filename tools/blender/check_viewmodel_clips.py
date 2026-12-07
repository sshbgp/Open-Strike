"""Scans every viewmodel glb and every animation clip for stretched or exploded vertices.
  blender -b --python tools/blender/check_viewmodel_clips.py -- <dir with viewmodel glbs>
Prints "CLIP <file> clips N worst K": K must be 0 (vertices further than 2.5 m from the eye)."""
import bpy, sys, glob, os
root = sys.argv[sys.argv.index("--") + 1]
for glb in sorted(glob.glob(os.path.join(root, "*.glb"))):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=glb)
    o = next((o for o in bpy.context.scene.objects if o.type == 'MESH' and o.vertex_groups), None)
    rig = o.find_armature() if o else None
    if not rig or not rig.animation_data:
        print("CLIP", os.path.basename(glb), "static"); continue
    acts = list(bpy.data.actions); worst = 0; bad_clip = ""
    for act in acts:
        rig.animation_data.action = act
        a, b = int(act.frame_range[0]), int(act.frame_range[1])
        for f in range(a, b + 1, max(1, (b - a) // 6)):
            bpy.context.scene.frame_set(f)
            ev = o.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
            n = sum(1 for v in ev.vertices if v.co.length > 2.5)
            if n > worst: worst, bad_clip = n, f"{act.name}@{f}"
    print("CLIP", os.path.basename(glb), "clips", len(acts), "worst", worst, bad_clip)
