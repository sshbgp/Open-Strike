"""First-person arms from an MPFB human (CC0 output; MPFB add-on from extensions.blender.org),
posed onto a weapon with IK and an automatic finger grip, then baked so the hold is the rest pose.

build_arms(weapon_meshes, hands) -> (bones, mesh)
  weapon_meshes: weapon objects already in view space (right +X, forward +Y, up +Z, camera at 0).
  hands: {"r"|"l": dict(grip=Vector, fingers=Vector, palm=Vector, shoulder=Vector, pole=Vector)}
         grip: palm centre; fingers: wrist->knuckle direction; palm: palm normal (toward the gun).
  bones: [(name, head, tail, z_axis, parent_name)] in view space ("lowerarm" renamed "forearm").
  mesh:  sleeve + glove arm mesh with vertex groups named after those bones.
"""
import math

import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

FINGERS = ("index", "middle", "ring", "pinky", "thumb")
KEEP = ("upperarm", "lowerarm", "hand") + FINGERS
EYE = Vector((0.0, -0.09, 1.60))  # MPFB default human, facing -Y


def _human():
    from bl_ext.blender_org.mpfb.services.humanservice import HumanService
    mesh = HumanService.create_human()
    HumanService.add_builtin_rig(mesh, "game_engine", import_weights=True)
    rig = mesh.parent if mesh.parent and mesh.parent.type == 'ARMATURE' else \
        next(o for o in bpy.context.scene.objects if o.type == 'ARMATURE')
    for mod in list(mesh.modifiers):
        if mod.type != 'ARMATURE':
            mesh.modifiers.remove(mod)
    # Into view space: turn to face +Y, eye at the origin.
    turn = Matrix.Rotation(math.pi, 4, 'Z')
    rig.matrix_world = Matrix.Translation(-(turn @ EYE)) @ turn
    for o in (rig, mesh):
        bpy.ops.object.select_all(action='DESELECT')
        o.select_set(True)
        bpy.context.view_layer.objects.active = o
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    return rig, mesh


def _palm_local(rig, side):
    """Palm normal in hand-bone space, from the finger layout (radial = toward the thumb)."""
    b = rig.data.bones
    hand = b["hand_" + side]
    radial = b["index_01_" + side].head_local - b["pinky_01_" + side].head_local
    along = (b["middle_01_" + side].head_local - hand.head_local).normalized()
    palm = radial.cross(along) if side == "r" else along.cross(radial)
    return hand.matrix_local.to_3x3().inverted() @ palm.normalized()


def _orient(rig, side, fingers, palm):
    pb = rig.pose.bones["hand_" + side]
    local_y = Vector((0, 1, 0))
    local_p = _palm_local(rig, side)
    local_p = (local_p - local_y * local_p.dot(local_y)).normalized()
    f = fingers.normalized()
    p = (palm - f * palm.dot(f)).normalized()
    world = Matrix((f, p, f.cross(p))).transposed()
    local = Matrix((local_y, local_p, local_y.cross(local_p))).transposed()
    rot = world @ local.inverted()
    head = pb.matrix.translation.copy()
    pb.matrix = Matrix.Translation(head) @ rot.to_4x4()
    bpy.context.view_layer.update()


def _grip_fingers(rig, side, bvh, palm):
    """Curls every finger joint until the segment touches the weapon (or 95 degrees)."""
    for finger in FINGERS:
        for j in ("01", "02", "03"):
            pb = rig.pose.bones.get(f"{finger}_{j}_{side}")
            if pb is None:
                continue
            # Curl sign: the one that moves the tip toward the palm side.
            tip = pb.tail.copy()
            pb.rotation_mode = 'XYZ'
            pb.rotation_euler.x = math.radians(10)
            bpy.context.view_layer.update()
            sign = 1.0 if (pb.tail - tip).dot(palm) > 0 else -1.0
            pb.rotation_euler.x = 0.0
            for step in range(0, 96, 3):
                pb.rotation_euler.x = sign * math.radians(step)
                bpy.context.view_layer.update()
                head, tail = pb.head, pb.tail
                d = tail - head
                hit = bvh.ray_cast(head, d.normalized(), d.length + 0.009)
                near = bvh.find_nearest(tail, 0.009)
                if hit[0] is not None or near[0] is not None:
                    break


