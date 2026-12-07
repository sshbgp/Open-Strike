"""A first-person arm built on its own skeleton, shoulder to fingertip.

Hand space matches assets/source/arms/hand.json: wrist at the origin, fingers
along +Y, palm facing -Z, thumb toward -X. Finger bones are rolled so a
positive local-X rotation curls the tip toward the palm, and each finger is
bent a few millimetres that way in the rest pose. That bend is the hint a
solver needs. A pole target cannot supply it.

Lengths: forearm 26.7 cm and hand 19.3 cm are the ANSUR II male medians in
docs/viewmodel-arms-research.md. The upper arm is 30 cm.
"""
import json
import math
import os
import sys

import bpy
from mathutils import Matrix, Vector

FOREARM = 0.267
UPPER = 0.300
PALM = Vector((0.0, 0.0, -1.0))


def _points(spec):
    wx, wy = spec["wrist_px"]
    tx, ty = spec["middle_tip_px"]
    scale = spec["hand_length_m"] / math.hypot(tx - wx, ty - wy)
    return lambda px: Vector(((px[0] - wx) * scale, (wy - px[1]) * scale, 0.0))


def _bone(arm, name, head, tail, parent, palm=PALM):
    """Bone whose +X rotation moves the tail toward `palm`."""
    bone = arm.data.edit_bones.new(name)
    bone.head, bone.tail = Vector(head), Vector(tail)
    y = (bone.tail - bone.head).normalized()
    x = y.cross(Vector(palm))
    if x.length < 1e-6:
        x = Vector((1.0, 0.0, 0.0))
    x.normalize()
    bone.align_roll(x.cross(y))
    bone.parent = arm.data.edit_bones[parent] if parent else None
    bone.use_connect = False
    return bone


def _ring(bm, center, x_axis, z_axis, rx, rz, segs, layer, weights):
    ring = []
    for i in range(segs):
        ang = i / segs * math.tau
        co = Vector(center) + x_axis * (math.cos(ang) * rx) + z_axis * (math.sin(ang) * rz)
        vert = bm.verts.new(co)
        for gid, weight in weights:
            if weight > 1e-4:
                vert[layer][gid] = weight
        ring.append(vert)
    return ring


def _bridge(bm, a, b):
    """Quads with the normal pointing out of the limb (+Y of the frame is forward)."""
    n = len(a)
    for i in range(n):
        bm.faces.new((a[i], b[i], b[(i + 1) % n], a[(i + 1) % n]))


def _fan(bm, ring, center, layer, weights):
    cap = bm.verts.new(Vector(center))
    for gid, weight in weights:
        if weight > 1e-4:
            cap[layer][gid] = weight
    n = len(ring)
    for i in range(n):
        bm.faces.new((cap, ring[i], ring[(i + 1) % n]))


def _round_end(bm, center, y_axis, x_axis, z_axis, radius, segs, layer, weights, base):
    """Hemisphere on `base`, closing the fingertip."""
    prev = base
    origin = Vector(center)
    for step in (1, 2):
        ang = step / 3 * (math.pi / 2)
        nxt = _ring(bm, origin + y_axis * (radius * math.sin(ang)), x_axis, z_axis,
                    radius * math.cos(ang), radius * math.cos(ang), segs, layer, weights)
        _bridge(bm, prev, nxt)
        prev = nxt
    _fan(bm, prev, origin + y_axis * radius, layer, weights)


