"""Build one Marseille-style apartment block for the masilia map and export it as GLB.

Units: wmap units (1 unit = 1 inch), Z up, origin at the footprint's min corner, so the
prop sits on the map at the same position as the nodraw collision brush.
Run headless:  blender -b --python tools/blender/build_masilia_block.py -- <out.glb> [facade_diff.jpg]
"""
import bpy
import sys

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
OUT = argv[0] if argv else "panier_block.glb"
FACADE_TEX = argv[1] if len(argv) > 1 else None

W, D = 420.0, 260.0          # footprint (x, y)
STOREY = 144.0               # floor height
FLOORS = 4
H = STOREY * FLOORS          # 576, top of the walls
WIN_W, WIN_H, WIN_Z = 56.0, 84.0, 40.0

bpy.ops.wm.read_factory_settings(use_empty=True)


def mat(name, rgba, rough=0.8, tex=None):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    bsdf = m.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = rgba
    bsdf.inputs["Roughness"].default_value = rough
    if tex:
        img = bpy.data.images.load(tex)
        node = m.node_tree.nodes.new("ShaderNodeTexImage")
        node.image = img
        m.node_tree.links.new(node.outputs["Color"], bsdf.inputs["Base Color"])
    return m


M_FACADE = mat("facade", (0.85, 0.80, 0.70, 1), 0.9, FACADE_TEX)
M_GLASS = mat("glass", (0.05, 0.09, 0.13, 1), 0.08)
M_FRAME = mat("frame", (0.85, 0.85, 0.82, 1), 0.5)
M_SHUTTER = mat("shutter", (0.12, 0.30, 0.32, 1), 0.7)
M_CONCRETE = mat("concrete", (0.6, 0.6, 0.58, 1), 0.9)
M_ROOF = mat("roof", (0.18, 0.12, 0.10, 1), 0.9)
M_SHOP = mat("shopfront", (0.10, 0.10, 0.11, 1), 0.3)
M_AWNING = mat("awning", (0.55, 0.12, 0.10, 1), 0.7)


def box(name, x0, y0, z0, sx, sy, sz, m):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=(x0 + sx / 2, y0 + sy / 2, z0 + sz / 2))
    o = bpy.context.active_object
    o.name = name
    o.scale = (sx, sy, sz)
    bpy.ops.object.transform_apply(scale=True)
    o.data.materials.append(m)
    return o


parts = []
# Shell: the facade volume (its UVs cover the whole block, good enough for a plaster texture).
parts.append(box("shell", 0, 0, 0, W, D, H, M_FACADE))
# Cornice and roof parapet.
parts.append(box("cornice", -6, -6, H, W + 12, D + 12, 18, M_CONCRETE))
parts.append(box("roof", 0, 0, H + 18, W, D, 4, M_ROOF))
for x0, y0, sx, sy in ((0, 0, W, 8), (0, D - 8, W, 8), (0, 0, 8, D), (W - 8, 0, 8, D)):
    parts.append(box("parapet", x0, y0, H + 22, sx, sy, 14, M_CONCRETE))

# Ground floor: shopfront glass, a stone base and a striped awning on each front.
parts.append(box("base", -4, -4, 0, W + 8, 6, 14, M_CONCRETE))
for i in range(4):
    x0 = 24 + i * 96
    parts.append(box("shop_glass", x0, -2, 16, 72, 2, 96, M_SHOP))
    parts.append(box("awning", x0 - 6, -16, 118, 84, 16, 6, M_AWNING))

# Windows on the front (y = 0) and back (y = D) faces, every floor above the shops.
for face_y, out in ((0.0, -1.0), (D, 1.0)):
    for f in range(1, FLOORS):
        z0 = f * STOREY + WIN_Z - STOREY * 0.0
        for i in range(5):
            x0 = 42 + i * 84 - WIN_W / 2
            # Recessed frame and glass.
            parts.append(box("frame", x0 - 4, face_y - (4 if out < 0 else 0), z0 - 4, WIN_W + 8, 4, WIN_H + 8, M_FRAME))
            parts.append(box("glass", x0, face_y - (1 if out < 0 else -1) + (0 if out < 0 else 0), z0, WIN_W, 2, WIN_H, M_GLASS))
            # Shutters either side, on the top three floors.
            if f >= 1:
                parts.append(box("shutter", x0 - 14, face_y - (2 if out < 0 else -2), z0, 12, 3, WIN_H, M_SHUTTER))
                parts.append(box("shutter", x0 + WIN_W + 2, face_y - (2 if out < 0 else -2), z0, 12, 3, WIN_H, M_SHUTTER))
        # Window sill ledge.
        parts.append(box("sill", 36, face_y - (6 if out < 0 else 0), f * STOREY + WIN_Z - 6, 348, 6, 6, M_CONCRETE))

# Balconies on the second floor of the front: a slab with a railing.
for i in range(2):
    x0 = 56 + i * 180
    z0 = 2 * STOREY - 4
    parts.append(box("balcony", x0, -26, z0, 110, 26, 6, M_CONCRETE))
    parts.append(box("rail_top", x0, -26, z0 + 6, 110, 2, 4, M_FRAME))
    parts.append(box("rail_front", x0, -26, z0 + 6, 110, 2, 4, M_FRAME))

# Join everything into one object for export.
bpy.ops.object.select_all(action="DESELECT")
for o in parts:
    o.select_set(True)
bpy.context.view_layer.objects.active = parts[0]
bpy.ops.object.join()
root = bpy.context.active_object
root.name = "panier_block"
bpy.ops.object.transform_apply(location=False, rotation=False, scale=False)
bpy.ops.export_scene.gltf(filepath=OUT, export_format="GLB", use_selection=True, export_apply=True)
print("EXPORTED", OUT, "parts", len(parts), "bounds", tuple(round(v, 1) for v in (W, D, H + 36)))
