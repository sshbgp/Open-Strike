"""First-person arms from an MPFB human (CC0 output; MPFB add-on from extensions.blender.org),
posed onto a weapon with IK and an automatic finger grip, then baked so the hold is the rest pose.

build_arms(weapon_meshes, hands) -> (bones, mesh)
  weapon_meshes: weapon objects already in view space (right +X, forward +Y, up +Z, camera at 0).
  hands: {"r": {anchor, trigger, fist, trigger_at?}, "l": {anchor, style: "cup"|"wrap"|None}}
         anchor: the weapon's hand socket. A left hand with no style gives grip/fingers/palm itself.
         Either side may carry "override" (Wrench, Model Inspector > Hands).
  bones: [(name, head, tail, z_axis, parent_name)] in view space.
  mesh:  sleeve + glove arm mesh with vertex groups named after those bones.
"""
import math

import bpy
from mathutils import Matrix, Vector, Quaternion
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


SKIN_SINK = 0.0015  # a glove may press this far into the gun before it counts as inside
REACH = 0.06  # nearest-surface search radius; deeper than any grip or fore-end is thick
PROBES = (Vector((1.0, 0.0, 0.0)), Vector((-1.0, 0.0, 0.0)), Vector((0.0, 0.0, 1.0)))


def _depth(bvh, point):
    """How far a point is inside the surface (0 when outside)."""
    near, normal, _, distance = bvh.find_nearest(point, REACH)
    if near is None or (point - near).dot(normal) >= 0.0:
        return 0.0
    # The nearest face's side is wrong at edges and open borders (the other hand's wrist), so confirm:
    # from inside a solid, rays mostly meet the surface from behind.
    behind = 0
    for ray in PROBES:
        hit, face = bvh.ray_cast(point, ray, 0.3)[:2]
        behind += hit is not None and face.dot(ray) > 0.0
    return distance if behind >= 2 else 0.0


def _bone_vertices(rig, mesh):
    """Skin vertex indices per arm bone (strongest bone weight; helper geometry skipped)."""
    names = {g.index: g.name for g in mesh.vertex_groups if g.name in rig.data.bones}
    helper = {g.index for g in mesh.vertex_groups if g.name in ("HelperGeometry", "JointCubes")}
    owned = {}
    for v in mesh.data.vertices:
        weights = [(g.weight, names[g.group]) for g in v.groups if g.group in names]
        if weights and not any(g.group in helper for g in v.groups):
            owned.setdefault(max(weights)[1], []).append(v.index)
    return owned


def _inside(mesh, bvh, indices):
    """(count, deepest) of the posed vertices that are inside the gun."""
    posed = mesh.evaluated_get(bpy.context.evaluated_depsgraph_get()).data.vertices
    depths = [_depth(bvh, mesh.matrix_world @ posed[i].co) for i in indices]
    bad = [d for d in depths if d > SKIN_SINK]
    return len(bad), max(bad, default=0.0)


def _clear_palm(rig, mesh, bvh, owned, side):
    """Move the whole arm, along the shortest way out, until the palm and knuckles leave the gun."""
    clav = rig.pose.bones["clavicle_" + side]
    indices = list(owned.get("hand_" + side, []))
    for finger in FINGERS:
        if finger != "thumb":
            indices += owned.get(f"{finger}_01_{side}", [])
    for _ in range(14):
        posed = mesh.evaluated_get(bpy.context.evaluated_depsgraph_get()).data.vertices
        push, deepest = Vector(), 0.0
        for i in indices:
            point = mesh.matrix_world @ posed[i].co
            depth = _depth(bvh, point)
            if depth > SKIN_SINK:
                push += (bvh.find_nearest(point, REACH)[0] - point) * depth
                deepest = max(deepest, depth)
        if deepest == 0.0 or push.length < 1e-9:
            return
        clav.matrix = Matrix.Translation(push.normalized() * min(deepest * 0.7, 0.008)) @ clav.matrix
        bpy.context.view_layer.update()


def _flex_axes(joints, palm):
    """Bone-local hinge axis per joint that bends the finger toward the palm (bone rolls vary)."""
    axes = []
    for pb in joints:
        pb.rotation_mode = 'QUATERNION'
        pb.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
    bpy.context.view_layer.update()
    for pb in joints:
        along = (pb.tail - pb.head).normalized()
        axes.append((pb.matrix.to_3x3().inverted() @ along.cross(palm).normalized()).normalized())
    return axes


