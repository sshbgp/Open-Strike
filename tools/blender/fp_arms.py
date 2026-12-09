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


# Relaxed minimum curl per joint (degrees): a finger resting on the gun at rest still bends.
MIN_CURL = {"01": 15, "02": 25, "03": 15}


def _grip_fingers(rig, side, bvh, palm, hand_spec, trigger_finger=False, only_finger=None,
                  target_gap=0.0015):
    """Fit each finger joint to the weapon surface, keeping the trigger finger nearly straight."""
    for finger in FINGERS:
        if only_finger is not None and finger != only_finger:
            continue
        finger_spec = hand_spec["fingers"][finger]
        for j in ("01", "02", "03"):
            pb = rig.pose.bones.get(f"{finger}_{j}_{side}")
            if pb is None:
                continue

            # Curl sign: the one that moves the joint toward the palm side.
            tip = pb.tail.copy()
            pb.rotation_mode = 'XYZ'
            pb.rotation_euler.x = math.radians(10)
            bpy.context.view_layer.update()
            sign = 1.0 if (pb.tail - tip).dot(palm) > 0 else -1.0

            joint = int(j) - 1
            radius = finger_spec["width_m"] * 0.5 * 1.35 * (1.0 - 0.08 * joint)
            if trigger_finger and finger == "index":
                minimum, maximum = 0, (12, 16, 24)[joint]
            else:
                minimum, maximum = MIN_CURL[j], 95

            def fit_cost(angle):
                pb.rotation_euler.x = sign * math.radians(angle)
                bpy.context.view_layer.update()
                head, tail = pb.head.copy(), pb.tail.copy()
                nearest = bvh.find_nearest(tail, 0.12)
                if nearest[0] is None:
                    return 1.0e3
                gap = (Vector(nearest[0]) - tail).length - radius
                cost = abs(gap - target_gap)

                segment = tail - head
                if segment.length > radius + 0.01:
                    direction = segment.normalized()
                    start = head + direction * 0.006
                    ray_length = segment.length - radius - 0.003
                    hit = bvh.ray_cast(start, direction, ray_length)
                    if hit[0] is not None:
                        cost += 0.02
                return cost + angle * 1.0e-6

            coarse = range(minimum, maximum + 1, 3)
            best_angle = min(coarse, key=fit_cost)
            refine = range(max(minimum, best_angle - 3), min(maximum, best_angle + 3) + 1)
            best_angle = min(refine, key=fit_cost)
            pb.rotation_euler.x = sign * math.radians(best_angle)
            bpy.context.view_layer.update()

def _surface_contact_targets(rig, side, bvh, hand_spec, target_gaps=None):
    """Offset each nearby surface point by the modeled glove radius."""
    targets = {}
    for finger in FINGERS:
        tip = rig.pose.bones.get(f"{finger}_03_{side}")
        if tip is None:
            continue
        point, normal, _, _ = bvh.find_nearest(tip.tail, 0.12)
        if point is None or normal is None:
            continue
        point = Vector(point)
        normal = Vector(normal).normalized()
        toward_hand = tip.tail - point
        if toward_hand.length > 1.0e-5 and toward_hand.dot(normal) > 0.0:
            normal = toward_hand.normalized()
        finger_spec = hand_spec["fingers"][finger]
        radius = finger_spec["width_m"] * 0.5 * 1.35 * 0.84
        target_gap = (target_gaps or {}).get(finger, 0.0015)
        targets[finger] = point + normal * (radius + target_gap)
    return targets


def _report_fingertip_gaps(rig, side, bvh, hand_spec, surfaces=None):
    for finger in FINGERS:
        tip = rig.pose.bones.get(f"{finger}_03_{side}")
        if tip is None:
            continue
        nearest = (surfaces or {}).get(finger, bvh).find_nearest(tip.tail, 0.12)
        if nearest[0] is None:
            print(f"grip contact {side}.{finger}: no contact surface within 120 mm (miss)")
            continue
        radius = hand_spec["fingers"][finger]["width_m"] * 0.5 * 1.35 * 0.84
        skin_gap = (Vector(nearest[0]) - tip.tail).length - radius
        status = "ok" if 0.0 <= skin_gap <= 0.003 else "miss"
        print(f"grip contact {side}.{finger}: skin gap {skin_gap * 1000:+.1f} mm ({status})")


