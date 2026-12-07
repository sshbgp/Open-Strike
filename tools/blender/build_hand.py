"""Original first-person hand built from a traced flat-hand photo (assets/source/arms/hand.json).

Hand space: wrist at the origin, fingers along +Y, palm facing -Z (palm down), right hand
(thumb toward -X). Metaball capsules fuse palm, knuckles and finger segments into one smooth
surface; it is converted to a mesh and skinned to one bone per segment (automatic weights).
build(json_path) -> (armature, mesh). Works headless or live (blender_bridge.py).
"""
import json
import math

import bpy
from mathutils import Vector


def _points(spec):
    wx, wy = spec["wrist_px"]
    tx, ty = spec["middle_tip_px"]
    s = spec["hand_length_m"] / math.hypot(tx - wx, ty - wy)
    return lambda px: Vector(((px[0] - wx) * s, (wy - px[1]) * s, 0.0))


def build(json_path, name="hand_r"):
    spec = json.load(open(json_path))
    P = _points(spec)
    for o in [o for o in bpy.data.objects if o.name.startswith(name)]:
        bpy.data.objects.remove(o, do_unlink=True)
    mb = bpy.data.metaballs.new(name + "_mb")
    mb.resolution = 0.0025
    mb.threshold = 0.6
    ball = bpy.data.objects.new(name + "_mb", mb)
    bpy.context.scene.collection.objects.link(ball)

    def capsule(a, b, radius):
        e = mb.elements.new(type='CAPSULE')
        d = b - a
        e.co = (a + b) / 2
        e.radius = radius
        e.size_x = max(d.length / 2, 0.0005)
        e.rotation = d.to_track_quat('X', 'Z')
        e.stiffness = 2.0

    half_w = spec["palm_width_m"] / 2
    th = spec["palm_thickness_m"]
    knuckle_y = sum(P(f["base_px"]).y for k, f in spec["fingers"].items() if k != "thumb") / 4
    # Palm: a 3 x 3 grid of flat ellipsoids fills a squarer palm (heel narrower than the knuckles),
    # plus the thenar pad under the thumb and a soft knuckle row joining the finger roots.
    cx = sum(P(f["base_px"]).x for k, f in spec["fingers"].items() if k != "thumb") / 4
    for row, y in enumerate((0.022, knuckle_y * 0.5, knuckle_y - 0.018)):
        wide = half_w * (0.72 + 0.12 * row)
        for x in (cx - wide * 0.6, cx, cx + wide * 0.6):
            e = mb.elements.new(type='ELLIPSOID')
            e.co = Vector((x, y, 0.0))
            e.radius = 1.0
            e.size_x, e.size_y, e.size_z = wide * 0.6, knuckle_y * 0.36, th * 0.55
            e.stiffness = 2.0
    capsule(Vector((cx - half_w * 0.6, 0.02, -0.006)), Vector((cx - half_w * 0.8, 0.06, -0.006)), th * 0.7)
    ends = [P(spec["fingers"][k]["base_px"]) for k in ("index", "pinky") if k in spec["fingers"]]
    if len(ends) == 2:
        capsule(Vector((ends[0].x, knuckle_y - 0.006, 0.003)), Vector((ends[1].x, knuckle_y - 0.012, 0.003)), th * 0.42)
    bones = []
    for fname, f in spec["fingers"].items():
        a, b = P(f["base_px"]), P(f["tip_px"])
        if fname == "thumb":
            a = Vector((a.x, a.y, -0.008))  # thumb sits a little under the palm plane
        length = (b - a).length * (1.0 if fname == "thumb" else spec.get("finger_scale", 1.0))
        d = (b - a).normalized()
        r0 = f["width_m"] / 2 * 1.35  # a metaball surface sits well inside its radius
        start = a.copy()
        for i, frac in enumerate(f["segments"]):
            end = start + d * length * frac
            r = r0 * (1.0 - 0.08 * i)
            capsule(start, end, r)
            bones.append((f"{fname}_{i + 1:02d}", start.copy(), end.copy()))
            start = end
        if fname != "thumb":  # knuckle bulge
            capsule(a + Vector((0, -0.008, 0.003)), a + Vector((0, 0.002, 0.003)), r0 * 0.95)
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(ball.evaluated_get(dg))
    bpy.data.objects.remove(ball, do_unlink=True)
    mesh = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(mesh)
    for poly in me.polygons:
        poly.use_smooth = True

    arm_data = bpy.data.armatures.new(name + "_rig")
    rig = bpy.data.objects.new(name + "_rig", arm_data)
    bpy.context.scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='EDIT')
    hand = arm_data.edit_bones.new("hand")
    hand.head, hand.tail = Vector((0, 0, 0)), Vector((0, knuckle_y, 0))
    prev = {}
    for bname, h, t in bones:
        eb = arm_data.edit_bones.new(bname)
        eb.head, eb.tail = h, t
        finger = bname.split("_")[0]
        eb.parent = prev.get(finger, hand)
        eb.use_connect = finger in prev
        prev[finger] = eb
    bpy.ops.object.mode_set(mode='OBJECT')
    for o in bpy.context.selected_objects:
        o.select_set(False)
    mesh.select_set(True)
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.parent_set(type='ARMATURE_AUTO')
    return rig, mesh


