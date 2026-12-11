"""Build a weapon .blend from a traced reference spec (assets_src/weapons/<id>.json).

The spec is authored by hand from a public reference photo or drawing at real scale:
  {
    "id": "m4a1s",
    "reference": "assets_src/references/m4a1_side_PD-USArmy.jpg",
    "scale": {"length_m": 0.838, "px_from": 30, "px_to": 1008},  # known length between two x pixels
    "origin_px": [375, 160],          # grip/trigger x and bore line y: becomes (0, 0)
    "muzzle": "right",                # side of the photo the muzzle points to
    "bevel_detail": {"micro_segments": 2, "design_segments": 6},  # optional, default hard-surface detail
    "parts": {
      "upper": {"profile": [[262,135], ...], "width": 0.029, "round": 0.0015, "mat": "metal"},
      "barrel": {"tube": [755, 960], "y": 158, "diameter": 0.0165, "mat": "metal"},
      "handguard": {..., "slots": {"x": [553, 721], "count": 7, "rows_y": [140, 180], "size": [0.02, 0.008]}},
      "rail": {..., "picatinny": true}
    }
  }
Profiles are side outlines (pixel coordinates), extruded to `width` metres across Y. `round` is
the edge rounding radius (design bevel); every part also gets a 0.6 mm micro bevel and custom
normals. Output: barrel -X, up +Z, origin at the grip, metres (the build_defaults convention).

Run inside Blender: build(spec_path, out_blend). Uses the hard-surface toolkit (bx_hardsurface).
"""
import json
import math
import os
import sys

import bmesh
import bpy
from mathutils import Vector

TOOLKIT = os.environ.get("OS_HS_TOOLKIT", r"C:\Users\siR\OpenStrikeBuild\skills")
if TOOLKIT not in sys.path:
    sys.path.append(TOOLKIT)
import bx_hardsurface as HS  # noqa: E402


def _mapper(spec):
    sc = spec["scale"]
    # tilt_deg: photo bore axis rises this much toward +px; pixels are rotated back so the gun is level.
    t = math.radians(spec.get("tilt_deg", 0.0))
    s = sc["length_m"] * math.cos(t) / abs(sc["px_to"] - sc["px_from"])
    ox, oy = spec["origin_px"]
    sign = -1.0 if spec.get("muzzle", "right") == "right" else 1.0  # muzzle must end up at -X
    c, n = math.cos(t), math.sin(t)
    zs = spec.get("z_scale", 1.0)  # undo perspective that shortened the length relative to the height

    def P(px, py):
        dx, dy = px - ox, oy - py
        return ((dx * c + dy * n) * s * sign, (-dx * n + dy * c) * s * zs)
    P.tilt = t
    return s, P


def _link(name, bm, col):
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(name, me)
    col.objects.link(ob)
    return ob


def _profile(name, pts, width, P, col, y=0.0):
    bm = bmesh.new()
    vs = [bm.verts.new((x, y - width / 2, z)) for x, z in (P(*p) for p in pts)]
    f = bm.faces.new(vs)
    r = bmesh.ops.extrude_face_region(bm, geom=[f])
    for v in (g for g in r["geom"] if isinstance(g, bmesh.types.BMVert)):
        v.co.y += width
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    return _link(name, bm, col)


def _tube(name, x0, x1, py, diameter, P, col, segments=32, diameter_end=None):
    bm = bmesh.new()
    k = math.tan(getattr(P, "tilt", 0.0)) * 0.5  # py is the axis height at the tube's middle
    (xa, za), (xb, zb) = P(x0, py + (x1 - x0) * k), P(x1, py - (x1 - x0) * k)
    z = (za + zb) / 2
    r1, r2 = diameter / 2, (diameter_end or diameter) / 2
    bmesh.ops.create_cone(bm, cap_ends=True, segments=segments, radius1=r1, radius2=r2,
                          depth=abs(xb - xa))
    ob = _link(name, bm, col)
    ob.location = ((xa + xb) / 2, 0, z)
    ob.rotation_euler = (0, math.radians(90), 0)
    HS.apply_scale(ob, rotation=True)
    return ob