def _correct_fingertip_penetrations(rig, side, bvh, hand_spec, palm, target_gaps):
    """Re-fit tips that landed inside a nearer contact surface."""
    for _ in range(3):
        penetrating = {}
        for finger in FINGERS:
            tip = rig.pose.bones.get(f"{finger}_03_{side}")
            if tip is None:
                continue
            nearest = bvh.find_nearest(tip.tail, 0.12)
            if nearest[0] is None:
                continue
            radius = hand_spec["fingers"][finger]["width_m"] * 0.5 * 1.35 * 0.84
            gap = (Vector(nearest[0]) - tip.tail).length - radius
            if gap < 0.0:
                penetrating[finger] = gap
        if not penetrating:
            return

        targets = _surface_contact_targets(rig, side, bvh, hand_spec, target_gaps)
        corrections = {finger: targets[finger] for finger in penetrating if finger in targets}
        if not corrections:
            return
        _ik_fingers(rig, side, corrections, bvh, palm, fallback_on_miss=True)

        improved = False
        for finger, old_gap in penetrating.items():
            tip = rig.pose.bones.get(f"{finger}_03_{side}")
            if tip is None:
                continue
            nearest = bvh.find_nearest(tip.tail, 0.12)
            if nearest[0] is None:
                continue
            radius = hand_spec["fingers"][finger]["width_m"] * 0.5 * 1.35 * 0.84
            gap = (Vector(nearest[0]) - tip.tail).length - radius
            improved |= gap > old_gap + 1e-5
        if not improved:
            return


def _fist_fingers(rig, side, palm):
    """Close an off-hand into a relaxed fist when the weapon is held one-handed."""
    for finger in FINGERS:
        for j, angle in (("01", 48), ("02", 58), ("03", 48)):
            pb = rig.pose.bones.get(f"{finger}_{j}_{side}")
            if pb is None:
                continue
            tip = pb.tail.copy()
            pb.rotation_mode = 'XYZ'
            pb.rotation_euler.x = math.radians(10)
            bpy.context.view_layer.update()
            sign = 1.0 if (pb.tail - tip).dot(palm) > 0 else -1.0
            pb.rotation_euler.x = sign * math.radians(angle)
            bpy.context.view_layer.update()


def _own_hands(rig, mesh):
    """Swap MPFB's hand skin for our hand built from the traced spec (assets_src/arms/hand.json),
    grown on the same bones, so posing, finger grip and clips work unchanged."""
    import bmesh
    import json
    import os
    import build_hand
    spec_path = os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "..", "assets_src", "arms", "hand.json"
    )
    spec = json.load(open(spec_path))
    bone_names = {b.name for b in rig.data.bones}
    gname = {g.index: g.name for g in mesh.vertex_groups}
    hand_bones = {n for n in bone_names if n.startswith(("hand_",) + FINGERS)}
    bm = bmesh.new()
    bm.from_mesh(mesh.data)
    layer = bm.verts.layers.deform.active
    # Clean flat cut across each wrist (bone ownership zig-zags); the new hand's cuff covers it.
    planes = []
    for side in ("r", "l"):
        wrist = rig.matrix_world @ rig.data.bones[f"hand_{side}"].head_local
        elbow = rig.matrix_world @ rig.data.bones[f"lowerarm_{side}"].head_local
        planes.append((wrist, (wrist - elbow).normalized()))
    drop = []
    for v in bm.verts:
        past = any((v.co - w).dot(d) > -WRIST_CUT and (v.co - w).length < 0.25 for w, d in planes)
        if past:  # plane only: ownership-based removal left ragged holes behind the cut
            drop.append(v)
    bmesh.ops.delete(bm, geom=drop, context='VERTS')
    # The cut leaves small loose MPFB scraps near the wrists; they poke through the new hand.
    seen = set()
    scraps = []
    for v in bm.verts:
        if v in seen:
            continue
        isl, stack = [], [v]
        seen.add(v)
        while stack:
            x = stack.pop()
            isl.append(x)
            for e in x.link_edges:
                y = e.other_vert(x)
                if y not in seen:
                    seen.add(y)
                    stack.append(y)
        if len(isl) < 300 and any((isl[0].co - w).length < 0.3 for w, _ in planes):
            scraps += isl
    bmesh.ops.delete(bm, geom=scraps, context='VERTS')
    print(f"own_hands: removed {len(scraps)} loose scrap verts near the wrists")
    bm.to_mesh(mesh.data)
    bm.free()
    new = [build_hand.hand_on_bones(rig, side, spec) for side in ("r", "l")]
    bpy.ops.object.select_all(action='DESELECT')
    for o in new:
        o.select_set(True)
    mesh.select_set(True)
    bpy.context.view_layer.objects.active = mesh
    bpy.ops.object.join()
    return spec