def build_arms(weapon_meshes, hands):
    rig, mesh = _human()
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='POSE')
    depsgraph = bpy.context.evaluated_depsgraph_get()
    tris_v, tris_f = [], []
    for o in weapon_meshes:
        ev = o.evaluated_get(depsgraph)
        base = len(tris_v)
        tris_v += [o.matrix_world @ v.co for v in ev.data.vertices]
        tris_f += [[base + i for i in p.vertices] for p in ev.data.polygons]
    bvh = BVHTree.FromPolygons(tris_v, tris_f)
    targets = []
    for side, h in hands.items():
        # Shoulder: move the clavicle so the upper arm starts where asked (body is discarded).
        clav = rig.pose.bones["clavicle_" + side]
        delta = Vector(h["shoulder"]) - rig.pose.bones["upperarm_" + side].head
        clav.matrix = Matrix.Translation(delta) @ clav.matrix
        bpy.context.view_layer.update()
        f, p = Vector(h["fingers"]).normalized(), Vector(h["palm"]).normalized()
        wrist = Vector(h["grip"]) - f * 0.075 - p * 0.03
        for name, at in (("ik", wrist), ("pole", Vector(h["pole"]))):
            e = bpy.data.objects.new(f"fp_{name}_{side}", None)
            bpy.context.scene.collection.objects.link(e)
            e.location = at
            targets.append(e)
        ik = rig.pose.bones["lowerarm_" + side].constraints.new('IK')
        ik.target, ik.pole_target = targets[-2], targets[-1]
        ik.chain_count = 2
        ik.pole_angle = math.radians(-90)
    bpy.context.view_layer.update()
    for side, h in hands.items():  # freeze IK, then orient hands and grip
        chain = [rig.pose.bones["upperarm_" + side], rig.pose.bones["lowerarm_" + side]]
        solved = [pb.matrix.copy() for pb in chain]
        for c in list(chain[1].constraints):
            chain[1].constraints.remove(c)
        for pb, m in zip(chain, solved):
            pb.matrix = m
            bpy.context.view_layer.update()
        _orient(rig, side, Vector(h["fingers"]), Vector(h["palm"]))
        _grip_fingers(rig, side, bvh, Vector(h["palm"]).normalized())
    bpy.ops.object.mode_set(mode='OBJECT')
    # Bake: posed mesh becomes the mesh, posed skeleton becomes the rest skeleton.
    bpy.ops.object.select_all(action='DESELECT')
    bpy.context.view_layer.objects.active = mesh
    mesh.select_set(True)
    if mesh.data.shape_keys:  # MPFB body shape keys: keep the current mix
        bpy.ops.object.shape_key_remove(all=True, apply_mix=True)
    bpy.ops.object.modifier_apply(modifier=next(m.name for m in mesh.modifiers if m.type == 'ARMATURE'))
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='POSE')
    bpy.ops.pose.armature_apply(selected=False)
    bpy.ops.object.mode_set(mode='OBJECT')
    # Keep only arms: vertices whose strongest group is an arm/hand/finger bone.
    # Only real bone groups count (MPFB also has "body", region and helper groups at weight 1);
    # helper geometry (eyes, teeth, joint cubes) is removed outright.
    bone_names = {b.name for b in rig.data.bones}
    bone_groups = {g.index for g in mesh.vertex_groups if g.name in bone_names}
    keep = {g.index for g in mesh.vertex_groups if g.name in bone_names and g.name.startswith(KEEP)}
    helper = {g.index for g in mesh.vertex_groups if g.name in ("HelperGeometry", "JointCubes")}
    import bmesh
    bm = bmesh.new()
    bm.from_mesh(mesh.data)
    layer = bm.verts.layers.deform.active

    def owner(v):
        weights = [(g, w) for g, w in v[layer].items() if g in bone_groups]
        return max(weights, key=lambda gw: gw[1])[0] if weights else None
    drop = [v for v in bm.verts if any(g in helper for g in v[layer].keys()) or owner(v) not in keep]
    bmesh.ops.delete(bm, geom=drop, context='VERTS')
    bm.to_mesh(mesh.data)
    bm.free()
    for g in list(mesh.vertex_groups):
        if g.name not in bone_names or not g.name.startswith(KEEP):
            mesh.vertex_groups.remove(g)
        elif g.name.startswith("lowerarm"):
            g.name = g.name.replace("lowerarm", "forearm")
    # Materials: glove on hands/fingers, sleeve elsewhere.
    sleeve = bpy.data.materials.get("os_arms_sleeve") or bpy.data.materials.new("os_arms_sleeve")
    glove = bpy.data.materials.get("os_arms_glove") or bpy.data.materials.new("os_arms_glove")
    for m, rgba in ((sleeve, (0.10, 0.11, 0.12, 1)), (glove, (0.035, 0.035, 0.035, 1))):
        m.diffuse_color = rgba
        m.use_nodes = True
        bsdf = next(n for n in m.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
        bsdf.inputs["Base Color"].default_value = rgba
        bsdf.inputs["Roughness"].default_value = 0.8
    mesh.data.materials.clear()
    mesh.data.materials.append(sleeve)
    mesh.data.materials.append(glove)
    gloved = {g.index for g in mesh.vertex_groups if g.name.startswith(("hand",) + FINGERS)}
    for poly in mesh.data.polygons:
        weights = {}
        for vi in poly.vertices:
            for ge in mesh.data.vertices[vi].groups:
                weights[ge.group] = weights.get(ge.group, 0) + ge.weight
        top = max(weights, key=weights.get) if weights else None
        poly.material_index = 1 if top in gloved else 0
        poly.use_smooth = True
    bones = []
    for b in rig.data.bones:
        if b.name.startswith(KEEP):
            parent = b.parent.name if b.parent and b.parent.name.startswith(KEEP) else None
            rename = lambda n: n.replace("lowerarm", "forearm") if n else n  # noqa: E731
            bones.append((rename(b.name), b.head_local.copy(), b.tail_local.copy(),
                          b.matrix_local.to_3x3().col[2].copy(), rename(parent)))
    mesh.modifiers.clear()
    mesh.parent = None
    for o in [rig] + targets:
        bpy.data.objects.remove(o)
    mesh.name = "fp_arms"
    return bones, mesh