def _organic_arm(bm, layer, groups, arm):
    """Sleeve, palm and five fingers as one smooth surface. Radii are a gloved
    male arm: bicep, elbow, wrist, then the traced finger widths plus 2 mm."""
    side = arm["side"]
    g = lambda name: groups[name]
    segs = 16
    finger_segs = 12

    def blend(a, b, t):
        return ((a, 1.0 - t), (b, t))

    shoulder, elbow, wrist = arm["shoulder"], arm["elbow"], arm["wrist"]
    # Round the elbow. A sharp corner reads as two tubes, not an arm.
    into, out = (shoulder - elbow), (wrist - elbow)
    cut = min(0.045, into.length * 0.4, out.length * 0.4)
    p0 = elbow + into.normalized() * cut
    p1 = elbow + out.normalized() * cut
    upper_ids, fore_ids = g(f"upperarm_{side}"), g(f"forearm_{side}")
    hand_id = g(f"hand_{side}")
    path = [(shoulder, ((upper_ids, 1.0),), 0.050)]
    for i in range(1, 5):
        t = i / 5
        path.append((shoulder.lerp(p0, t), ((upper_ids, 1.0),), 0.050 + 0.004 * math.sin(t * math.pi)))
    for i in range(1, 5):
        u = i / 5
        point = (1 - u) ** 2 * p0 + 2 * (1 - u) * u * elbow + u ** 2 * p1
        path.append((point, blend(upper_ids, fore_ids, u), 0.046 - 0.004 * u))
    for i in range(1, 6):
        t = i / 6
        # Forearm is thick just past the elbow and narrow at the wrist.
        radius = 0.042 + (0.029 - 0.042) * (t ** 1.3)
        weights = ((fore_ids, 1.0),) if t < 0.82 else blend(fore_ids, hand_id, (t - 0.82) / 0.18)
        path.append((p1.lerp(wrist, t), weights, radius))

    y = (path[1][0] - path[0][0]).normalized()
    x = y.cross(Vector((0.0, 0.0, 1.0)))
    if x.length < 1e-6:
        x = y.cross(Vector((1.0, 0.0, 0.0)))
    x.normalize()
    prev = None
    prev_y = y
    prev_x = x
    for index, (center, weights, radius) in enumerate(path):
        if index + 1 < len(path):
            y = (path[index + 1][0] - center)
            y = prev_y if y.length < 1e-6 else y.normalized()
        else:
            y = prev_y
        axis = prev_y.cross(y)
        if axis.length > 1e-6:
            prev_x = (Matrix.Rotation(prev_y.angle(y), 3, axis) @ prev_x)
        prev_x = (prev_x - y * prev_x.dot(y)).normalized()
        z = prev_x.cross(y)
        # Slightly oval, wider across than front to back.
        ring = _ring(bm, center, prev_x, z, radius, radius * 0.92, segs, layer, weights)
        if prev is not None:
            _bridge(bm, prev, ring)
        else:
            _fan(bm, ring, center - y * 0.004, layer, weights)
        prev = ring
        prev_y = y

    # Palm: round at the wrist, wide and flat across the knuckles.
    knuckle = arm["knuckle"]
    hand_y = knuckle - wrist
    if hand_y.length < 0.02:
        hand_y = prev_y * 0.06
    hand_y_n = hand_y.normalized()
    thin = Vector(arm["palm_facing"]).normalized()
    wide = hand_y_n.cross(thin)
    if wide.length < 1e-6:
        wide = prev_x
    wide.normalize()
    if wide.dot(prev_x) < 0.0:
        wide = -wide
    thin = wide.cross(hand_y_n).normalized()
    palm_prev = prev
    for i in range(1, 5):
        t = i / 4
        center = wrist.lerp(knuckle, t)
        wide_r = 0.030 + (0.046 - 0.030) * t
        thin_r = 0.027 + (0.016 - 0.027) * t
        ring = _ring(bm, center, wide, thin, wide_r, thin_r, segs, layer, ((hand_id, 1.0),))
        _bridge(bm, palm_prev, ring)
        palm_prev = ring

    for fname, pts, width in arm["fingers"]:
        radius0 = width / 2 + 0.0018
        roots = [Vector(p) for p in pts]
        direction = roots[1] - roots[0]
        if direction.length > 1e-6:
            roots[0] = roots[0] - direction.normalized() * min(0.014, direction.length * 0.45)
        taper = (1.12 if fname == "thumb" else 1.05, 0.92, 0.78, 0.62)
        y = (roots[-1] - roots[0]).normalized()
        x = y.cross(thin)
        if x.length < 1e-6:
            x = wide
        x.normalize()
        z = x.cross(y)
        prev_ring = None
        tip_radius = radius0 * taper[-1]
        for i in range(len(roots)):
            if i + 1 < len(roots) and (roots[i + 1] - roots[i]).length > 1e-6:
                y = (roots[i + 1] - roots[i]).normalized()
                x = (x - y * x.dot(y))
                if x.length < 1e-6:
                    x = y.cross(thin)
                x.normalize()
                z = x.cross(y)
            bone_i = min(i, 2) + 1
            bone = f"{fname}_{bone_i:02d}_{side}"
            if i == 0 or i >= len(roots) - 1:
                weights = ((g(bone), 1.0),)
            else:
                weights = blend(g(f"{fname}_{i:02d}_{side}"), g(bone), 0.5)
            ring = _ring(bm, roots[i], x, z, radius0 * taper[i], radius0 * taper[i],
                         finger_segs, layer, weights)
            if prev_ring is not None:
                _bridge(bm, prev_ring, ring)
            prev_ring = ring
            tip_radius = radius0 * taper[i]
        _round_end(bm, roots[-1], y, x, z, tip_radius, finger_segs, layer,
                   ((g(f"{fname}_03_{side}"), 1.0),), prev_ring)


def _tube(bm, head, tail, radius, group, layer, segs=8, tail_cap=True):
    direction = Vector(tail) - Vector(head)
    if direction.length > 1e-6:
        # Overlap the joint. The last segment of a finger does not grow past
        # its tip, or the tube spears the part the fingertip is sitting on.
        step = min(0.012, direction.length * 0.25)
        head = Vector(head) - direction.normalized() * step
        if tail_cap:
            tail = Vector(tail) + direction.normalized() * step
        direction = Vector(tail) - Vector(head)
    y = direction.normalized()
    x = Vector((0.0, 0.0, 1.0)).cross(y)
    if x.length < 1e-6:
        x = Vector((1.0, 0.0, 0.0))
    x.normalize()
    z = x.cross(y)
    rings = []
    for t, r in ((0.0, radius), (0.5, radius * 0.96), (1.0, radius * 0.9)):
        center = Vector(head) + direction * t
        ring = []
        for i in range(segs):
            ang = i / segs * math.tau
            vert = bm.verts.new(center + (x * math.cos(ang) + z * math.sin(ang)) * r)
            vert[layer][group] = 1.0
            ring.append(vert)
        rings.append(ring)
    for a, b in zip(rings, rings[1:]):
        for i in range(segs):
            bm.faces.new((a[i], a[(i + 1) % segs], b[(i + 1) % segs], b[i]))