def _picatinny(ob):
    """MIL-STD-1913 slots on a rail part: 5.23 mm wide at a 10.01 mm pitch, 3 mm deep."""
    bb = [ob.matrix_world @ Vector(c) for c in ob.bound_box]
    x0, x1 = min(v.x for v in bb), max(v.x for v in bb)
    zt = max(v.z for v in bb)
    w = max(v.y for v in bb) - min(v.y for v in bb)
    count = max(1, int((x1 - x0 - 0.006) / 0.01001))
    start = (x0 + x1) / 2 - (count - 1) * 0.01001 / 2
    for i in range(count):
        HS.make_cutter(ob, "BOX", size=(0.00523, w * 1.4, 0.006), location=(start + i * 0.01001, 0, zt),
                       name=f"{ob.name}_slot_{i}")


def _escaped(ob, margin=0.01):
    """Evaluated vertices outside the base mesh's box: a bevel that blew up on a tiny step."""
    lo = [min(v.co[i] for v in ob.data.vertices) - margin for i in range(3)]
    hi = [max(v.co[i] for v in ob.data.vertices) + margin for i in range(3)]
    me = ob.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
    bad = sum(1 for v in me.vertices if any(not (lo[i] <= v.co[i] <= hi[i]) for i in range(3)))
    ob.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh_clear()
    return bad


def _guard_bevels(ob):
    """Drop the design bevel, then every bevel, while the part has exploded vertices."""
    bpy.context.view_layer.update()
    for drop in ("design", "all"):
        bad = _escaped(ob)
        if not bad:
            return
        bevels = [m for m in ob.modifiers if m.type == 'BEVEL']
        doomed = [m for m in bevels if m.limit_method == 'WEIGHT'] if drop == "design" else bevels
        print(f"warning: {ob.name}: {bad} vertices escaped the part; removing {drop} bevel(s)")
        for m in doomed:
            ob.modifiers.remove(m)
        bpy.context.view_layer.update()