def _bend(pb, axis, angle):
    pb.rotation_quaternion = Quaternion(axis, math.radians(angle))


def _curl(rig, side, palm, angle):
    """Bend every joint of the four fingers toward the palm by the same angle."""
    for finger in FINGERS[:4]:
        joints = [rig.pose.bones[f"{finger}_{j}_{side}"] for j in ("01", "02", "03")]
        for pb, axis in zip(joints, _flex_axes(joints, palm)):
            _bend(pb, axis, angle)
        bpy.context.view_layer.update()


def _close_fingers(rig, mesh, bvh, owned, side, palm, skip):
    """Close the joints of each finger together; a segment that touches stops itself and those above."""
    for finger in FINGERS:
        joints = [rig.pose.bones.get(f"{finger}_{j}_{side}") for j in ("01", "02", "03")]
        if finger in skip or any(j is None for j in joints):
            continue
        axes = _flex_axes(joints, palm)
        limits = (20, 40, 35) if finger == "thumb" else (80, 90, 60)  # a relaxed closed hand
        indices = [owned.get(f"{finger}_{j}_{side}", []) for j in ("01", "02", "03")]
        everything = [i for part in indices for i in part]
        # A finger that starts inside the gun is opened backwards until it is out.
        for extension in range(0, 46, 5):
            _bend(joints[0], axes[0], -extension)
            bpy.context.view_layer.update()
            if _inside(mesh, bvh, everything)[0] == 0:
                break
        angles, free = [-extension, 0, 0], 0
        for step in range(1, 31):
            wanted = [angles[k] if k < free else min(limits[k], angles[k] + limits[k] / 30) for k in range(3)]
            for k in range(3):
                _bend(joints[k], axes[k], wanted[k])
            bpy.context.view_layer.update()
            hit = next((k for k in (2, 1, 0) if k >= free and _inside(mesh, bvh, indices[k])[0]), None)
            if hit is None:
                angles = wanted
                continue
            for k in range(3):
                _bend(joints[k], axes[k], angles[k])
            bpy.context.view_layer.update()
            free = hit + 1
            if free == 3:
                break


def _report_penetration(mesh, bvh, owned, side):
    total, worst = 0, 0.0
    for name, indices in owned.items():
        if name.endswith("_" + side) and name.startswith(("hand_",) + FINGERS):
            count, deepest = _inside(mesh, bvh, indices)
            total, worst = total + count, max(worst, deepest)
    print(f"grip penetration {side}: {total} vertices, deepest {worst * 1000:.1f} mm")


def _exit(bvh, inside, direction, fallback):
    """Distance from a point inside a part to its surface along a direction."""
    hit = bvh.ray_cast(inside, Vector(direction).normalized(), 0.12)
    return hit[3] if hit[0] is not None else fallback


def _measure_grip(bvh, grip):
    """Pistol grip shape under the trigger guard: half width, front-strap line, forward axis."""
    heights = (grip.z - 0.018, grip.z - 0.055)
    fronts = [Vector((grip.x, grip.y + _exit(bvh, Vector((grip.x, grip.y, z)), (0, 1, 0), 0.022), z))
              for z in heights]
    down = (fronts[1] - fronts[0]).normalized()
    if abs(down.y) > 0.6:  # a ray left the grip: assume the usual rake
        down = Vector((0.0, -0.25, -0.97)).normalized()
    forward = Vector((0.0, 1.0, 0.0))
    forward = (forward - down * forward.dot(down)).normalized()
    half = max(_exit(bvh, Vector((grip.x, grip.y, heights[0])), (-1, 0, 0), 0.016),
               _exit(bvh, Vector((grip.x, grip.y, heights[0])), (1, 0, 0), 0.016))
    return min(max(half, 0.008), 0.026), fronts[0], down, forward


