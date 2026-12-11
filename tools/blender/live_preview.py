"""Show a built weapon in the live Blender session without touching the user's scene:
replaces only the collection 'preview_<id>'. Run through blender_bridge.py:
  exec(open(r'<this file>').read()); preview(r'<path to .blend>', '<id>')
"""
import bpy


def preview(path, wid):
    name = "preview_" + wid
    old = bpy.data.collections.get(name)
    if old:
        for o in list(old.objects):
            bpy.data.objects.remove(o, do_unlink=True)
        bpy.data.collections.remove(old)
    col = bpy.data.collections.new(name)
    bpy.context.scene.collection.children.link(col)
    with bpy.data.libraries.load(path) as (src, dst):
        dst.objects = [n for n in src.objects]
    for o in dst.objects:
        if o is not None and o.type == 'MESH':
            col.objects.link(o)
    return {"preview": name, "objects": len(col.objects)}
