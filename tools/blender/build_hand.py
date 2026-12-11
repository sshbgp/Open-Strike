"""Subdivision-ready gloved hands built on the viewmodel finger skeleton."""
import json
import math

import bmesh
import bpy
from mathutils import Vector


FINGERS = ("index", "middle", "ring", "pinky", "thumb")
FINGER_STATIONS = (0.0, 0.12, 0.88, 1.0)
NAIL_STATIONS = (0.28, 0.72)
RING_SEGMENTS = 6


def _points(spec, mirror=False):
    wx, wy = spec["wrist_px"]
    tx, ty = spec["middle_tip_px"]
    scale = spec["hand_length_m"] / math.hypot(tx - wx, ty - wy)

    def point(px):
        x = (px[0] - wx) * scale
        if mirror:
            x = -x
        return Vector((x, (wy - px[1]) * scale, 0.0))

    return point


def _weight(vertex, layer, groups, weights):
    total = sum(weights.values())
    if total <= 1e-8:
        raise ValueError("Hand surface vertex has no bone weights")
    for name, value in weights.items():
        if value > 1e-4:
            vertex[layer][groups[name]] = value / total


def _ring(
    bm,
    center,
    width_axis,
    depth_axis,
    width,
    depth,
    layer,
    groups,
    weights,
    raised_axis=None,
    raise_amount=0.0,
):
    ring = []
    for i in range(RING_SEGMENTS):
        angle = math.tau * i / RING_SEGMENTS
        c, s = math.cos(angle), math.sin(angle)
        c = math.copysign(abs(c) ** 0.88, c)
        s = math.copysign(abs(s) ** 0.88, s)
        radial = width_axis * (c * width) + depth_axis * (s * depth)
        if raised_axis is not None and raise_amount > 0.0:
            facing = max(0.0, radial.normalized().dot(Vector(raised_axis)))
            radial += Vector(raised_axis) * (raise_amount * facing**4)
        vert = bm.verts.new(Vector(center) + radial)
        _weight(vert, layer, groups, weights)
        ring.append(vert)
    return ring


def _bridge(bm, first, second):
    for i in range(len(first)):
        j = (i + 1) % len(first)
        bm.faces.new((first[i], first[j], second[j], second[i]))


def _cap(bm, ring, center, layer, groups, weights):
    point = bm.verts.new(Vector(center))
    _weight(point, layer, groups, weights)
    for i in range(len(ring)):
        bm.faces.new((point, ring[i], ring[(i + 1) % len(ring)]))


def _palm_normal(side, lateral, longitudinal):
    normal = lateral.cross(longitudinal) if side == "r" else longitudinal.cross(lateral)
    if normal.length < 1e-6:
        raise ValueError(f"Unable to orient {side} hand palm")
    return normal.normalized()


def _joint_weights(side, finger, segment, fraction):
    current = f"{finger}_{segment + 1:02d}_{side}"
    if segment == 0 and fraction < 0.12:
        t = fraction / 0.12
        return {f"hand_{side}": 1.0 - t, current: t}
    if segment > 0 and fraction < 0.12:
        t = fraction / 0.12
        return {
            f"{finger}_{segment:02d}_{side}": 1.0 - t,
            current: t,
        }
    if segment < 2 and fraction > 0.88:
        t = (fraction - 0.88) / 0.12
        return {current: 1.0 - t, f"{finger}_{segment + 2:02d}_{side}": t}
    return {current: 1.0}


def _finger_radius(base_radius, segment, fraction):
    segment_scale = (1.0, 0.96, 0.88)[segment]
    fraction = min(max(fraction, 0.0), 1.0)
    if fraction < 0.12:
        profile = 0.96 + 0.04 * fraction / 0.12
    elif fraction > 0.88:
        profile = 1.0 - 0.10 * (fraction - 0.88) / 0.12
    else:
        profile = 0.98 + 0.04 * math.sin(math.pi * (fraction - 0.12) / 0.76)
    return base_radius * segment_scale * profile