WRIST_CUT = 0.05  # sleeve skin ends inside the glove cuff, so the cut is not a visible ring
PALM_GAP = 0.004  # metres between the support-hand grip point and the gun surface
PALM_HALF = 0.015  # half the hand thickness (assets_src/arms/hand.json): palm surface to bone line
WRIST_BEND = 20.0  # degrees between forearm and hand in a relaxed firm grip (real range ~10-30)


def _natural_arm(rig, side, h):
    """Arm laid out from the hand back, like a real one: forearm only WRIST_BEND degrees off the
    hand's line (bent down and outward), elbow one forearm length back, shoulder one upper-arm
    length behind and below the elbow. Overrides h["shoulder"] and h["pole"]."""
    f, p = Vector(h["fingers"]).normalized(), Vector(h["palm"]).normalized()
    wrist = Vector(h["grip"]) - f * 0.075 - p * PALM_HALF
    out = 1.0 if side == "r" else -1.0
    # Elbow below and behind the hand, forearm rising at roughly 40 degrees.
    to_elbow = Vector((out * 0.35, -0.72, -0.60)).normalized()
    fore_len = rig.data.bones["lowerarm_" + side].length
    upper = rig.data.bones["upperarm_" + side].length
    elbow = wrist + to_elbow * fore_len
    to_shoulder = Vector((out * 0.12, -0.70, -0.70)).normalized()
    h["shoulder"] = elbow + to_shoulder * upper * 0.97
    h["pole"] = elbow + Vector((out * 0.2, 0.0, -1.0)).normalized() * 0.3
    # The hand continues the forearm. Bend it toward the authored grip by at most
    # WRIST_BEND, so the wrist is not kinked off the arm.
    along = (wrist - elbow).normalized()
    ang = along.angle(f)
    limit = math.radians(WRIST_BEND)
    if ang > limit:
        axis = along.cross(f)
        f = along if axis.length < 1e-6 else (Matrix.Rotation(limit, 3, axis) @ along).normalized()
        h["fingers"] = f
        p = Vector(h["palm"]) - f * Vector(h["palm"]).dot(f)
        h["palm"] = (p if p.length > 1e-6 else Vector((0.0, 0.0, 1.0))).normalized()


def _with_hand(bvh, tris_v, tris_f, mesh, side, include_weapon=True):
    """Build a BVH for the posed hand, optionally combined with the weapon surfaces."""
    ev = mesh.evaluated_get(bpy.context.evaluated_depsgraph_get())
    hand = {g.index for g in mesh.vertex_groups if g.name.endswith("_" + side) and g.name.startswith(("hand_",) + FINGERS)}
    own = {v.index for v in mesh.data.vertices if v.groups and max(v.groups, key=lambda g: g.weight).group in hand}
    if not own:
        if not include_weapon:
            raise RuntimeError(f"cannot fit a wrapping hand: no posed hand geometry for side {side}")
        return bvh
    base = len(tris_v) if include_weapon else 0
    verts = (list(tris_v) if include_weapon else []) + [mesh.matrix_world @ v.co for v in ev.data.vertices]
    faces = (list(tris_f) if include_weapon else []) + [
        [base + i for i in p.vertices] for p in ev.data.polygons if all(i in own for i in p.vertices)]
    return BVHTree.FromPolygons(verts, faces)


