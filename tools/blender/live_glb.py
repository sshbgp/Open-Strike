"""Show an exported glb in the live Blender session in its own collection ('preview_<name>'),
leaving the user's scene alone. exec() it through blender_bridge.py, then call show(path, name)."""
import bpy


def show(path, name):
    cname = "preview_" + name
    old = bpy.data.collections.get(cname)
    if old:
        for o in list(old.objects):
            bpy.data.objects.remove(o, do_unlink=True)
        bpy.data.collections.remove(old)
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    col = bpy.data.collections.new(cname)
    bpy.context.scene.collection.children.link(col)
    for o in set(bpy.data.objects) - before:
        for c in list(o.users_collection):
            c.objects.unlink(o)
        col.objects.link(o)
    return {"collection": cname, "objects": len(col.objects)}


def shot(path, focus_names=(), rot=(70, 0, 200), persp=True):
    """Frame the given objects (or the active collection) in every 3D view and save a screenshot."""
    import math
    from mathutils import Euler
    for o in bpy.context.view_layer.objects:
        o.select_set(o.name in focus_names)
    for win in bpy.context.window_manager.windows:
        for area in win.screen.areas:
            if area.type != 'VIEW_3D':
                continue
            sp = area.spaces[0]
            sp.shading.type = 'SOLID'
            sp.shading.light = 'STUDIO'
            sp.shading.color_type = 'MATERIAL'
            r3 = sp.region_3d
            r3.view_perspective = 'PERSP' if persp else 'ORTHO'
            r3.view_rotation = Euler([math.radians(a) for a in rot]).to_quaternion()
            reg = next(r for r in area.regions if r.type == 'WINDOW')
            with bpy.context.temp_override(window=win, area=area, region=reg):
                bpy.ops.view3d.view_selected()
                bpy.ops.screen.screenshot_area(filepath=path)
            return {"shot": path}