def _nail_ridge(fraction):
    start, end = FINGER_STATIONS[1], FINGER_STATIONS[-2]
    if not start < fraction < end:
        return 0.0
    along = (fraction - start) / (end - start)
    return 0.0007 * math.sin(math.pi * along) ** 0.6


def append_hand_surface(
    bm, layer, groups, side, spec, wrist, forearm, finger_paths, palm_normal=None
):
    """Append a weighted quad-ring palm, articulated fingers and fingertip panels."""
    wrist = Vector(wrist)
    forearm = Vector(forearm)
    knuckles = [Vector(finger_paths[name][0]) for name in FINGERS[:4]]
    knuckle = sum(knuckles, Vector()) / len(knuckles)
    longitudinal = knuckle - wrist
    if longitudinal.length < 0.02:
        raise ValueError(f"{side} hand skeleton has a degenerate palm")
    longitudinal.normalize()

    lateral = Vector(finger_paths["index"][0]) - Vector(finger_paths["pinky"][0])
    lateral -= longitudinal * lateral.dot(longitudinal)
    if lateral.length < 1e-6:
        raise ValueError(f"{side} hand skeleton has a degenerate knuckle row")
    lateral.normalize()
    normal = _palm_normal(side, lateral, longitudinal) if palm_normal is None else Vector(palm_normal)
    normal -= longitudinal * normal.dot(longitudinal)
    if normal.length < 1e-6:
        normal = _palm_normal(side, lateral, longitudinal)
    normal.normalize()
    lateral = longitudinal.cross(normal).normalized()
    dorsal = -normal

    lowerarm = f"lowerarm_{side}"
    hand = f"hand_{side}"
    fore = wrist - forearm
    if fore.length < 1e-6:
        fore = -longitudinal
    fore.normalize()

    palm_rings = []
    cuff = (
        (wrist - fore * 0.058, 0.031, 0.013, {lowerarm: 1.0}),
        (wrist - fore * 0.044, 0.032, 0.014, {lowerarm: 1.0}),
        (wrist - fore * 0.024, 0.034, 0.015, {lowerarm: 0.35, hand: 0.65}),
        (wrist - fore * 0.008, 0.035, 0.0155, {lowerarm: 0.1, hand: 0.9}),
        (wrist, 0.036, 0.016, {hand: 1.0}),
    )
    for center, width, depth, weights in cuff:
        palm_rings.append(
            _ring(bm, center, lateral, normal, width, depth, layer, groups, weights)
        )

    palm_profile = (
        (0.08, 0.037, 0.0155),
        (0.16, 0.040, 0.0165),
        (0.30, 0.043, 0.0180),
        (0.48, 0.045, 0.0185),
        (0.66, 0.045, 0.0175),
        (0.82, 0.044, 0.0160),
        (0.94, 0.042, 0.0145),
        (1.0, 0.040, 0.0135),
        (1.08, 0.037, 0.0125),
        (1.14, 0.033, 0.0115),
    )
    for along, width, depth in palm_profile:
        center = wrist.lerp(knuckle, along) + lateral * (0.0035 * math.sin(math.pi * along))
        palm_rings.append(
            _ring(bm, center, lateral, normal, width, depth, layer, groups, {hand: 1.0})
        )
    for a, b in zip(palm_rings, palm_rings[1:]):
        _bridge(bm, a, b)
    _cap(bm, palm_rings[0], wrist - fore * 0.058, layer, groups, {lowerarm: 1.0})
    _cap(bm, palm_rings[-1], knuckle + longitudinal * 0.014, layer, groups, {hand: 1.0})

    for finger in FINGERS:
        points = [Vector(p) for p in finger_paths[finger]]
        finger_spec = spec["fingers"][finger]
        base_radius = finger_spec["width_m"] * 0.5 + 0.0015
        previous = None
        previous_tangent = None
        for segment in range(3):
            head, tail = points[segment], points[segment + 1]
            tangent = tail - head
            if tangent.length < 0.004:
                raise ValueError(f"{side}.{finger} segment {segment + 1} is too short")
            tangent.normalize()
            width_axis = tangent.cross(normal)
            if width_axis.length < 1e-6:
                width_axis = lateral.copy()
            width_axis.normalize()
            depth_axis = width_axis.cross(tangent).normalized()
            fractions = FINGER_STATIONS if segment == 0 else FINGER_STATIONS[1:]
            if segment == 2:
                fractions = tuple(sorted(set(fractions + NAIL_STATIONS)))
            for fraction in fractions:
                center = head.lerp(tail, fraction)
                radius = _finger_radius(base_radius, segment, fraction)
                weights = _joint_weights(side, finger, segment, fraction)
                nail_height = _nail_ridge(fraction) if segment == 2 else 0.0
                ring = _ring(
                    bm,
                    center,
                    width_axis,
                    depth_axis,
                    radius,
                    radius * 0.82,
                    layer,
                    groups,
                    weights,
                    dorsal,
                    nail_height,
                )
                if previous is None:
                    _cap(
                        bm,
                        ring,
                        head - tangent * min(radius * 0.35, 0.004),
                        layer,
                        groups,
                        {hand: 1.0},
                    )
                else:
                    _bridge(bm, previous, ring)
                previous = ring
                previous_tangent = tangent

        tip_radius = _finger_radius(base_radius, 2, 1.0)
        end_ring = _ring(
            bm,
            points[3] + previous_tangent * (tip_radius * 0.18),
            width_axis,
            depth_axis,
            tip_radius * 0.82,
            tip_radius * 0.68,
            layer,
            groups,
            {f"{finger}_03_{side}": 1.0},
        )
        _bridge(bm, previous, end_ring)
        _cap(
            bm,
            end_ring,
            points[3] + previous_tangent * (tip_radius * 0.26),
            layer,
            groups,
            {f"{finger}_03_{side}": 1.0},
        )