def _ak_finger_targets(weapon_meshes):
    """Where each AK finger lands, from the gun's own shape. Right hand wraps the pistol grip
    (index along the frame, three fingers on the far face, thumb over the top). Left hand is a
    C-clamp on the lower handguard (fingers on the far side, thumb on top)."""
    pts = []
    deps = bpy.context.evaluated_depsgraph_get()
    for o in weapon_meshes:
        ev = o.evaluated_get(deps)
        pts += [o.matrix_world @ v.co for v in ev.data.vertices]
    if len(pts) < 50:
        return None
    y0, y1 = min(p.y for p in pts), max(p.y for p in pts)
    z0, z1 = min(p.z for p in pts), max(p.z for p in pts)

    def at(t, a, b):
        return a + (b - a) * t

    grip = [p for p in pts if at(0.18, y0, y1) < p.y < at(0.42, y0, y1) and p.z < at(0.45, z0, z1)]
    guard = [p for p in pts if at(0.50, y0, y1) < p.y < at(0.72, y0, y1)
             and at(0.35, z0, z1) < p.z < at(0.75, z0, z1)]
    if len(grip) < 30 or len(guard) < 30:
        print("ak fingers: could not find grip or handguard", len(grip), len(guard))
        return None

    def bounds(sel):
        return tuple((min(p[i] for p in sel), max(p[i] for p in sel)) for i in range(3))

    (gx0, gx1), (gy0, gy1), (gz0, gz1) = bounds(grip)
    (hx0, hx1), (hy0, hy1), (hz0, hz1) = bounds(guard)
    gy, gz = (gy0 + gy1) / 2, gz1 - gz0
    hy, hz = hy1 - hy0, hz1 - hz0
    # Tips land on the near faces. A target on the far side makes the finger try to pass through the gun.
    # Fingertip rests just off the surface. Right hand: index on the frame, three fingers
    # on the front of the pistol grip, thumb on top. Left hand: four fingers under the
    # handguard, thumb on top.
    right = {
        "index": Vector((gx1 + 0.01, gy1 - 0.02, gz1 + 0.015)),
        "middle": Vector(((gx0 + gx1) / 2, gy1 + 0.012, gz0 + 0.55 * gz)),
        "ring": Vector(((gx0 + gx1) / 2, gy + 0.01, gz0 + 0.35 * gz)),
        "pinky": Vector(((gx0 + gx1) / 2, gy - 0.01, gz0 + 0.18 * gz)),
        "thumb": Vector(((gx0 + gx1) / 2, gy0 + 0.015, gz1 + 0.01)),
    }
    left = {
        "index": Vector(((hx0 + hx1) / 2, hy0 + 0.70 * hy, hz0 - 0.01)),
        "middle": Vector(((hx0 + hx1) / 2, hy0 + 0.52 * hy, hz0 - 0.01)),
        "ring": Vector(((hx0 + hx1) / 2, hy0 + 0.36 * hy, hz0 - 0.008)),
        "pinky": Vector(((hx0 + hx1) / 2, hy0 + 0.20 * hy, hz0 - 0.008)),
        "thumb": Vector(((hx0 + hx1) / 2, hy0 + 0.55 * hy, hz1 + 0.01)),
    }
    print("ak fingers: grip", tuple(round(v, 3) for v in (gx0, gy0, gz0)), "handguard", tuple(round(v, 3) for v in (hx0, hy0, hz0)))
    return {"r": right, "l": left}


def _in_reach(bvh, knuckle, target, reach):
    """Pull a grip mark back onto the gun and inside what this finger can reach."""
    aim = Vector(target) - knuckle
    if aim.length < 1e-5:
        return Vector(target)
    direction = aim.normalized()
    dist = min(aim.length, reach * 0.90)
    hit = bvh.ray_cast(knuckle + direction * 0.008, direction, dist)
    if hit[0] is not None:
        return hit[0] - direction * 0.006  # just off the surface, on the knuckle side
    near = bvh.find_nearest(knuckle + direction * dist, 0.05)
    if near[0] is not None and (near[0] - knuckle).length <= reach:
        return Vector(near[0])
    return knuckle + direction * dist