def report(rig, mesh):
    xs = [v.co for v in mesh.data.vertices]
    size = [max(c[i] for c in xs) - min(c[i] for c in xs) for i in range(3)]
    return {"verts": len(xs), "tris": sum(len(p.vertices) - 2 for p in mesh.data.polygons),
            "size_cm": [round(v * 100, 1) for v in size], "bones": len(rig.data.bones),
            "unweighted": sum(1 for v in mesh.data.vertices if not v.groups)}


# --- Hand grown on an existing skeleton (the MPFB arm rig used by fp_arms.py) -----------------

FINGERS4 = ("index", "middle", "ring", "pinky")


def _seg_dist(p, a, b):
    ab = b - a
    t = max(0.0, min(1.0, (p - a).dot(ab) / max(ab.length_squared, 1e-12)))
    return (p - (a + ab * t)).length


def hand_on_bones(rig, side, spec, name=None):
    """Original hand surface built on rig's rest bones (hand_<s>, <finger>_0N_<s>, lowerarm_<s>),
    widths from the traced spec. Returns a mesh object with vertex groups named after the bones."""
    name = name or f"os_hand_{side}"
    B = {b.name: b for b in rig.data.bones}
    M = rig.matrix_world

    def head(n):
        return M @ B[f"{n}_{side}"].head_local

    def tail(n):
        return M @ B[f"{n}_{side}"].tail_local

    mb = bpy.data.metaballs.new(name + "_mb")
    mb.resolution = 0.002
    mb.threshold = 0.6
    ball = bpy.data.objects.new(name + "_mb", mb)
    bpy.context.scene.collection.objects.link(ball)
    segs = []  # (bone, a, b) used for skin weights

    def capsule(a, b, radius, bone, stiff=2.0):
        e = mb.elements.new(type='CAPSULE')
        d = b - a
        e.co = (a + b) / 2
        e.radius = radius
        e.size_x = max(d.length / 2, 0.0005)
        e.rotation = d.to_track_quat('X', 'Z')
        e.stiffness = stiff
        segs.append((bone, a.copy(), b.copy()))

    wrist = head("hand")
    th = spec["palm_thickness_m"]
    # Palm: one segment from just past the wrist to each knuckle fans out into a squarish palm.
    for f in FINGERS4:
        k = head(f + "_01")
        capsule(wrist + (k - wrist) * 0.18, k, th * 0.62, f"hand_{side}")
    capsule(head("index_01"), head("pinky_01"), th * 0.5, f"hand_{side}")  # knuckle row
    # Thenar pad (muscle at the thumb base) and the wrist cuff into the forearm.
    capsule(wrist + (tail("thumb_01") - wrist) * 0.2, tail("thumb_01"), th * 0.6, f"thumb_01_{side}")
    fore = (head("hand") - head("lowerarm")).normalized()
    capsule(wrist - fore * 0.06, wrist + fore * 0.015, th * 1.05, f"lowerarm_{side}")  # glove cuff covers the sleeve cut
    for f, fs in spec["fingers"].items():
        r0 = fs["width_m"] / 2 * 1.35  # a metaball surface sits well inside its radius
        for i in (1, 2, 3) if f != "thumb" else (2, 3):
            n = f"{f}_{i:02d}"
            capsule(head(n), tail(n), r0 * (1.0 - 0.08 * (i - 1)), f"{n}_{side}")
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(ball.evaluated_get(dg))
    bpy.data.objects.remove(ball, do_unlink=True)
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    for poly in me.polygons:
        poly.use_smooth = True
    # Weights: the two nearest segments, blended by inverse distance (smooth joints).
    groups = {}
    for bone, _, _ in segs:
        if bone not in groups:
            groups[bone] = ob.vertex_groups.new(name=bone)
    for v in me.vertices:
        d = sorted((_seg_dist(v.co, a, b), bone) for bone, a, b in segs)
        best = {}
        for dist, bone in d:
            if bone not in best:
                best[bone] = dist
            if len(best) == 2:
                break
        ws = {bone: 1.0 / max(dist, 1e-4) ** 4 for bone, dist in best.items()}
        total = sum(ws.values())
        for bone, w in ws.items():
            groups[bone].add([v.index], w / total, 'REPLACE')
    return ob