def _frames(bvh, hands):
    """Per hand: finger direction, palm normal, and where one knuckle must land."""
    right = hands["r"]
    base = Vector(right["anchor"])
    half, front, down, forward = _measure_grip(bvh, base)
    out = {}
    one_handed = right.get("fist")
    # Wrist directly behind the grip, so the web of the hand sits on the back strap.
    out["r"] = dict(fingers=Vector((0.08, 1.0, 0.0)).normalized(),  # level: the wrist sits behind and a bit low
                    palm=Vector((-1.0, 0.12, 0.0)),
                    bone="middle_01_r", at=front + Vector((half + 0.010, -0.004, 0.0)))
    if one_handed:  # a knife handle lies along +Y: hammer grip, handle diagonal across the palm
        thick = min(max(_exit(bvh, base, (1, 0, 0), 0.012), 0.006), 0.024)
        tilt = right.get("tilt", Matrix.Identity(3))  # the knife is pitched blade-up
        under = _exit(bvh, base, tilt @ Vector((0, 0, -1)), 0.014)  # knuckles just below it: fingers close under
        out["r"] = dict(fingers=(tilt @ Vector((0.1, 0.55, -0.83))).normalized(), palm=tilt @ Vector((-1.0, 0.14, 0.0)),
                        bone="middle_01_r", at=base + tilt @ Vector((thick + 0.012, -0.022, -under - 0.006)))
    left = hands["l"]
    style = left.get("style")
    if style == "wrap":  # support hand over the firing hand, thumbs forward
        out["l"] = dict(fingers=Vector((0.25, 0.92, -0.30)).normalized(), palm=Vector((1.0, -0.25, 0.0)),
                        bone="middle_01_l", at=front + down * 0.016 + Vector((-half - 0.018, 0.0, 0.0)))
    elif style == "cup":  # under the fore-end, fingers up the far side
        gl = Vector(left["anchor"])
        below = _exit(bvh, gl, (0, 0, -1), 0.025)
        wide = min(max(_exit(bvh, gl, (1, 0, 0), 0.022), 0.012), 0.040)
        out["l"] = dict(fingers=Vector((0.93, 0.36, 0.0)).normalized(), palm=Vector((0.12, 0.0, 1.0)),
                        bone="middle_01_l", at=Vector((gl.x + wide * 0.55, gl.y + 0.012, gl.z - below - 0.015)))
    return out, (half, front, down, forward)


# Degrees, per digit: (flex of joint 1, 2, 3) and the sideways/twist play of the first joint.
# Human active range; no finger joint bends backwards more than a few degrees.
INDEX_RANGE = ((-20, 90), (0, 105), (-5, 75)), (15, 5)
THUMB_RANGE = ((-20, 55), (-5, 60), (-15, 80)), (45, 30)


def _reach(rig, mesh, bvh, owned, side, finger, target, palm):
    """Pose the thumb or trigger finger within human joint limits so its tip gets to a target."""
    joints = [rig.pose.bones[f"{finger}_{j}_{side}"] for j in ("01", "02", "03")]
    skin = [i for j in ("01", "02", "03") for i in owned.get(f"{finger}_{j}_{side}", [])]
    thumb = finger == "thumb"
    flex, (spread, twist) = THUMB_RANGE if thumb else INDEX_RANGE
    for pb in joints:
        pb.rotation_mode = 'QUATERNION'
        pb.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
    bpy.context.view_layer.update()
    # The thumb folds across the palm toward the little finger, not straight into the palm.
    toward = (rig.pose.bones["pinky_01_" + side].head - joints[0].head).normalized() if thumb else palm
    hinges = _flex_axes(joints, toward)
    along = Vector((0.0, 1.0, 0.0))  # bone-local length axis
    sideways = hinges[0].cross(along).normalized()
    limits = [flex[0], (-spread, spread), (-twist, twist), flex[1], flex[2]]
    values = [0.0] * len(limits)

    def apply():
        a, b, c, d, e = values
        joints[0].rotation_quaternion = (Quaternion(sideways, math.radians(b)) @ Quaternion(hinges[0], math.radians(a))
                                         @ Quaternion(along, math.radians(c)))
        _bend(joints[1], hinges[1], d)
        _bend(joints[2], hinges[2], e)
        bpy.context.view_layer.update()

    def cost():
        apply()
        count, deepest = _inside(mesh, bvh, skin)
        bend = sum(abs(v) for v in values) * 0.00004  # prefer the relaxed pose
        return (joints[-1].tail - target).length + deepest * 6.0 + count * 0.0006 + bend

    # Several starting poses: a single descent stops against the gun on the wrong side of it.
    starts = [[0, 0, 0, 0, 0], [30, 0, 0, 30, 20]]
    starts += [[a, b, 0, 20, 15] for a in (flex[0][0], flex[0][1]) for b in (-spread, spread)]
    scored = []
    for start in starts:
        values[:] = start
        scored.append((cost(), list(start)))
    best, values[:] = min(scored)
    for step in (24, 12, 6, 3):
        improved = True
        while improved:
            improved = False
            for k, (low, high) in enumerate(limits):
                for delta in (step, -step):
                    old = values[k]
                    values[k] = max(low, min(high, old + delta))
                    if values[k] != old and (value := cost()) < best - 1e-5:
                        best, improved = value, True
                    else:
                        values[k] = old
    apply()
    print(f"reach {finger}_{side}: {(joints[-1].tail - target).length * 1000:.0f} mm from target")