def build(json_path):
    import bmesh
    spec = json.load(open(json_path))
    P = _points(spec)
    for obj in [o for o in bpy.data.objects if o.name.startswith("fp_arm")]:
        bpy.data.objects.remove(obj, do_unlink=True)

    arm_data = bpy.data.armatures.new("fp_arm_rig")
    rig = bpy.data.objects.new("fp_arm_rig", arm_data)
    bpy.context.scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='EDIT')

    # Elbow sits slightly toward the palm so the arm chain is not dead straight.
    wrist = Vector((0.0, 0.0, 0.0))
    elbow = Vector((0.0, -FOREARM, -0.02))
    shoulder = Vector((0.02, -FOREARM - UPPER, 0.04))
    knuckle_y = sum(P(f["base_px"]).y for k, f in spec["fingers"].items() if k != "thumb") / 4
    _bone(rig, "upperarm_r", shoulder, elbow, None)
    _bone(rig, "forearm_r", elbow, wrist, "upperarm_r")
    _bone(rig, "hand_r", wrist, Vector((0.0, knuckle_y * 0.85, 0.0)), "forearm_r")

    chains = {}
    for name, finger in spec["fingers"].items():
        base, tip = P(finger["base_px"]), P(finger["tip_px"])
        if name == "thumb":
            base = Vector((base.x, base.y, -0.008))
        length = (tip - base).length * (1.0 if name == "thumb" else spec.get("finger_scale", 1.0))
        direction = (tip - base).normalized()
        # Bend only toward the palm. A sideways kink makes the curl twist.
        bends = (0.0, 0.004, 0.007, 0.0)
        points = [base.copy()]
        travelled = 0.0
        for i, frac in enumerate(finger["segments"]):
            travelled += frac
            points.append(base + direction * length * travelled + PALM * bends[i + 1])
        parent = "hand_r"
        joints = []
        for i in range(3):
            bone_name = f"{name}_{i + 1:02d}_r"
            _bone(rig, bone_name, points[i], points[i + 1], parent)
            joints.append((bone_name, points[i].copy(), points[i + 1].copy(), finger["width_m"] / 2))
            parent = bone_name
        chains[name] = joints
    bpy.ops.object.mode_set(mode='OBJECT')

    mesh_data = bpy.data.meshes.new("fp_arm")
    mesh = bpy.data.objects.new("fp_arm", mesh_data)
    bpy.context.scene.collection.objects.link(mesh)
    groups = {}
    for bone in rig.data.bones:
        groups[bone.name] = mesh.vertex_groups.new(name=bone.name).index
    bm = bmesh.new()
    layer = bm.verts.layers.deform.new()
    _tube(bm, shoulder, elbow, 0.048, groups["upperarm_r"], layer)
    _tube(bm, elbow, wrist, 0.038, groups["forearm_r"], layer)
    _tube(bm, wrist, Vector((0.0, knuckle_y * 0.85, 0.0)), 0.028, groups["hand_r"], layer, segs=10)
    for joints in chains.values():
        for bone_name, head, tail, radius in joints:
            _tube(bm, head, tail, radius * 1.15, groups[bone_name], layer, segs=6)
    bm.to_mesh(mesh_data)
    bm.free()
    for poly in mesh_data.polygons:
        poly.use_smooth = True
    mesh.parent = rig
    modifier = mesh.modifiers.new("Armature", 'ARMATURE')
    modifier.object = rig

    # Prove the hinge: +X on the middle finger must move the tip toward the palm.
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='POSE')
    mid = rig.pose.bones["middle_01_r"]
    before = mid.tail.copy()
    mid.rotation_mode = 'XYZ'
    mid.rotation_euler.x = math.radians(25)
    bpy.context.view_layer.update()
    moved = (mid.tail - before).dot(PALM)
    print(f"fp arm curl check: +25 deg moves the middle tip {round(moved * 1000)} mm toward the palm")
    for name, amounts in (
        ("index", (18, 12, 8)),
        ("middle", (55, 48, 30)),
        ("ring", (58, 50, 32)),
        ("pinky", (52, 44, 28)),
        ("thumb", (35, 28, 18)),
    ):
        for i, deg in enumerate(amounts):
            pb = rig.pose.bones[f"{name}_{i + 1:02d}_r"]
            pb.rotation_mode = 'XYZ'
            pb.rotation_euler.x = math.radians(deg)
    bpy.context.view_layer.update()
    bpy.ops.object.mode_set(mode='OBJECT')
    # The file has to store the curl. glTF writes the rest pose, so bake it.
    bpy.context.view_layer.objects.active = mesh
    mesh.select_set(True)
    bpy.ops.object.modifier_apply(modifier="Armature")
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='POSE')
    bpy.ops.pose.armature_apply(selected=False)
    bpy.ops.object.mode_set(mode='OBJECT')
    return rig, mesh, moved


def _combat_elbow(wrist, out):
    """Elbow below and behind the wrist, shoulder further back and down.

    This is the bent rifle stance: the forearm rises to the hand, it does not
    hang straight down, and the wrist is not folded back on itself."""
    # Elbow out, behind and below the wrist. Shoulder behind the elbow and
    # higher, so the elbow bend is about a right angle, not a straight arm.
    elbow = wrist + Vector((0.40 * out, -0.50, -0.77)).normalized() * FOREARM
    shoulder = elbow + Vector((0.05 * out, -0.70, 0.71)).normalized() * UPPER
    return shoulder, elbow


def _frame(finger, palm):
    """Hand axes in view space. +Y is the fingers, -Z faces `palm` (the curl direction)."""
    forward = Vector(finger).normalized()
    palm = Vector(palm).normalized()
    back = -palm
    side = forward.cross(back)
    if side.length < 1e-6:
        side = Vector((1.0, 0.0, 0.0))
    side.normalize()
    back = side.cross(forward)
    return side, forward, back