def _ak_right_from_knuckles(rig, boxes):
    """Right-hand marks from the posed knuckles and the named parts.
    Index reaches the trigger from the right, still pointing forward.
    The other three wrap to the far side of the pistol grip, in each finger's own plane."""
    def box(name):
        for key, val in boxes.items():
            if key == name or key.startswith(name + "."):
                return val
        return None

    grip, trig = box("pistol_grip"), box("trigger")
    if not grip:
        return {}
    (gx0, gy0, gz0), (gx1, gy1, gz1) = grip
    gh = max(gz1 - gz0, 1e-4)
    out = {}
    kn = rig.pose.bones["index_01_r"].head
    if trig:
        (tx0, ty0, tz0), (tx1, ty1, tz1) = trig
        out["index"] = Vector((min(kn.x, tx1 + 0.004), (ty0 + ty1) * 0.5, (tz0 + tz1) * 0.5))
    for finger, drop in (("middle", 0.012), ("ring", 0.018), ("pinky", 0.024)):
        kn = rig.pose.bones[f"{finger}_01_r"].head
        # Just past the front-left corner, so the curl crosses the front face
        # instead of taking a straight line through the grip.
        y = min(kn.y + 0.010, gy1 + 0.008)
        z = max(kn.z - drop, gz0 + 0.012)
        out[finger] = Vector((gx0 + 0.001, y, z))
    for finger, at in out.items():
        kn = rig.pose.bones[f"{finger}_01_r"].head
        print(f"ak mark {finger}: knuckle ({kn.x:.3f},{kn.y:.3f},{kn.z:.3f})"
              f" target ({at.x:.3f},{at.y:.3f},{at.z:.3f})")
    return out


def _aim_finger(rig, side, finger, target, palm):
    """Point a finger at a mark. One axis is not enough on this rig: its hinge
    swings through the grip instead of around the front, so each joint picks
    the local axis that moves the tip toward the mark without turning back."""
    joints = [rig.pose.bones[f"{finger}_{j}_{side}"] for j in ("01", "02", "03")]
    tipb = joints[-1]
    knuckle = joints[0].head.copy()
    for pb in joints:
        pb.rotation_mode = 'XYZ'
        pb.rotation_euler = (0.0, 0.0, 0.0)
    bpy.context.view_layer.update()
    mark = Vector(target)

    def cost(tip):
        d = (tip - mark).length
        direction = tip - tipb.head
        if finger == "index":
            if tip.x < mark.x - 0.008:
                d += 0.008
            if tip.z > mark.z + 0.010:
                d += 0.006
            if tip.y < knuckle.y - 0.005:
                d += 0.006
            if direction.y < 0.0:
                d += 0.004
            if direction.z > 0.012:
                d += 0.004
        else:
            if tip.y < knuckle.y - 0.006:
                d += 0.008
            if tip.x > knuckle.x + 0.008:
                d += 0.006
            if direction.y < -0.004:
                d += 0.006
        return d

    max_angle = 25 if finger == "index" else 60
    step = 2 if finger == "index" else 5
    for _ in range(3):
        for pb in joints:
            base = (pb.rotation_euler.x, pb.rotation_euler.y, pb.rotation_euler.z)
            best = (cost(tipb.tail), base)
            for axis in range(3):
                for deg in range(-max_angle, max_angle + 1, step):
                    ang = [base[0], base[1], base[2]]
                    ang[axis] = base[axis] + math.radians(deg)
                    pb.rotation_euler = ang
                    bpy.context.view_layer.update()
                    d = cost(tipb.tail.copy())
                    if d < best[0] - 1e-5:
                        best = (d, tuple(ang))
            pb.rotation_euler = best[1]
            bpy.context.view_layer.update()
            base = (pb.rotation_euler.x, pb.rotation_euler.y, pb.rotation_euler.z)
            best = (cost(tipb.tail), base)
            for axis in range(3):
                for deg in range(-step, step + 1):
                    ang = [base[0], base[1], base[2]]
                    ang[axis] = base[axis] + math.radians(deg)
                    pb.rotation_euler = ang
                    bpy.context.view_layer.update()
                    d = cost(tipb.tail.copy())
                    if d < best[0] - 1e-5:
                        best = (d, tuple(ang))
            pb.rotation_euler = best[1]
            bpy.context.view_layer.update()
    bpy.context.view_layer.update()
    tip = tipb.tail
    direction = tip - tipb.head
    print(f"finger fit {finger}_{side}: {round((tip - mark).length * 1000)} mm"
          f"  tipdir ({direction.x:.3f},{direction.y:.3f},{direction.z:.3f})"
          f"  at ({tip.x:.3f},{tip.y:.3f},{tip.z:.3f})")