def _fist_fingers(rig, side, palm):
    """Close an off-hand into a relaxed fist when the weapon is held one-handed."""
    _curl(rig, side, palm, 52)
    thumb = [rig.pose.bones[f"thumb_{j}_{side}"] for j in ("01", "02", "03")]
    toward = (rig.pose.bones["pinky_01_" + side].head - thumb[0].head).normalized()
    for pb, axis in zip(thumb, _flex_axes(thumb, toward)):
        _bend(pb, axis, 20)
    bpy.context.view_layer.update()


WRIST_CUT = 0.012  # the glove starts this far up the forearm
GLOVE_THICKNESS = 0.0012
PALM_HALF = 0.015  # half the hand thickness: palm surface to bone line


# Real stances as (elbow bend in degrees from straight, where the elbow points: +x is outward,
# how far that shoulder dips in metres).
# pistol: isosceles, both arms extended but not locked. trigger: rifle stock in the shoulder, firing
# elbow down rather than winged. support: arm under the fore-end, that shoulder rolled forward and
# low (this also keeps its elbow under the game camera). knife: elbow open past 90 degrees.
STANCE = {
    "pistol": (20.0, (0.5, 0.0, -1.0), 0.0),
    "trigger": (75.0, (0.6, 0.0, -0.8), 0.0),
    "support": (60.0, (0.15, 0.0, -1.0), 0.15),
    "knife": (70.0, (0.8, 0.0, -0.6), 0.0),
}


def _place_arm(rig, side, override, wrist, stance, fingers):
    """Shoulder at the body's own width and height under the eye; only how far back it sits is
    solved, so the elbow gets the stance's bend. The elbow is then the one two-bone solution."""
    out = 1.0 if side == "r" else -1.0
    bend, toward, dip = STANCE[stance]
    bones = rig.data.bones
    rest = bones["upperarm_" + side].head_local - Vector((0.0, 0.0, dip))
    upper = (bones["lowerarm_" + side].head_local - bones["upperarm_" + side].head_local).length
    fore = (bones["hand_" + side].head_local - bones["lowerarm_" + side].head_local).length
    reach = math.sqrt(upper ** 2 + fore ** 2 + 2.0 * upper * fore * math.cos(math.radians(bend)))
    aside = (wrist.x - rest.x) ** 2 + (wrist.z - rest.z) ** 2
    shoulder = Vector((rest.x, wrist.y - math.sqrt(max(reach ** 2 - aside, 0.0025)), rest.z))
    shoulder += Vector(override.get("shoulder", (0.0, 0.0, 0.0)))
    along = (wrist - shoulder).normalized()
    span = min((wrist - shoulder).length, (upper + fore) * 0.999)
    shoulder = wrist - along * span  # out of reach (the lowered off hand): the shoulder follows
    foot = (upper ** 2 - fore ** 2 + span ** 2) / (2.0 * span)
    point = Vector((toward[0] * out, toward[1], toward[2]))
    aside_dir = (point - along * point.dot(along)).normalized()
    radius = math.sqrt(max(upper ** 2 - foot ** 2, 0.0))
    # The elbow can swing on a circle round the shoulder-wrist line: stay near the stance, pointing
    # down, and take the spot that bends the wrist least.
    swings = []
    for degrees in range(-30, 31, 5):
        turned = Quaternion(along, math.radians(degrees)) @ aside_dir
        if turned.z < 0.0:
            elbow = shoulder + along * foot + turned * radius
            cost = (wrist - elbow).angle(fingers) + 0.3 * math.radians(degrees) ** 2
            swings.append((cost, degrees, elbow))
    elbow = min(swings)[2]
    clav = rig.pose.bones["clavicle_" + side]
    clav.matrix = Matrix.Translation(shoulder - rig.pose.bones["upperarm_" + side].head) @ clav.matrix
    bpy.context.view_layer.update()
    # Shoulder, elbow and wrist are all known, so aim the two bones directly (no IK solver).
    for name, end in (("upperarm_", elbow), ("lowerarm_", wrist)):
        pb = rig.pose.bones[name + side]
        head = pb.head.copy()
        swing = (pb.tail - head).rotation_difference(end - head)
        pb.matrix = Matrix.Translation(head) @ swing.to_matrix().to_4x4() @ Matrix.Translation(-head) @ pb.matrix
        bpy.context.view_layer.update()