def _finger_points(spec, at, name, finger, mirror):
    base, tip = at(finger["base_px"]), at(finger["tip_px"])
    if name == "thumb":
        base = Vector((base.x, max(base.y, 0.02), -0.012))
    if mirror:
        base.x *= -1.0
        tip.x *= -1.0
    length = (tip - base).length * (1.0 if name == "thumb" else spec.get("finger_scale", 1.0))
    direction = (tip - base).normalized()
    bends = (0.0, 0.004, 0.007, 0.0)
    points = [base.copy()]
    travelled = 0.0
    for i, frac in enumerate(finger["segments"]):
        travelled += frac
        points.append(base + direction * length * travelled + PALM * bends[i + 1])
    return points, finger["width_m"] / 2


def _apply_curl(rig, side, finger, amount):
    ratios = (1.0, 0.72, 0.42)
    for i, ratio in enumerate(ratios):
        pb = rig.pose.bones[f"{finger}_{i + 1:02d}_{side}"]
        pb.rotation_mode = 'XYZ'
        pb.rotation_euler = (math.radians(amount * ratio), 0.0, 0.0)


def _fit_curl(rig, side, finger, cost):
    """Pick one curl, same sign on every joint, that best meets cost(tip)."""
    best = None
    for amount in range(0, 78, 3):
        _apply_curl(rig, side, finger, amount)
        bpy.context.view_layer.update()
        tip = rig.pose.bones[f"{finger}_03_{side}"].tail.copy()
        d = cost(tip)
        if best is None or d < best[0]:
            best = (d, amount, tip)
    _apply_curl(rig, side, finger, best[1])
    bpy.context.view_layer.update()
    return best


def _band(cloud, z=None, y=None, tol=0.016):
    """Vertices of one named part near a station along it. Empty if the part
    has nothing there — never the whole gun."""
    if not cloud:
        return []
    def pick(limit):
        return [p for p in cloud
                if (z is None or abs(p.z - z) <= limit) and (y is None or abs(p.y - y) <= limit)]
    found = pick(tol)
    return found if found else pick(tol * 2.5)


def _silhouette(cloud, station_axis, station, face_axis, sign, prefer=None):
    """Where the named part's outline crosses `station`. Lerps the two nearest
    rows so two fingers aimed a centimetre apart do not land on one vertex.
    `prefer` picks the front of that edge (the muzzle side of the grip) when
    the widest point is the swell at the back."""
    if not cloud:
        return None
    centre = sum(p[face_axis] for p in cloud) / len(cloud)
    pool = [p for p in cloud if (p[face_axis] - centre) * sign >= -0.003] or list(cloud)

    def outer(group):
        nearest = min(group, key=lambda p: abs(p[station_axis] - station))
        row = [p for p in group if abs(p[station_axis] - nearest[station_axis]) <= 0.008]
        edge = max(p[face_axis] * sign for p in row)
        band = [p for p in row if p[face_axis] * sign >= edge - 0.005]
        if prefer is not None:
            return min(band, key=lambda p: (p - Vector(prefer)).length_squared).copy()
        return max(band, key=lambda p: sign * p[face_axis]).copy()

    above = [p for p in pool if p[station_axis] >= station]
    below = [p for p in pool if p[station_axis] <= station]
    if above and below:
        hi, lo = outer(above), outer(below)
        span = hi[station_axis] - lo[station_axis]
        if abs(span) > 1e-4:
            t = min(max((station - lo[station_axis]) / span, 0.0), 1.0)
            hit = lo.lerp(hi, t)
            # The lerp can slide off the front corner toward the swell.
            # Pull it back to the preferred spot on this face.
            if prefer is not None:
                face = [p for p in pool if (p[face_axis] - centre) * sign >= -0.001]
                face = [p for p in face if abs(p[station_axis] - station) <= 0.02] or face
                anchor = min(face, key=lambda p: (p - Vector(prefer)).length_squared)
                hit = hit.lerp(anchor, 0.65)
            return hit
        return hi
    return outer(above or below)


def _on_face(cloud, axis, sign, near, depth=0.007):
    """Vertex on the outer face of `cloud`. `sign` +1 is the high end of `axis`."""
    if not cloud:
        return None
    edge = max(p[axis] for p in cloud) if sign > 0 else min(p[axis] for p in cloud)
    if sign > 0:
        band = [p for p in cloud if p[axis] >= edge - depth]
    else:
        band = [p for p in cloud if p[axis] <= edge + depth]
    band = band or list(cloud)
    return min(band, key=lambda p: (p - Vector(near)).length_squared).copy()


def _polyline_length(marks):
    return sum((b - a).length for a, b in zip(marks, marks[1:]))


def _resample(marks, length, fracs):
    """Four points along `marks`. The last one stays on the grab point.
    A chain longer than the finger starts further along the path."""
    marks = [Vector(m) for m in marks]
    tip = marks[-1].copy()
    cum = [0.0]
    for a, b in zip(marks, marks[1:]):
        cum.append(cum[-1] + (b - a).length)
    total = cum[-1]
    if total < 1e-6:
        return [tip.copy() for _ in range(len(fracs) + 1)]
    start = max(total - length, 0.0)

    def at(dist):
        dist = min(max(dist, 0.0), total)
        for i in range(len(marks) - 1):
            if cum[i + 1] >= dist - 1e-9:
                span = cum[i + 1] - cum[i]
                t = 0.0 if span < 1e-8 else (dist - cum[i]) / span
                return marks[i].lerp(marks[i + 1], t)
        return tip.copy()

    pts = [at(start)]
    walked = 0.0
    for frac in fracs:
        walked += frac * length
        pts.append(at(start + walked))
    pts[-1] = tip
    return pts