def _ik_fingers(rig, side, aimed, bvh, palm=None, fallback_on_miss=False):
    """Fit fingertips without stretching; optionally keep the curled pose when IK misses."""
    posed = []
    posed_by_finger = {}
    original = {}
    made = []
    used = {}
    for finger, target in aimed.items():
        names = [f"{finger}_{j}_{side}" for j in ("01", "02", "03")]
        bones = [rig.pose.bones.get(n) for n in names]
        if any(b is None for b in bones):
            continue
        original[finger] = [b.matrix.copy() for b in bones]
        used[finger] = target
        tip = bones[-1]
        e = bpy.data.objects.new(f"ft_{finger}_{side}", None)
        bpy.context.scene.collection.objects.link(e)
        e.location = Vector(target)
        made.append(e)
        pole = bpy.data.objects.new(f"fpole_{finger}_{side}", None)
        bpy.context.scene.collection.objects.link(pole)
        knuckle, mid, tip_pos = bones[0].head, bones[1].tail, bones[2].tail
        span = tip_pos - knuckle
        along = span.dot(mid - knuckle) / max(span.length_squared, 1e-8)
        bend = (mid - knuckle) - span * along
        if bend.length < 1e-4:
            bend = Vector(palm) if palm is not None else Vector((0.0, 0.0, -1.0))
        pole.location = mid + bend.normalized() * 0.08
        made.append(pole)
        ik = tip.constraints.new('IK')
        ik.target = e
        ik.pole_target = pole
        ik.chain_count = 3
        ik.use_stretch = False
        posed.append(bones)
        posed_by_finger[finger] = bones
    for _ in range(3):
        bpy.context.view_layer.update()
    solved = [(pb, pb.matrix.copy()) for chain in posed for pb in chain]
    for chain in posed:
        for c in list(chain[-1].constraints):
            if c.type == 'IK':
                chain[-1].constraints.remove(c)
    for pb, mat in solved:
        pb.matrix = mat
        bpy.context.view_layer.update()
    for e in made:
        bpy.data.objects.remove(e, do_unlink=True)
    for finger, target in used.items():
        tip = rig.pose.bones.get(f"{finger}_03_{side}")
        if tip is not None:
            error = (tip.tail - Vector(target)).length
            if fallback_on_miss and error > 0.003:
                for pb, mat in zip(posed_by_finger[finger], original[finger]):
                    pb.matrix = mat
                    bpy.context.view_layer.update()
            forward = (tip.tail - tip.head).dot(Vector((0.0, 1.0, 0.0)))
            print(f"finger fit {finger}_{side}: {round((tip.tail - Vector(target)).length * 1000)} mm"
                  f"  forward {round(forward, 3)}"
                  f"{' (pre-fit retained)' if fallback_on_miss and error > 0.003 else ''}")


def _targets_from_parts(boxes):
    """Finger marks taken from the named AK parts, not from a box around the whole gun.
    Right: index above the trigger guard, three fingers down the front of the pistol grip,
    thumb over the top of the grip. Left: fingers under the lower handguard, thumb on the
    upper handguard."""
    def box(name):
        for key, val in boxes.items():
            if key == name or key.startswith(name + "."):
                return val
        return None

    grip, guard, trig, low, up = (box("pistol_grip"), box("trigger_guard"), box("trigger"),
                                  box("lower_handguard"), box("upper_handguard"))
    if not grip or not low:
        print("ak parts missing", sorted(boxes))
        return None
    (gx0, gy0, gz0), (gx1, gy1, gz1) = grip
    gh = gz1 - gz0
    if trig:
        (tx0, ty0, tz0), (tx1, ty1, tz1) = trig
        # Pad on the trigger, approached from the grip (behind, -Y), not past it.
        index_r = Vector(((tx0 + tx1) / 2, (ty0 + ty1) / 2, (tz0 + tz1) / 2))
    elif guard:
        (qx0, qy0, qz0), (qx1, qy1, qz1) = guard
        index_r = Vector((qx1 + 0.004, qy1 - 0.004, qz1 + 0.012))
    else:
        index_r = Vector((gx1 + 0.006, gy1, gz1 + 0.008))
    # Tips on the far side, near the front of the grip, so the curl goes around
    # the muzzle side of the grip instead of back toward the stock.
    gy = gy0 + 0.88 * (gy1 - gy0)
    right = {
        "index": index_r,
        "middle": Vector((gx0 - 0.010, gy, gz0 + 0.68 * gh)),
        "ring": Vector((gx0 - 0.010, gy - 0.004, gz0 + 0.46 * gh)),
        "pinky": Vector((gx0 - 0.008, gy - 0.008, gz0 + 0.26 * gh)),
        "thumb": Vector((gx0 + 0.002, gy0 + 0.012, gz1 - 0.002)),
    }
    (lx0, ly0, lz0), (lx1, ly1, lz1) = low
    span = ly1 - ly0
    if up:
        (ux0, uy0, uz0), (ux1, uy1, uz1) = up
        thumb_l = Vector(((ux0 + ux1) / 2, (uy0 + uy1) / 2, uz1 + 0.004))
    else:
        thumb_l = Vector(((lx0 + lx1) / 2, (ly0 + ly1) / 2, lz1 + 0.004))
    left = {
        "index": Vector(((lx0 + lx1) / 2, ly0 + 0.72 * span, lz0 + 0.004)),
        "middle": Vector(((lx0 + lx1) / 2, ly0 + 0.54 * span, lz0 + 0.003)),
        "ring": Vector(((lx0 + lx1) / 2, ly0 + 0.36 * span, lz0 + 0.003)),
        "pinky": Vector(((lx0 + lx1) / 2, ly0 + 0.18 * span, lz0 + 0.004)),
        "thumb": thumb_l,
    }
    print("ak parts used: pistol_grip trigger_guard lower_handguard", "upper_handguard" if up else "(no upper)")
    return {"r": right, "l": left}