def _with_hand(tris_v, tris_f, mesh, side):
    """BVH of the weapon plus one posed hand."""
    ev = mesh.evaluated_get(bpy.context.evaluated_depsgraph_get())
    hand = {g.index for g in mesh.vertex_groups if g.name.endswith("_" + side) and g.name.startswith(("hand_",) + FINGERS)}
    # MPFB also has whole-body and helper groups at weight 1, so sum the hand weights instead.
    helper = {g.index for g in mesh.vertex_groups if g.name in ("HelperGeometry", "JointCubes")}
    own = {v.index for v in mesh.data.vertices
           if sum(g.weight for g in v.groups if g.group in hand) > 0.5
           and not any(g.group in helper for g in v.groups)}
    if not own:
        raise RuntimeError(f"no posed hand geometry for side {side}")
    base = len(tris_v)
    verts = list(tris_v) + [mesh.matrix_world @ v.co for v in ev.data.vertices]
    faces = list(tris_f) + [[base + i for i in p.vertices] for p in ev.data.polygons if all(i in own for i in p.vertices)]
    return BVHTree.FromPolygons(verts, faces)


def build_arms(weapon_meshes, hands):
    rig, mesh = _human()
    owned = _bone_vertices(rig, mesh)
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
    frames, (half, front, down, forward) = _frames(bvh, hands)
    for side in ("r", "l"):  # trigger hand first: the support hand wraps around it
        h = hands[side]
        frame = frames.get(side)
        override = h.get("override", {})
        if frame:
            fingers, palm = frame["fingers"], frame["palm"]
        else:
            fingers, palm = h["fingers"], h["palm"]
        f = Vector(override.get("fingers", fingers)).normalized()
        palm = Vector(override.get("palm", palm)).normalized()
        nudge = Vector(override.get("grip", (0.0, 0.0, 0.0)))
        if frame:  # approximate wrist; the knuckle is placed exactly below
            wrist = frame["at"] + nudge - f * 0.085 - palm * PALM_HALF
        else:
            wrist = Vector(h["grip"]) + nudge - f * 0.075 - palm * PALM_HALF
        if hands["r"].get("fist"):
            stance = "knife" if side == "r" else "support"
        elif hands["l"].get("style") == "wrap":
            stance = "pistol"
        else:
            stance = "trigger" if side == "r" else "support"
        _place_arm(rig, side, override, wrist, stance, f)
        _orient(rig, side, f, palm)
        fa, hb = rig.pose.bones["lowerarm_" + side], rig.pose.bones["hand_" + side]
        q = (fa.matrix.to_3x3().inverted() @ hb.matrix.to_3x3()).to_quaternion()
        fa.matrix = fa.matrix @ Matrix.Rotation(2.0 * math.atan2(q.y, q.w), 4, 'Y')
        bpy.context.view_layer.update()
        _orient(rig, side, f, palm)
        if frame:  # now that the real knuckle is posed, move the arm so it lands exactly
            clav = rig.pose.bones["clavicle_" + side]
            delta = frame["at"] + nudge - rig.pose.bones[frame["bone"]].head
            clav.matrix = Matrix.Translation(delta) @ clav.matrix
            bpy.context.view_layer.update()
        palm = (palm - f * palm.dot(f)).normalized()
        if h.get("no_contact"):
            _fist_fingers(rig, side, palm)
            continue
        wrapping = h.get("style") == "wrap"
        touch = _with_hand(tris_v, tris_f, mesh, "r") if wrapping else bvh
        cup = h.get("style") == "cup"
        if wrapping:
            _curl(rig, side, palm, 35)
        _clear_palm(rig, mesh, touch, owned, side)
        trigger = h.get("trigger", False)
        skip = ["thumb"] + (["index"] if trigger else [])  # posed to targets below
        _close_fingers(rig, mesh, touch, owned, side, palm, skip)
        if trigger:
            target = Vector((front.x + 0.004, front.y + 0.024, front.z + 0.014))
            if h.get("trigger_at"):
                target = Vector(h["trigger_at"]) + Vector((0.004, 0.0, -0.004))
            _reach(rig, mesh, touch, owned, side, "index", target, palm)
        if h.get("fist"):  # folded onto the far side of the knife handle
            target = Vector(h["anchor"]) + h.get("tilt", Matrix.Identity(3)) @ Vector((-0.014, -0.006, 0.002))
        elif cup:  # along the near side of the fore-end, pointing forward
            gl = Vector(h["anchor"])
            wide = _exit(bvh, gl, (-1, 0, 0), 0.022)
            target = Vector((gl.x - wide - 0.011, gl.y + 0.045, gl.z + 0.008))
        elif wrapping:  # forward along the frame, under the slide
            target = Vector((front.x - half - 0.012, front.y + 0.050, front.z + 0.004))
        else:  # down the left side of the grip, resting above the middle finger
            target = Vector((front.x - half - 0.010, front.y - 0.004, front.z + 0.012))
        _reach(rig, mesh, touch, owned, side, "thumb", target, palm)
        _report_penetration(mesh, touch, owned, side)  # includes the other hand when wrapping
        wrist_bend = (fa.tail - fa.head).angle(hb.tail - hb.head)
        ua = rig.pose.bones["upperarm_" + side].head
        line = hb.head - ua
        drop = (ua + line * ((fa.head - ua).dot(line) / line.length_squared)).z - fa.head.z
        print(f"wrist {side}: {math.degrees(wrist_bend):.0f} deg bend; {stance} elbow {drop * 100:.0f} cm under the"
              f" shoulder-wrist line, {(hb.head.z - fa.head.z) * 100:.0f} cm below the wrist")
        if "shoulder" not in override and drop <= 0.0:
            raise RuntimeError(f"{side} elbow points up: the arm would bend backwards")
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
    # Materials: glove on hands/fingers, sleeve elsewhere.
    sleeve = bpy.data.materials.get("os_arms_sleeve") or bpy.data.materials.new("os_arms_sleeve")
    glove = bpy.data.materials.get("os_arms_glove") or bpy.data.materials.new("os_arms_glove")
    for m, rgba in ((sleeve, (0.10, 0.11, 0.12, 1)), (glove, (0.085, 0.068, 0.052, 1))):
        m.diffuse_color = rgba
        m.use_nodes = True
        bsdf = next(n for n in m.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
        bsdf.inputs["Base Color"].default_value = rgba
        bsdf.inputs["Roughness"].default_value = 0.8
    mesh.data.materials.clear()
    mesh.data.materials.append(sleeve)
    mesh.data.materials.append(glove)
    # Glove past a flat plane 1 cm up the forearm from each wrist (a straight cuff line).
    cuffs = []
    for side in ("r", "l"):
        wrist = rig.matrix_world @ rig.data.bones[f"hand_{side}"].head_local
        elbow = rig.matrix_world @ rig.data.bones[f"lowerarm_{side}"].head_local
        d = (wrist - elbow).normalized()
        cuffs.append((wrist - d * (WRIST_CUT + 0.006), d))  # everything past the cut is our hand: glove
    mesh.data.update()
    normals = [v.normal.copy() for v in mesh.data.vertices]
    for v, n in zip(mesh.data.vertices, normals):
        if any((v.co - w).dot(d) > 0 and (v.co - w).length < 0.3 for w, d in cuffs):
            v.co += n * GLOVE_THICKNESS
    for poly in mesh.data.polygons:
        c = mesh.matrix_world @ poly.center
        poly.material_index = 1 if any((c - w).dot(d) > 0 and (c - w).length < 0.3 for w, d in cuffs) else 0
        poly.use_smooth = True
    bones = []
    for b in rig.data.bones:
        if b.name.startswith(KEEP):
            parent = b.parent.name if b.parent and b.parent.name.startswith(KEEP) else None
            bones.append((b.name, b.head_local.copy(), b.tail_local.copy(),
                          b.matrix_local.to_3x3().col[2].copy(), parent))
    mesh.modifiers.clear()
    mesh.parent = None
    for o in [rig]:
        bpy.data.objects.remove(o)
    mesh.name = "fp_arms"
    return bones, mesh