def _chain_from_tip(marks, length, fracs):
    """Joints along `marks`, tip fixed on the last point.

    A short path is extended backward along its first step. The middle is
    never pushed off the path: that bow left the fingers in the air in front
    of the grip and dropped the index through the trigger guard."""
    marks = [Vector(m) for m in marks]
    if len(marks) < 2:
        return [marks[0].copy() for _ in range(len(fracs) + 1)]
    total = _polyline_length(marks)
    if total < length:
        direction = marks[0] - marks[1]
        if direction.length < 1e-6:
            direction = Vector((0.0, -1.0, 0.0))
        marks = [marks[0] + direction.normalized() * (length - total + 0.001)] + marks
    return _resample(marks, length, fracs)


def _bow_chain(start, end, length, fracs, bend):
    """Four joints from `start` to `end`. The finger bows toward `bend`
    so it goes around the gun instead of taking a straight line through it.
    `start` and `end` stay put. `fracs` are the three segment fractions."""
    start, end = Vector(start), Vector(end)
    bend = Vector(bend)
    chord = end - start
    dist = chord.length
    if dist < 1e-4:
        return [start.copy() for _ in range(len(fracs) + 1)]
    direction = chord / dist
    if length + 0.002 < dist:
        end = start + direction * max(length - 0.002, 0.004)
        chord = end - start
        dist = chord.length
        direction = chord / dist
    bend = bend - direction * bend.dot(direction)
    if bend.length < 1e-6:
        bend = Vector((0.0, 0.0, 1.0)).cross(direction)
    bend.normalize()

    def curve(sag):
        mid = (start + end) * 0.5 + bend * sag
        control = 2.0 * mid - 0.5 * (start + end)
        pts = []
        for i in range(33):
            t = i / 32
            u = 1.0 - t
            pts.append(u * u * start + 2.0 * u * t * control + t * t * end)
        pts[-1] = end.copy()
        return pts

    best = curve(0.0)
    if length > dist + 0.002:
        lo, hi = 0.0, min(length * 0.45, max(length - dist, dist))
        for _ in range(14):
            sag = (lo + hi) * 0.5
            pts = curve(sag)
            best = pts
            if _polyline_length(pts) < length:
                lo = sag
            else:
                hi = sag
    cum = [0.0]
    for a, b in zip(best, best[1:]):
        cum.append(cum[-1] + (b - a).length)
    total = cum[-1] or 1.0

    def at(dist_along):
        dist_along = min(max(dist_along, 0.0), total)
        for i in range(len(best) - 1):
            if cum[i + 1] >= dist_along - 1e-9:
                span = cum[i + 1] - cum[i]
                t = 0.0 if span < 1e-8 else (dist_along - cum[i]) / span
                return best[i].lerp(best[i + 1], t)
        return best[-1].copy()

    pts = [start.copy()]
    walked = 0.0
    reach = min(length, total)
    for frac in fracs[:-1]:
        walked += frac * reach
        pts.append(at(walked))
    pts.append(end.copy())
    for i in range(3):
        if (pts[i + 1] - pts[i]).length < 0.008:
            step = end - start
            if step.length < 1e-6:
                step = Vector((0.0, 0.01, 0.0))
            pts[i + 1] = pts[i] + step.normalized() * 0.008
    return pts


def _clear_chain(cloud, pts, gap):
    """Push joints that sit inside a part out to `gap` beyond its surface."""
    if not cloud:
        return [Vector(p) for p in pts]
    centre = sum((Vector(p) for p in cloud), Vector()) / len(cloud)
    out = []
    for p in pts:
        p = Vector(p)
        nearest = Vector(min(cloud, key=lambda q: (Vector(q) - p).length_squared))
        inside = (p - centre).length + 0.001 < (nearest - centre).length
        if inside or (p - nearest).length < gap * 0.65:
            away = nearest - centre
            if away.length < 1e-6:
                away = Vector((0.0, 0.0, 1.0))
            out.append(nearest + away.normalized() * gap)
        else:
            out.append(p)
    return out