def _finger_paths(rig, side):
    bones = rig.data.bones
    matrix = rig.matrix_world
    paths = {}
    for finger in FINGERS:
        chain = [bones[f"{finger}_{i:02d}_{side}"] for i in range(1, 4)]
        paths[finger] = [
            matrix @ chain[0].head_local,
            matrix @ chain[0].tail_local,
            matrix @ chain[1].tail_local,
            matrix @ chain[2].tail_local,
        ]
    return paths


def _subdivide(mesh):
    bpy.ops.object.select_all(action="DESELECT")
    mesh.select_set(True)
    bpy.context.view_layer.objects.active = mesh
    modifier = mesh.modifiers.new("Hand Catmull-Clark", "SUBSURF")
    modifier.subdivision_type = "CATMULL_CLARK"
    modifier.levels = 1
    modifier.render_levels = 1
    bpy.ops.object.modifier_apply(modifier=modifier.name)
    for polygon in mesh.data.polygons:
        polygon.use_smooth = True


def mesh_from_paths(side, spec, wrist, forearm, finger_paths, groups, name, palm_normal=None):
    """Create one hand mesh, preserving the caller's bone-group indices."""
    indices = sorted(groups.values())
    if indices != list(range(len(indices))):
        raise ValueError("Hand vertex-group indices must be contiguous from zero")
    bm = bmesh.new()
    layer = bm.verts.layers.deform.new()
    append_hand_surface(
        bm, layer, groups, side, spec, wrist, forearm, finger_paths, palm_normal
    )
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    non_manifold_edges = sum(not edge.is_manifold for edge in bm.edges)
    if non_manifold_edges:
        bm.free()
        raise ValueError(
            f"{side} hand surface has {non_manifold_edges} open or non-manifold edges"
        )
    mesh_data = bpy.data.meshes.new(name)
    bm.to_mesh(mesh_data)
    bm.free()
    mesh = bpy.data.objects.new(name, mesh_data)
    bpy.context.scene.collection.objects.link(mesh)
    for group_name, _ in sorted(groups.items(), key=lambda item: item[1]):
        mesh.vertex_groups.new(name=group_name)
    _subdivide(mesh)
    return mesh