def build(spec_path, out_blend=None):
    with open(spec_path, encoding="utf-8") as f:
        spec = json.load(f)
    bpy.ops.wm.read_homefile(use_empty=True)
    col = bpy.context.scene.collection
    bevel_detail = spec.get("bevel_detail", {})
    micro_segments = max(1, int(bevel_detail.get("micro_segments", 2)))
    design_segments = max(1, int(bevel_detail.get("design_segments", 6)))
    s, P = _mapper(spec)
    made = {}
    for name, part in spec["parts"].items():
        if "profile" in part:
            ob = _profile(name, part["profile"], part["width"], P, col, part.get("y", 0.0))
            if part.get("taper"):  # [[px, width], [px, width]]: width changes linearly along the gun
                (pa, wa), (pb, wb) = part["taper"]
                xa, xb = P(pa, 0)[0], P(pb, 0)[0]
                yc = part.get("y", 0.0)
                for v in ob.data.vertices:
                    t = min(1.0, max(0.0, (v.co.x - xa) / (xb - xa)))
                    v.co.y = yc + (v.co.y - yc) * (wa + (wb - wa) * t) / part["width"]
        else:
            x0, x1 = part["tube"]
            ob = _tube(name, x0, x1, part["y"], part["diameter"], P, col, part.get("segments", 32),
                       part.get("diameter_end"))
        ob.data.name = name
        ob["os_material"] = part.get("mat", "metal")
        if part.get("rotate_deg"):  # small tilt about the part's own centre (magazines, grips)
            ob.rotation_euler.y += math.radians(part["rotate_deg"])
            HS.apply_scale(ob, rotation=True)
        made[name] = ob
        if part.get("mirror"):  # same part on the other side (ribs, levers seen on both faces)
            m = _profile(name + "_m", part["profile"], part["width"], P, col, -part.get("y", 0.0))
            m["os_material"] = ob["os_material"]
            made[name + "_m"] = m
        for i, (px, py, dpx) in enumerate(part.get("studs", [])):  # rivet / pin heads, both sides
            x, z = P(px, py)
            for side in (1, -1):
                bm = bmesh.new()
                bmesh.ops.create_cone(bm, cap_ends=True, segments=16, radius1=dpx * s / 2,
                                      radius2=dpx * s / 2 * 0.8, depth=0.0014)
                st = _link(f"{name}_stud_{i}_{'l' if side > 0 else 'r'}", bm, col)
                st.location = (x, part.get("y", 0.0) + side * (part["width"] / 2 + 0.0005), z)
                st.rotation_euler = (math.radians(-90 * side), 0, 0)
                HS.apply_scale(st, rotation=True)
                st["os_material"] = ob["os_material"]
    for name, part in spec["parts"].items():
        if name not in made:
            continue
        ob = made[name]
        if part.get("picatinny"):
            _picatinny(ob)
        slots = part.get("slots")
        if slots:
            xa, xb = slots["x"]
            n = slots["count"]
            for i in range(n):
                px = xa + (xb - xa) * (i / max(1, n - 1))
                for j, py in enumerate(slots["rows_y"]):
                    x, z = P(px, py)
                    HS.make_cutter(ob, "SLOT", size=(slots["size"][0], slots["size"][1], 0.2),
                                   location=(x, 0, z), rotation_deg=(90, 0, 0), name=f"{name}_slot_{i}_{j}")
        for k, cut in enumerate(part.get("cuts", [])):  # boxes in pixel space: [x0, y0, x1, y1, depth_m, side]
            x0, y0, x1, y1, depth, side = cut
            (ax, az), (bx, bz) = P(x0, y0), P(x1, y1)
            wy = (part.get("width", 0.03)) / 2
            HS.make_cutter(ob, "BOX", size=(abs(bx - ax), depth * 2, abs(bz - az)),
                           location=((ax + bx) / 2, side * wy, (az + bz) / 2), name=f"{name}_cut_{k}")
        rnd = part.get("round", 0.0)
        micro = part.get("micro", 0.0006)
        if rnd > 0 and "profile" in part:
            HS.set_edge_attr(ob, HS.find_edges(ob, min_angle=80), 1.0)
            HS.hard_surface_stack(ob, micro_width=micro, micro_segments=micro_segments,
                                  design_width=rnd, design_segments=design_segments)
        else:
            HS.hard_surface_stack(ob, micro_width=micro, micro_segments=micro_segments)
        _guard_bevels(ob)
    bpy.context.view_layer.update()
    depsgraph = bpy.context.evaluated_depsgraph_get()
    xs, zs = [], []
    for ob in col.objects:
        if ob.type != 'MESH' or ob.get("os_material") is None:
            continue
        evaluated = ob.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        try:
            for vertex in mesh.vertices:
                point = evaluated.matrix_world @ vertex.co
                xs.append(point.x)
                zs.append(point.z)
        finally:
            evaluated.to_mesh_clear()
    if not xs:
        raise ValueError(f"{spec['id']}: trace produced no renderable weapon geometry")
    length_m = max(xs) - min(xs)
    expected_m = spec.get("overall_length_m", spec["scale"]["length_m"])
    error = abs(length_m - expected_m) / expected_m
    if error > 0.01:
        raise ValueError(
            f"{spec['id']}: evaluated length {length_m:.4f} m differs from "
            f"the documented {expected_m:.4f} m by {error:.1%} (limit 1%)"
        )
    bpy.context.scene["os_weapon_id"] = spec["id"]
    bpy.context.scene["os_traced"] = True
    if out_blend:
        bpy.ops.wm.save_as_mainfile(filepath=out_blend)
    return {"id": spec["id"], "parts": len(made), "length_m": round(length_m, 3),
            "height_m": round(max(zs) - min(zs), 3)}