def build_arms(weapon_meshes, hands, part_boxes=None):
    rig, mesh = _human()
    hand_spec = _own_hands(rig, mesh)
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
    if any(h.get("fit") == "ak47" for h in hands.values()):
        aimed = _targets_from_parts(part_boxes) if part_boxes else None
        if not aimed:
            aimed = _ak_finger_targets(weapon_meshes)
        if aimed:
            for side, h in hands.items():
                h["finger_targets"] = aimed
        # Palm on the part, not on whatever is in front of it. The trigger guard sits
        # in front of the pistol grip, and a ray from the knuckle hits the guard first.
        if part_boxes:
            grip = part_boxes.get("pistol_grip")
            low = part_boxes.get("lower_handguard")
            if grip and "r" in hands:
                (x0, y0, z0), (x1, y1, z1) = grip
                # Palm on the back half of the grip. With the fingers aimed mostly
                # down, they curl onto the front face instead of into the trigger guard.
                hands["r"]["grip"] = Vector((x1 + 0.006, y0 + 0.30 * (y1 - y0), z0 + 0.58 * (z1 - z0)))
                hands["r"]["palm"] = Vector((-1.0, 0.05, 0.0))
                hands["r"]["fingers"] = Vector((-0.05, 0.28, -0.96))
            if low and "l" in hands:
                (x0, y0, z0), (x1, y1, z1) = low
                hands["l"]["grip"] = Vector((x0 - 0.006, (y0 + y1) * 0.55, z0 + 0.08 * (z1 - z0)))
                hands["l"]["palm"] = Vector((0.25, 0.0, 1.0)).normalized()
                hands["l"]["fingers"] = Vector((0.15, 0.15, -0.98)).normalized()
    targets = []
    for side, h in hands.items():
        if not h.get("no_contact"):
            # Slide the hand along its palm normal until the palm rests on the gun.
            p = Vector(h["palm"]).normalized()
            g = Vector(h["grip"])
            hit = bvh.ray_cast(g - p * 0.10, p, 0.25)
            if hit[0] is not None:
                h["grip"] = hit[0] - p * PALM_GAP
        _natural_arm(rig, side, h)
        # Shoulder: move the clavicle so the upper arm starts where asked (body is discarded).
        clav = rig.pose.bones["clavicle_" + side]
        delta = Vector(h["shoulder"]) - rig.pose.bones["upperarm_" + side].head
        clav.matrix = Matrix.Translation(delta) @ clav.matrix
        bpy.context.view_layer.update()
        f, p = Vector(h["fingers"]).normalized(), Vector(h["palm"]).normalized()
        wrist = Vector(h["grip"]) - f * 0.075 - p * PALM_HALF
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
        # Use the forearm the IK actually solved, not the one we hoped for.
        along = (chain[1].tail - chain[1].head).normalized()
        f = Vector(h["fingers"]).normalized()
        ang = along.angle(f)
        limit = math.radians(WRIST_BEND)
        # The AK hand has to turn onto the pistol grip. Clamping it to the forearm
        # leaves the palm on the trigger guard.
        if h.get("fit") == "ak47":
            ang = 0.0
        if ang > limit:
            axis = along.cross(f)
            f = along if axis.length < 1e-6 else (Matrix.Rotation(limit, 3, axis) @ along).normalized()
            h["fingers"] = f
            palm = Vector(h["palm"]) - f * Vector(h["palm"]).dot(f)
            h["palm"] = (palm if palm.length > 1e-6 else Vector((0.0, 0.0, 1.0))).normalized()
        _orient(rig, side, Vector(h["fingers"]), Vector(h["palm"]))
        # Forearm roll (pronation/supination) takes the hand's twist, so the wrist does not wring.
        fa, hb = rig.pose.bones["lowerarm_" + side], rig.pose.bones["hand_" + side]
        q = (fa.matrix.to_3x3().inverted() @ hb.matrix.to_3x3()).to_quaternion()
        twist = 2.0 * math.atan2(q.y, q.w)
        fa.matrix = fa.matrix @ Matrix.Rotation(twist, 4, 'Y')
        bpy.context.view_layer.update()
        _orient(rig, side, Vector(h["fingers"]), Vector(h["palm"]))
        touch = (
            _with_hand(bvh, tris_v, tris_f, mesh, "r", include_weapon=False)
            if h.get("wrap_hand")
            else bvh
        )
        aimed = (h.get("finger_targets") or {}).get(side)
        if aimed and side == "r" and h.get("fit") == "ak47" and part_boxes:
            aimed = dict(aimed)
            aimed.update(_ak_right_from_knuckles(rig, part_boxes))
        if h.get("no_contact"):
            _fist_fingers(rig, side, Vector(h["palm"]).normalized())
        elif aimed:
            _ik_fingers(rig, side, aimed, bvh, Vector(h["palm"]))
        else:
            trigger = h.get("trigger", side == "r")
            finger_gaps = h.get("finger_gaps", {})
            for finger in FINGERS:
                _grip_fingers(rig, side, touch, Vector(h["palm"]).normalized(), hand_spec,
                              trigger_finger=trigger and finger == "index",
                              only_finger=finger, target_gap=finger_gaps.get(finger, 0.0015))
            contact_targets = _surface_contact_targets(rig, side, touch, hand_spec, finger_gaps)
            contact_surfaces = {finger: touch for finger in contact_targets}
            if contact_targets:
                _ik_fingers(rig, side, contact_targets, touch, Vector(h["palm"]), fallback_on_miss=True)
                _correct_fingertip_penetrations(
                    rig, side, touch, hand_spec, Vector(h["palm"]), finger_gaps
                )
            for finger in FINGERS:
                if finger not in contact_targets:
                    _grip_fingers(rig, side, touch, Vector(h["palm"]).normalized(), hand_spec,
                                  trigger_finger=trigger and finger == "index",
                                  only_finger=finger, target_gap=finger_gaps.get(finger, 0.0015))
            _report_fingertip_gaps(rig, side, touch, hand_spec, contact_surfaces)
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
    # The cut leaves small loose MPFB scraps near the wrists; they poke through the new hand.
    seen = set()
    scraps = []
    for v in bm.verts:
        if v in seen:
            continue
        isl, stack = [], [v]
        seen.add(v)
        while stack:
            x = stack.pop()
            isl.append(x)
            for e in x.link_edges:
                y = e.other_vert(x)
                if y not in seen:
                    seen.add(y)
                    stack.append(y)
        if len(isl) < 300 and any((isl[0].co - w).length < 0.3 for w, _ in planes):
            scraps += isl
    bmesh.ops.delete(bm, geom=scraps, context='VERTS')
    print(f"own_hands: removed {len(scraps)} loose scrap verts near the wrists")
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
    # Glove past a flat plane 1 cm up the forearm from each wrist (a straight cuff line).
    cuffs = []
    for side in ("r", "l"):
        wrist = rig.matrix_world @ rig.data.bones[f"hand_{side}"].head_local
        elbow = rig.matrix_world @ rig.data.bones[f"lowerarm_{side}"].head_local
        d = (wrist - elbow).normalized()
        cuffs.append((wrist - d * (WRIST_CUT + 0.006), d))  # everything past the cut is our hand: glove
    for poly in mesh.data.polygons:
        c = mesh.matrix_world @ poly.center
        poly.material_index = 1 if any((c - w).dot(d) > 0 and (c - w).length < 0.3 for w, d in cuffs) else 0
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