def hand_on_bones(rig, side, spec, name=None):
    """Build a subdivision-refined glove on hand_<side> and its three-segment finger chains."""
    name = name or f"os_hand_{side}"
    bones = rig.data.bones
    wrist = rig.matrix_world @ bones[f"hand_{side}"].head_local
    forearm = rig.matrix_world @ bones[f"lowerarm_{side}"].head_local
    paths = _finger_paths(rig, side)
    group_names = [f"lowerarm_{side}", f"hand_{side}"]
    group_names.extend(f"{finger}_{i:02d}_{side}" for finger in FINGERS for i in range(1, 4))
    groups = {group: index for index, group in enumerate(group_names)}
    return mesh_from_paths(side, spec, wrist, forearm, paths, groups, name)


def build(json_path, name="hand_r"):
    """Build the standalone right-hand topology preview and its matching skeleton."""
    with open(json_path, encoding="utf-8") as source:
        spec = json.load(source)
    side = name.rsplit("_", 1)[-1] if name.rsplit("_", 1)[-1] in ("r", "l") else "r"
    point = _points(spec, mirror=side == "l")
    for obj in [obj for obj in bpy.data.objects if obj.name.startswith(name)]:
        bpy.data.objects.remove(obj, do_unlink=True)

    wrist = point(spec["wrist_px"])
    knuckle = sum(
        (point(spec["fingers"][finger]["base_px"]) for finger in FINGERS[:4]),
        Vector(),
    ) / 4
    lowerarm_head = wrist - Vector((0.0, 0.058, 0.0))
    arm_data = bpy.data.armatures.new(name + "_rig")
    rig = bpy.data.objects.new(name + "_rig", arm_data)
    bpy.context.scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")
    lowerarm = arm_data.edit_bones.new(f"lowerarm_{side}")
    lowerarm.head, lowerarm.tail = lowerarm_head, wrist
    hand = arm_data.edit_bones.new(f"hand_{side}")
    hand.head, hand.tail = wrist, knuckle
    hand.parent = lowerarm
    hand.use_connect = True
    for finger in FINGERS:
        finger_spec = spec["fingers"][finger]
        start = point(finger_spec["base_px"])
        end = point(finger_spec["tip_px"])
        scale = 1.0 if finger == "thumb" else spec.get("finger_scale", 1.0)
        end = start + (end - start) * scale
        ratios = finger_spec["segments"]
        total = sum(ratios)
        previous_point = start
        parent = hand
        for segment, ratio in enumerate(ratios, 1):
            next_point = (
                start
                + (end - start) * (sum(ratios[:segment]) / total)
            )
            bone = arm_data.edit_bones.new(f"{finger}_{segment:02d}_{side}")
            bone.head, bone.tail = previous_point, next_point
            bone.parent = parent
            bone.use_connect = parent is not hand
            previous_point, parent = next_point, bone
    bpy.ops.object.mode_set(mode="OBJECT")
    mesh = hand_on_bones(rig, side, spec, name)
    mesh.name = name
    return rig, mesh


def report(rig, mesh):
    vertices = [vertex.co for vertex in mesh.data.vertices]
    size = [max(vertex[i] for vertex in vertices) - min(vertex[i] for vertex in vertices) for i in range(3)]
    bm = bmesh.new()
    bm.from_mesh(mesh.data)
    boundary_edges = sum(not edge.is_manifold for edge in bm.edges)
    bm.free()
    return {
        "verts": len(vertices),
        "tris": sum(len(poly.vertices) - 2 for poly in mesh.data.polygons),
        "size_cm": [round(value * 100, 1) for value in size],
        "bones": len(rig.data.bones),
        "unweighted": sum(1 for vertex in mesh.data.vertices if not vertex.groups),
        "boundary_edges": boundary_edges,
    }