def for_viewmodel(part_boxes, surfaces=None):
    """Both arms on the AK, in view space. Each joint sits on a named part.

    Right hand: wrist and the three wrap fingers on pistol_grip, index pad on
    trigger, thumb over the top of pistol_grip. The index stays above the
    trigger guard; the other fingers wrap below it.
    Left hand: heel under lower_handguard, thumb along its near (left) side,
    fingers up the far side. That is the hold block in ak47.json. The magazine
    is not a hold.

    Replaces the body-rig arms. Same bone names the viewmodel rig already expects.
    Returns (bones, mesh) in the form fp_arms.build_arms returns."""
    import bmesh
    here = os.path.dirname(os.path.abspath(__file__))
    spec = json.load(open(os.path.join(here, "..", "..", "assets", "source", "arms", "hand.json")))
    at = _points(spec)
    sur = surfaces or {}

    def box(name):
        for key, val in part_boxes.items():
            if key == name or key.startswith(name + "."):
                return val
        return None

    def touch(name, axis, sign, near, gap, z=None, y=None, tol=0.016):
        """Point `gap` outside one face of a named part.

        A single station (only z, or only y) uses the outline at that station.
        A face with no station uses the vertex nearest `near`."""
        cloud = sur.get(name) or []
        if z is not None and y is None:
            hit = _silhouette(cloud, 2, z, axis, sign, near)
        elif y is not None and z is None:
            hit = _silhouette(cloud, 1, y, axis, sign, near)
        else:
            band = _band(cloud, z, y, tol) if (z is not None or y is not None) else cloud
            hit = _on_face(band, axis, sign, near)
        if hit is None and cloud:
            hit = min(cloud, key=lambda p: (p - Vector(near)).length_squared).copy()
            print(f"fp {name} station miss, closest {(hit - Vector(near)).length * 1000:.0f} mm"
                  f" near ({near.x:.3f},{near.y:.3f},{near.z:.3f})")
        if hit is None:
            print(f"fp no surface {name}")
            return Vector(near)
        outward = Vector((0.0, 0.0, 0.0))
        outward[axis] = float(sign)
        return hit + outward * gap

    def finger_length(fname):
        finger = spec["fingers"][fname]
        scale = 1.0 if fname == "thumb" else spec.get("finger_scale", 1.0)
        return (at(finger["tip_px"]) - at(finger["base_px"])).length * scale

    def finger_radius(fname):
        # Matches the glove tube in _organic_arm (half the traced width plus 2 mm).
        return spec["fingers"][fname]["width_m"] / 2 + 0.0018

    grip, trig = box("pistol_grip"), box("trigger")
    low, up = box("lower_handguard"), box("upper_handguard")
    guard = box("trigger_guard")
    if not grip or not low or not trig:
        raise RuntimeError("ak parts missing: " + " ".join(sorted(part_boxes)))
    (gx0, gy0, gz0), (gx1, gy1, gz1) = grip
    (lx0, ly0, lz0), (lx1, ly1, lz1) = low
    (tx0, ty0, tz0), (tx1, ty1, tz1) = trig
    if guard:
        (qx0, qy0, qz0), (qx1, qy1, qz1) = guard
    else:
        qz0, qz1 = gz1 - 0.03, gz1
    print(f"fp grip x {gx0:.3f}-{gx1:.3f} y {gy0:.3f}-{gy1:.3f} z {gz0:.3f}-{gz1:.3f}"
          f"  handguard x {lx0:.3f}-{lx1:.3f} y {ly0:.3f}-{ly1:.3f} z {lz0:.3f}-{lz1:.3f}")
    print("fp grabs r: pistol_grip + trigger  l: heel under lower_handguard, thumb on the near side")

    # Hold from ak47.json: right hand on the pistol grip (index straight along
    # the frame, three fingers around the grip, thumb over the top). Left hand
    # on the lower handguard (heel under the wood, thumb along the near side,
    # fingers on the far side). Each finger is its own arc. A shared surface
    # path stacked the knuckles on one line and the fingers read as a mitten.
    grip_cloud = sur.get("pistol_grip") or []
    low_cloud = sur.get("lower_handguard") or []
    gh = max(gz1 - gz0, 1e-4)
    gd = max(gy1 - gy0, 1e-4)
    ly = max(ly1 - ly0, 1e-4)
    lh = max(lz1 - lz0, 1e-4)

    def segs(fname):
        return spec["fingers"][fname]["segments"]

    roof = qz0 - finger_radius("middle") - 0.003
    floor = gz0 + finger_radius("pinky") + 0.004
    zspan = max(roof - floor, 0.02)
    z_wrap = [roof - zspan * i / 2.0 for i in range(3)]

    def wrap_grip(fname, z):
        rad = finger_radius(fname)
        cap = qz0 - rad - 0.001
        z = min(z, cap)
        knuckle = Vector((gx1 + rad + 0.008, gy1 - 0.006, z))
        tip = touch("pistol_grip", 0, -1, Vector((gx0, gy1 - 0.004, z)), rad, z=z, y=gy1 - 0.006)
        tip.z = min(tip.z, cap)
        pts = _bow_chain(knuckle, tip, finger_length(fname), segs(fname), Vector((0.0, 1.0, -0.2)))
        pts = _clear_chain(grip_cloud, pts, rad)
        for p in pts:
            if p.z > cap:
                p.z = cap
        return pts

    def index_marks():
        # Straight above the guard. Only the last joint drops onto the trigger.
        rad = finger_radius("index")
        length = finger_length("index")
        frac = segs("index")
        pad = touch("trigger", 1, -1, Vector(((tx0 + tx1) / 2, ty0, tz1)), rad * 0.85)
        straight_z = max(qz1 + rad + 0.003, pad.z + 0.006)
        distal = length * frac[2]
        drop = straight_z - pad.z
        if abs(drop) < distal:
            back = math.sqrt(max(distal * distal - drop * drop, 1e-6))
        else:
            back = 0.006
        dip = Vector((pad.x, pad.y - back, straight_z))
        pip = Vector((dip.x, dip.y - length * frac[1], straight_z))
        knuckle = Vector((gx1 + rad * 0.45, pip.y - length * frac[0], straight_z))
        knuckle = touch("pistol_grip", 0, 1, knuckle, rad * 0.4, z=knuckle.z, y=knuckle.y, tol=0.02)
        knuckle.z = straight_z
        pip.z = straight_z
        dip.z = straight_z
        pts = _clear_chain(grip_cloud, [knuckle, pip, dip], rad * 0.55)
        pts.append(pad)
        for p in pts[:3]:
            if p.z < straight_z:
                p.z = straight_z
        return pts

    def thumb_r():
        rad = finger_radius("thumb")
        web_y = gy0 + 0.38 * gd
        tip_y = gy0 + 0.78 * gd
        start = touch("pistol_grip", 0, 1, Vector((gx1, web_y, gz0 + 0.70 * gh)), rad * 0.45,
                      z=gz0 + 0.70 * gh, y=web_y)
        tip = touch("pistol_grip", 2, 1, Vector(((gx0 + gx1) * 0.5, tip_y, gz1)), rad, y=tip_y)
        return _clear_chain(grip_cloud, _bow_chain(start, tip, finger_length("thumb"), segs("thumb"),
                                                   Vector((0.0, 0.25, 1.0))), rad)

    front = ly1 - 0.02
    back = ly0 + 0.025
    yspan = max(front - back, 0.05)
    y_fingers = [front - yspan * i / 3.0 for i in range(4)]

    def wrap_guard(fname, y):
        # Heel is under the wood. The finger comes up the far (right) side.
        rad = finger_radius(fname)
        y = min(max(y, ly0 + 0.02), ly1 - 0.02)
        knuckle = Vector(((lx0 + lx1) * 0.45, y, lz0 - rad - 0.006))
        tip = touch("lower_handguard", 0, 1, Vector((lx1, y, lz0 + 0.55 * lh)), rad, y=y)
        centre = Vector(((lx0 + lx1) * 0.5, y, (lz0 + lz1) * 0.5))
        bend = (knuckle + tip) * 0.5 - centre
        if bend.length < 1e-6:
            bend = Vector((1.0, 0.0, -0.4))
        return _clear_chain(low_cloud, _bow_chain(knuckle, tip, finger_length(fname), segs(fname), bend), rad)

    def thumb_l():
        # Along the near (left) side, pointing forward. Not over the top.
        rad = finger_radius("thumb")
        y0 = ly0 + 0.40 * ly
        start = Vector((lx0 - rad - 0.004, y0, lz0 + 0.22 * lh))
        tip = Vector((lx0 - rad * 0.7, min(y0 + 0.055, ly1 - 0.012), lz0 + 0.48 * lh))
        return _clear_chain(low_cloud, _bow_chain(start, tip, finger_length("thumb"), segs("thumb"),
                                                  Vector((-1.0, 0.0, 0.15))), rad)

    right_marks = {
        "index": index_marks(),
        "middle": wrap_grip("middle", z_wrap[0]),
        "ring": wrap_grip("ring", z_wrap[1]),
        "pinky": wrap_grip("pinky", z_wrap[2]),
        "thumb": thumb_r(),
    }
    left_marks = {
        "index": wrap_guard("index", y_fingers[0]),
        "middle": wrap_guard("middle", y_fingers[1]),
        "ring": wrap_guard("ring", y_fingers[2]),
        "pinky": wrap_guard("pinky", y_fingers[3]),
        "thumb": thumb_l(),
    }

    def knuckle_row(marks):
        return sum((marks[n][0] for n in ("index", "middle", "ring", "pinky")), Vector()) / 4

    wrist_r = knuckle_row(right_marks) + Vector((0.62, -0.70, -0.35)).normalized() * 0.090
    wrist_l = knuckle_row(left_marks) + Vector((-0.20, -0.45, -0.87)).normalized() * 0.085

    grabs = {
        "r": {
            "palm": Vector((-1.0, 0.0, 0.0)),
            "palm_facing": Vector((-1.0, 0.0, 0.0)),
            "wrist": wrist_r,
            "wrist_on": "pistol_grip",
            "out": 1.0,
            "where": {
                "index": "trigger", "middle": "pistol_grip", "ring": "pistol_grip",
                "pinky": "pistol_grip", "thumb": "pistol_grip",
            },
            "marks": right_marks,
        },
        "l": {
            "palm": Vector((0.0, 0.0, 1.0)),
            "palm_facing": Vector((0.0, 0.0, 1.0)),
            "wrist": wrist_l,
            "wrist_on": "lower_handguard",
            "out": -1.0,
            "where": {
                "index": "lower_handguard", "middle": "lower_handguard",
                "ring": "lower_handguard", "pinky": "lower_handguard",
                "thumb": "lower_handguard",
            },
            "marks": left_marks,
        },
    }
    # The two straight index joints stay above the guard. The pad is left
    # on the trigger, and the last joint is the only one that may drop.

    arm_data = bpy.data.armatures.new("fp_arm_rig")
    rig = bpy.data.objects.new("fp_arm_rig", arm_data)
    bpy.context.scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='EDIT')
    built = []
    for s, hand in grabs.items():
        palm = Vector(hand["palm"]).normalized()
        wrist = Vector(hand["wrist"])
        shoulder, elbow = _combat_elbow(wrist, hand["out"])
        chains = {}
        for fname in spec["fingers"]:
            pts = [Vector(p) for p in hand["marks"][fname]]
            if len(pts) != 4:
                pts = _chain_from_tip(pts, finger_length(fname), spec["fingers"][fname]["segments"])
            chains[fname] = pts
        # A shared sample used to drop two fingers on one bone. Keep them apart.
        axis, step = (2, -0.016) if s == "r" else (1, -0.016)
        order = ("middle", "ring", "pinky") if s == "r" else ("index", "middle", "ring", "pinky")
        for a, bname in zip(order, order[1:]):
            if abs(chains[a][0][axis] - chains[bname][0][axis]) < 0.012:
                delta = Vector((0.0, 0.0, 0.0))
                delta[axis] = step
                chains[bname] = [p + delta for p in chains[bname]]
        knuckle = sum((chains[n][0] for n in ("index", "middle", "ring", "pinky")), Vector()) / 4
        fore = (wrist - elbow).normalized()
        want = knuckle - wrist
        if want.length < 1e-4:
            want = fore * 0.090
        # More than 25° folds the wrist. Turn the hand toward the knuckles and stop there.
        if fore.angle(want) > math.radians(25):
            axis = fore.cross(want)
            want = (Matrix.Rotation(math.radians(25), 3, axis) @ fore) * min(want.length, 0.090) if axis.length > 1e-6 else fore * 0.090
        hand_end = wrist + want.normalized() * min(max(want.length, 0.05), 0.090)
        wrist_ang = math.degrees(fore.angle(hand_end - wrist))
        bend = math.degrees((elbow - shoulder).angle(wrist - elbow))
        _bone(rig, f"upperarm_{s}", shoulder, elbow, None, palm)
        _bone(rig, f"forearm_{s}", elbow, wrist, f"upperarm_{s}", palm)
        _bone(rig, f"hand_{s}", wrist, hand_end, f"forearm_{s}", palm)
        print(f"fp {s} wrist on {hand['wrist_on']} ({wrist.x:.3f},{wrist.y:.3f},{wrist.z:.3f})"
              f" elbow ({elbow.x:.3f},{elbow.y:.3f},{elbow.z:.3f})"
              f" bend {bend:.0f} deg  wrist {wrist_ang:.0f} deg")
        for fname, finger in spec["fingers"].items():
            pts = chains[fname]
            where = hand["where"][fname]
            parent = f"hand_{s}"
            for i in range(3):
                head, tail = pts[i], pts[i + 1]
                if (tail - head).length < 0.004:
                    along = pts[-1] - pts[0]
                    if along.length < 1e-6:
                        along = Vector((0.0, 0.01, 0.0))
                    tail = head + along.normalized() * 0.004
                    pts[i + 1] = tail
                bone_name = f"{fname}_{i + 1:02d}_{s}"
                _bone(rig, bone_name, head, tail, parent, palm)
                parent = bone_name
            cloud = sur.get(where) or []
            off = min((pts[-1] - p).length for p in cloud) * 1000 if cloud else -1
            skin = off - finger_radius(fname) * 1000
            print(f"fp {fname}_{s} on {where} tip ({pts[-1].x:.3f},{pts[-1].y:.3f},{pts[-1].z:.3f})"
                  f"  bone {off:.0f} mm  skin {skin:.0f} mm")
        built.append({
            "side": s,
            "shoulder": shoulder.copy(),
            "elbow": elbow.copy(),
            "wrist": wrist.copy(),
            "knuckle": knuckle.copy(),
            # Right palm into the grip (-X). Left palm up into the underside of the handguard.
            "palm_facing": Vector(hand["palm_facing"]),
            "fingers": [(fname, [Vector(p) for p in chains[fname]], spec["fingers"][fname]["width_m"])
                        for fname in spec["fingers"]],
        })
    bpy.ops.object.mode_set(mode='OBJECT')

    mesh_data = bpy.data.meshes.new("fp_arms")
    mesh = bpy.data.objects.new("fp_arms", mesh_data)
    bpy.context.scene.collection.objects.link(mesh)
    groups = {bone.name: mesh.vertex_groups.new(name=bone.name).index for bone in rig.data.bones}
    bm = bmesh.new()
    layer = bm.verts.layers.deform.new()
    for arm in built:
        _organic_arm(bm, layer, groups, arm)
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    print(f"fp mesh {len(bm.verts)} verts {len(bm.faces)} faces")
    bm.to_mesh(mesh_data)
    bm.free()
    mesh.parent = rig
    modifier = mesh.modifiers.new("Armature", 'ARMATURE')
    modifier.object = rig

    bpy.ops.object.mode_set(mode='OBJECT')
    bpy.context.view_layer.objects.active = mesh
    mesh.select_set(True)
    bpy.ops.object.modifier_apply(modifier="Armature")
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='POSE')
    bpy.ops.pose.armature_apply(selected=False)
    bpy.ops.object.mode_set(mode='OBJECT')

    sleeve = bpy.data.materials.get("os_arms_sleeve") or bpy.data.materials.new("os_arms_sleeve")
    glove = bpy.data.materials.get("os_arms_glove") or bpy.data.materials.new("os_arms_glove")
    for mat, rgba in ((sleeve, (0.10, 0.11, 0.12, 1)), (glove, (0.035, 0.035, 0.035, 1))):
        mat.diffuse_color = rgba
    mesh_data.materials.clear()
    mesh_data.materials.append(sleeve)
    mesh_data.materials.append(glove)
    # Glove is everything skinned to a hand or finger bone.
    glove_groups = {i for name, i in groups.items() if not name.startswith(("upperarm", "forearm"))}
    for poly in mesh_data.polygons:
        owners = {}
        for vert_index in poly.vertices:
            for g in mesh_data.vertices[vert_index].groups:
                owners[g.group] = owners.get(g.group, 0.0) + g.weight
        poly.material_index = 1 if owners and max(owners, key=owners.get) in glove_groups else 0
        poly.use_smooth = True

    bones = []
    for bone in rig.data.bones:
        parent = bone.parent.name if bone.parent else None
        bones.append((bone.name, bone.head_local.copy(), bone.tail_local.copy(),
                      bone.matrix_local.to_3x3().col[2].copy(), parent))
    mesh.modifiers.clear()
    mesh.parent = None
    bpy.data.objects.remove(rig, do_unlink=True)
    mesh.name = "fp_arms"
    return bones, mesh


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    spec = os.path.join(here, "..", "..", "assets", "source", "arms", "hand.json")
    rig, mesh, moved = build(spec)
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    out = args[0] if args else None
    if out:
        bpy.ops.object.select_all(action='DESELECT')
        rig.select_set(True)
        mesh.select_set(True)
        bpy.context.view_layer.objects.active = rig
        bpy.ops.export_scene.gltf(filepath=out, export_format='GLB', use_selection=True)
        print("wrote", out)
    if moved <= 0:
        sys.exit(2)


if __name__ == "__main__":
    main()
