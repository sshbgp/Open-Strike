"""Exterior shell of an AK-47 Type 3 for the live Blender session.

Side profile is measured off the public-domain photo
File:AK-47_assault_rifle.jpg (Ickybicky), scaled to the published 880 mm.
The Type 2 side photo (CC BY-SA 4.0, User:Nemo5576) and the Type 3
museum photo (CC BY-SA 4.0, Vitaly V. Kuzmin) are shape checks only.
No imported mesh. Barrel -X, bore Z = 0, rifle right +Y, grip at X = 0.
The bolt object is only the charging handle you can see.
"""
import math
import os

import bmesh
import bpy
from mathutils import Vector

# Metres from the butt plate. Grip centre sits on X = 0.
GRIP = 0.285
OAL = 0.880
SIGHT = 0.378
NOTCH = 0.478  # rear-sight notch; front post is NOTCH + SIGHT


def X(station):
    return GRIP - station


def finish(bm, name, material, smooth=True):
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    ob["os_ak"] = 1
    if material:
        me.materials.append(material)
    for poly in me.polygons:
        poly.use_smooth = smooth
    return ob


def micro_bevel(bm, offset=0.0012, segments=2):
    """Round a real edge. Wood wants about 2.5 mm; steel about 1.2 mm."""
    bm.normal_update()
    bm.edges.ensure_lookup_table()
    edges = []
    for edge in bm.edges:
        if len(edge.link_faces) == 2 and edge.calc_face_angle(0.0) > math.radians(40):
            edges.append(edge)
    if edges:
        bmesh.ops.bevel(
            bm, geom=edges, offset=offset, segments=segments, profile=0.7,
            affect="EDGES", clamp_overlap=False,
        )


def bevel_object(ob, offset, segments=2):
    bm = bmesh.new()
    bm.from_mesh(ob.data)
    micro_bevel(bm, offset, segments)
    bm.to_mesh(ob.data)
    bm.free()
    for poly in ob.data.polygons:
        poly.use_smooth = True


def add_box(bm, x0, x1, y0, y1, z0, z1):
    coords = [
        (x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
        (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1),
    ]
    verts = [bm.verts.new(c) for c in coords]
    for face in (
        (0, 1, 2, 3), (4, 7, 6, 5), (0, 4, 5, 1),
        (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0),
    ):
        bm.faces.new([verts[i] for i in face])


def extrude_profile(pts, y0, y1):
    bm = bmesh.new()
    verts = [bm.verts.new((x, y0, z)) for x, z in pts]
    bm.faces.new(verts)
    made = bmesh.ops.extrude_face_region(bm, geom=list(bm.faces))
    for item in made["geom"]:
        if isinstance(item, bmesh.types.BMVert):
            item.co.y = y1
    return bm


def pinch(bm, station_a, station_b, half_a, half_b):
    for vert in bm.verts:
        station = GRIP - vert.co.x
        if station_b == station_a:
            half = half_a
        else:
            t = (station - station_a) / (station_b - station_a)
            t = max(0.0, min(1.0, t))
            half = half_a + (half_b - half_a) * t
        vert.co.y = math.copysign(half, vert.co.y if abs(vert.co.y) > 1e-8 else 1.0)


def cylinder_x(x0, x1, y, z, r0, r1, segments):
    bm = bmesh.new()
    bmesh.ops.create_cone(
        bm, cap_ends=True, segments=segments,
        radius1=r0, radius2=r1, depth=abs(x1 - x0),
    )
    for vert in bm.verts:
        vx, vy, vz = vert.co
        vert.co = Vector((vz + (x0 + x1) * 0.5, vy + y, -vx + z))
    return bm


def sweep(centers, cross, rib=0.0):
    """centers are (x, z). cross is (y, along-normal) around each centre."""
    bm = bmesh.new()
    rings = []
    count = len(centers)
    for index, (x, z) in enumerate(centers):
        if index == 0:
            tangent = Vector((centers[1][0] - x, 0.0, centers[1][1] - z))
        elif index == count - 1:
            tangent = Vector((x - centers[-2][0], 0.0, z - centers[-2][1]))
        else:
            tangent = Vector((
                centers[index + 1][0] - centers[index - 1][0], 0.0,
                centers[index + 1][1] - centers[index - 1][1],
            ))
        tangent.normalize()
        normal = Vector((-tangent.z, 0.0, tangent.x))
        ring = []
        widen = 1.0 + (rib if index % 2 == 0 else 0.0)
        for y, along in cross:
            co = Vector((x, y * widen, z)) + normal * along
            ring.append(bm.verts.new(co))
        rings.append(ring)
    sides = len(cross)
    for i in range(count - 1):
        for j in range(sides):
            j2 = (j + 1) % sides
            bm.faces.new((rings[i][j], rings[i][j2], rings[i + 1][j2], rings[i + 1][j]))
    bm.faces.new(rings[0])
    bm.faces.new(list(reversed(rings[-1])))
    return bm


def rounded_rect(half_y, half_n, corner=0.004):
    corner = min(corner, half_y * 0.9, half_n * 0.9)
    inset_y = half_y - corner
    inset_n = half_n - corner
    return (
        (inset_y, half_n), (half_y, inset_n),
        (half_y, -inset_n), (inset_y, -half_n),
        (-inset_y, -half_n), (-half_y, -inset_n),
        (-half_y, inset_n), (-inset_y, half_n),
    )


def join_bmesh(host, extra):
    copied = {}
    for vert in extra.verts:
        copied[vert] = host.verts.new(vert.co)
    for face in extra.faces:
        host.faces.new([copied[vert] for vert in face.verts])
    extra.free()


def rounded_loop(half_y, half_z, radius, segs=4):
    """Rounded rectangle in the local YZ plane. Corner radius is a real millimetre radius."""
    radius = min(radius, half_y * 0.85, half_z * 0.85)
    pts = []
    corners = (
        (half_y - radius, half_z - radius, 0.0),
        (-(half_y - radius), half_z - radius, math.pi / 2),
        (-(half_y - radius), -(half_z - radius), math.pi),
        (half_y - radius, -(half_z - radius), 3 * math.pi / 2),
    )
    for cy, cz, a0 in corners:
        for step in range(segs):
            ang = a0 + (math.pi / 2) * step / segs
            pts.append((cy + radius * math.cos(ang), cz + radius * math.sin(ang)))
    return pts


def loft(sections):
    """sections: (x, z_center, [(y, local_z), ...]) with the same point count."""
    bm = bmesh.new()
    rings = []
    for x, zc, pts in sections:
        rings.append([bm.verts.new((x, y, zc + z)) for y, z in pts])
    count = len(rings[0])
    for i in range(len(rings) - 1):
        for j in range(count):
            j2 = (j + 1) % count
            bm.faces.new((rings[i][j], rings[i][j2], rings[i + 1][j2], rings[i + 1][j]))
    bm.faces.new(list(reversed(rings[0])))
    bm.faces.new(rings[-1])
    return bm


def arch_loop(half_y, rise, segs=8):
    """Flat bottom, round top. Local Z is up from the flat."""
    pts = [(half_y, 0.0)]
    for step in range(1, segs):
        ang = math.pi * step / segs
        pts.append((half_y * math.cos(ang), rise * math.sin(ang)))
    pts.append((-half_y, 0.0))
    return pts


def ring(center, axis, radius, tube, major=12, minor=6):
    bm = bmesh.new()
    ax = axis.normalized()
    helper = Vector((0.0, 0.0, 1.0)) if abs(ax.z) < 0.85 else Vector((1.0, 0.0, 0.0))
    side = ax.cross(helper).normalized()
    up = side.cross(ax).normalized()
    rings = []
    for i in range(major):
        ang = 2 * math.pi * i / major
        radial = side * math.cos(ang) + up * math.sin(ang)
        centre = center + radial * radius
        loop = []
        for j in range(minor):
            bang = 2 * math.pi * j / minor
            loop.append(bm.verts.new(centre + radial * math.cos(bang) * tube + ax * math.sin(bang) * tube))
        rings.append(loop)
    for i in range(major):
        i2 = (i + 1) % major
        for j in range(minor):
            j2 = (j + 1) % minor
            bm.faces.new((rings[i][j], rings[i2][j], rings[i2][j2], rings[i][j2]))
    return bm


def make_material(name, color, metallic, rough):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (*color, 1.0)
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = rough
    mat.diffuse_color = (*color, 1.0)
    return mat


def clear_previous():
    old = {
        "barrel", "bolt", "charging_handle", "front_sight", "gas_block", "grip",
        "lower_handguard", "magazine", "muzzle_brake", "muzzle_nut", "rear_sight",
        "receiver", "selector", "stock", "top_cover", "trigger_guard", "trigger",
        "upper_handguard", "buttplate", "cleaning_rod", "gas_tube", "ak_side_cam",
        "ak_quarter_cam",
    }
    for ob in list(bpy.data.objects):
        if ob.get("os_ak") or ob.name in old or ob.name.endswith("_e"):
            bpy.data.objects.remove(ob, do_unlink=True)


def build():
    clear_previous()
    steel = make_material("ak_steel", (0.045, 0.050, 0.055), 1.0, 0.34)
    wood = make_material("ak_wood", (0.28, 0.09, 0.035), 0.0, 0.52)
    mag = make_material("ak_mag", (0.012, 0.012, 0.013), 0.9, 0.42)

    # Stock. Each station is (distance from butt, top, bottom, half-width).
    # Tops and bottoms are the public-domain Type 3 photo, scaled to 880 mm.
    stock_rows = (
        (0.000, -0.020, -0.114, 0.022),
        (0.035, -0.018, -0.108, 0.022),
        (0.080, -0.014, -0.096, 0.020),
        (0.130, -0.011, -0.078, 0.018),
        (0.180, -0.008, -0.062, 0.016),
        (0.220, -0.002, -0.050, 0.015),
        (0.248, 0.000, -0.040, 0.014),
    )
    stock_sections = []
    for station, top, bot, half_w in stock_rows:
        half_h = (top - bot) * 0.5
        stock_sections.append((
            X(station), (top + bot) * 0.5,
            rounded_loop(half_w, half_h, min(half_w, half_h) * 0.42, 4),
        ))
    finish(loft(stock_sections), "stock", wood)

    plate_sections = []
    for station, top, bot, half_w in ((-0.004, -0.018, -0.118, 0.023), (0.007, -0.018, -0.116, 0.023)):
        half_h = (top - bot) * 0.5
        plate_sections.append((
            X(station), (top + bot) * 0.5,
            rounded_loop(half_w, half_h, 0.004, 3),
        ))
    finish(loft(plate_sections), "buttplate", steel)
    # Type 3 moved the rear sling swivel onto the left side of the stock.
    swivel = ring(Vector((X(0.045), -0.026, -0.102)), Vector((0, 1, 0)), 0.008, 0.0016)
    finish(swivel, "sling_rear", steel)

    recv = bmesh.new()
    add_box(recv, X(0.502), X(0.236), -0.019, 0.019, -0.040, 0.028)
    add_box(recv, X(0.472), X(0.388), -0.015, 0.015, -0.054, -0.032)
    x_edges = [e for e in recv.edges if abs(e.verts[0].co.x - e.verts[1].co.x) > 0.04]
    bmesh.ops.subdivide_edges(recv, edges=x_edges, cuts=8)
    z_edges = [e for e in recv.edges if abs(e.verts[0].co.z - e.verts[1].co.z) > 0.02]
    bmesh.ops.subdivide_edges(recv, edges=z_edges, cuts=4)
    recv.normal_update()
    recv.faces.ensure_lookup_table()
    for sign in (1.0, -1.0):
        pocket = []
        for face in recv.faces:
            if face.normal.y * sign < 0.6:
                continue
            centre = face.calc_center_median()
            station = GRIP - centre.x
            if not (0.300 < station < 0.455):
                continue
            along = (station - 0.300) / 0.155
            if -0.008 + along * 0.014 < centre.z < 0.006 + along * 0.016:
                pocket.append(face)
        if len(pocket) >= 2:
            bmesh.ops.inset_region(
                recv, faces=pocket, thickness=0.0014, depth=-0.0024, use_even_offset=True,
            )
    micro_bevel(recv, 0.0010, 2)
    finish(recv, "receiver", steel)

    cover_sections = []
    for station, rise, half_w in (
        (0.250, 0.007, 0.0155), (0.330, 0.013, 0.0165),
        (0.410, 0.014, 0.0165), (0.470, 0.010, 0.0155), (0.492, 0.005, 0.015),
    ):
        cover_sections.append((X(station), 0.027, arch_loop(half_w, rise, 8)))
    finish(loft(cover_sections), "top_cover", steel)
    finish(cylinder_x(X(0.262), X(0.248), 0.0, 0.036, 0.0045, 0.0045, 10), "cover_button", steel)

    sight = bmesh.new()
    add_box(sight, X(0.520), X(0.456), -0.008, 0.008, 0.008, 0.040)
    add_box(sight, X(0.514), X(0.466), -0.012, -0.006, 0.026, 0.052)
    add_box(sight, X(0.514), X(0.466), 0.006, 0.012, 0.026, 0.052)
    add_box(sight, X(0.510), X(0.474), -0.012, 0.012, 0.044, 0.052)
    add_box(sight, X(0.502), X(0.484), -0.0018, 0.0018, 0.034, 0.049)
    micro_bevel(sight, 0.0007, 2)
    finish(sight, "rear_sight", steel)

    tube = cylinder_x(X(0.508), X(0.690), 0.0, 0.018, 0.0072, 0.0072, 14)
    finish(tube, "gas_tube", steel)

    upper_sections = []
    for station, half_w, rise in (
        (0.522, 0.015, 0.018), (0.590, 0.0165, 0.022),
        (0.650, 0.0155, 0.020), (0.666, 0.014, 0.016),
    ):
        upper_sections.append((X(station), 0.020, arch_loop(half_w, rise, 8)))
    finish(loft(upper_sections), "upper_handguard", wood)
    finish(cylinder_x(X(0.524), X(0.508), 0.0, 0.028, 0.0175, 0.0175, 16), "ferrule_rear", steel)
    finish(cylinder_x(X(0.678), X(0.662), 0.0, 0.026, 0.0165, 0.0165, 16), "ferrule_front", steel)

    lower_sections = []
    for station, half_w, half_h in (
        (0.508, 0.017, 0.009), (0.580, 0.023, 0.012),
        (0.650, 0.020, 0.011), (0.670, 0.016, 0.008),
    ):
        lower_sections.append((
            X(station), -0.009 - half_h,
            rounded_loop(half_w, half_h, min(half_w, half_h) * 0.6, 4),
        ))
    finish(loft(lower_sections), "lower_handguard", wood)

    gas = cylinder_x(X(0.734), X(0.666), 0.0, 0.0, 0.0132, 0.0132, 16)
    hump = bmesh.new()
    add_box(hump, X(0.726), X(0.678), -0.007, 0.007, 0.004, 0.030)
    join_bmesh(gas, hump)
    micro_bevel(gas, 0.0008, 2)
    finish(gas, "gas_block", steel)
    finish(ring(Vector((X(0.705), -0.015, -0.012)), Vector((1, 0, 0)), 0.007, 0.0015), "sling_front", steel)

    barrel = cylinder_x(X(0.490), X(0.862), 0.0, 0.0, 0.0105, 0.0074, 16)
    finish(barrel, "barrel", steel)

    front = bmesh.new()
    add_box(front, X(0.872), X(0.828), -0.008, 0.008, -0.010, 0.012)
    add_box(front, X(0.866), X(0.836), -0.011, -0.006, 0.002, 0.050)
    add_box(front, X(0.866), X(0.836), 0.006, 0.011, 0.002, 0.050)
    add_box(front, X(0.862), X(0.840), -0.011, 0.011, 0.040, 0.052)
    add_box(front, X(0.856), X(0.846), -0.0014, 0.0014, 0.008, 0.040)
    micro_bevel(front, 0.0010, 2)
    finish(front, "front_sight", steel, smooth=False)

    nut = cylinder_x(X(0.880), X(0.862), 0.0, 0.0, 0.0090, 0.0090, 6)
    finish(nut, "muzzle_nut", steel, smooth=False)

    grip = extrude_profile([
        (X(0.334), -0.026),
        (X(0.252), -0.024),
        (X(0.246), -0.055),
        (X(0.258), -0.100),
        (X(0.278), -0.142),
        (X(0.310), -0.148),
        (X(0.328), -0.110),
        (X(0.338), -0.060),
    ], -0.017, 0.017)
    micro_bevel(grip, 0.005, 3)
    finish(grip, "grip", wood)

    guard = extrude_profile([
        (X(0.365), -0.018),
        (X(0.430), -0.018),
        (X(0.436), -0.028),
        (X(0.428), -0.046),
        (X(0.370), -0.046),
        (X(0.358), -0.030),
    ], -0.004, 0.004)
    # Hollow the loop so it reads as a guard, not a block.
    inner = extrude_profile([
        (X(0.372), -0.022),
        (X(0.422), -0.022),
        (X(0.424), -0.040),
        (X(0.374), -0.040),
    ], -0.006, 0.006)
    guard_ob = finish(guard, "trigger_guard", steel, smooth=False)
    inner_ob = finish(inner, "trigger_guard_cut", None, smooth=False)
    mod = guard_ob.modifiers.new("hole", "BOOLEAN")
    mod.operation = "DIFFERENCE"
    mod.solver = "EXACT"
    mod.object = inner_ob
    # Apply without an operator: works headless and from the bridge (no 3D view needed).
    evaluated = guard_ob.evaluated_get(bpy.context.evaluated_depsgraph_get())
    applied = bpy.data.meshes.new_from_object(evaluated)
    guard_ob.modifiers.clear()
    guard_ob.data = applied
    bpy.data.objects.remove(inner_ob, do_unlink=True)

    trig = extrude_profile([
        (X(0.392), -0.020),
        (X(0.402), -0.020),
        (X(0.406), -0.038),
        (X(0.398), -0.040),
    ], -0.0025, 0.0025)
    finish(trig, "trigger", steel, smooth=False)

    # Ribbed 30-round curve. Quadratic bezier, Z only falls, toe forward of the well.
    centers = []
    for i in range(22):
        t = i / 21
        station = (1 - t) ** 2 * 0.400 + 2 * (1 - t) * t * 0.495 + t ** 2 * 0.512
        z = (1 - t) ** 2 * (-0.018) + 2 * (1 - t) * t * (-0.115) + t ** 2 * (-0.205)
        centers.append((X(station), z))
    cross = rounded_rect(0.0126, 0.018, 0.004)
    mag_bm = sweep(centers, cross, rib=0.13)
    for vert in mag_bm.verts:
        if vert.co.z < -0.185:
            vert.co.y *= 1.12
    micro_bevel(mag_bm, 0.0009, 2)
    finish(mag_bm, "magazine", mag)

    # Charging handle, right side only. This is the moving exterior part.
    handle = cylinder_x(X(0.452), X(0.416), 0.022, 0.012, 0.0038, 0.0038, 8)
    puck = bmesh.new()
    bmesh.ops.create_cone(
        puck, cap_ends=True, segments=12, radius1=0.0072, radius2=0.0072, depth=0.012,
    )
    for vert in puck.verts:
        vx, vy, vz = vert.co
        vert.co = Vector((X(0.434) + vy, 0.030 + vz, 0.013 - vx))
    join_bmesh(handle, puck)
    finish(handle, "bolt", steel)

    # Type 3 selector: long lever, two thumb tabs, on the right.
    lever = extrude_profile([
        (X(0.292), -0.001),
        (X(0.308), 0.013),
        (X(0.328), 0.005),
        (X(0.385), 0.007),
        (X(0.398), 0.015),
        (X(0.416), 0.006),
        (X(0.456), 0.011),
        (X(0.460), 0.003),
        (X(0.294), 0.000),
    ], 0.0205, 0.0245)
    micro_bevel(lever, 0.0006, 2)
    finish(lever, "selector", steel)

    rod = cylinder_x(X(0.690), X(0.836), 0.0, -0.012, 0.0016, 0.0016, 8)
    head = cylinder_x(X(0.830), X(0.846), 0.0, -0.012, 0.0034, 0.0034, 8)
    join_bmesh(rod, head)
    finish(rod, "cleaning_rod", steel)
    add_reference()

    parts = [ob for ob in bpy.data.objects if ob.get("os_ak") and ob.type == "MESH"]
    xs, ys, zs = [], [], []
    tris = 0
    for ob in parts:
        tris += sum(len(p.vertices) - 2 for p in ob.data.polygons)
        for corner in ob.bound_box:
            world = ob.matrix_world @ Vector(corner)
            xs.append(world.x)
            ys.append(world.y)
            zs.append(world.z)
    return {
        "parts": sorted(ob.name for ob in parts),
        "tris": tris,
        "length_m": round(max(xs) - min(xs), 4),
        "height_m": round(max(zs) - min(zs), 4),
        "width_m": round(max(ys) - min(ys), 4),
    }


def add_reference():
    """Public-domain Type 3 photo, same 880 mm scale, sitting under the model."""
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    path = os.path.join(root, "assets_src", "references", "ak47", "ak47_type3_pd.jpg")
    image = bpy.data.images.load(path, check_existing=True)
    ob = bpy.data.objects.new("ak_ref", None)
    bpy.context.scene.collection.objects.link(ob)
    ob.empty_display_type = "IMAGE"
    ob.data = image
    ob.empty_display_size = 1.0
    ob.scale = (0.941, 0.347, 1.0)
    ob.rotation_euler = (math.radians(90), 0.0, 0.0)
    ob.location = (-0.156, 0.05, -0.50)
    ob["os_ak"] = 2
    ob.show_in_front = True


def frame_and_render(report):
    window = bpy.context.window
    area = next(a for a in window.screen.areas if a.type == "VIEW_3D")
    space = area.spaces.active
    space.shading.type = "SOLID"
    space.shading.color_type = "MATERIAL"
    region = next(r for r in area.regions if r.type == "WINDOW")
    for ob in bpy.data.objects:
        ob.select_set(bool(ob.get("os_ak") and ob.type == "MESH"))
    meshes = [ob for ob in bpy.data.objects if ob.get("os_ak") and ob.type == "MESH"]
    bpy.context.view_layer.objects.active = meshes[0]
    with bpy.context.temp_override(window=window, area=area, region=region):
        bpy.ops.view3d.view_axis(type="FRONT")
        bpy.ops.view3d.view_orbit(angle=0.7, type="ORBITLEFT")
        bpy.ops.view3d.view_orbit(angle=0.35, type="ORBITUP")
        bpy.ops.view3d.view_selected()

    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.render.resolution_x = 1400
    scene.render.resolution_y = 560
    scene.render.film_transparent = False
    scene.display.shading.light = "STUDIO"
    scene.display.shading.color_type = "MATERIAL"
    if scene.world is None:
        scene.world = bpy.data.worlds.new("ak_world")
    meshes = [ob for ob in bpy.data.objects if ob.get("os_ak") == 1 and ob.type == "MESH"]
    xs, zs = [], []
    for ob in meshes:
        for corner in ob.bound_box:
            world = ob.matrix_world @ Vector(corner)
            xs.append(world.x)
            zs.append(world.z)
    centre = Vector(((min(xs) + max(xs)) * 0.5, 0.0, (min(zs) + max(zs)) * 0.5))
    cam_data = bpy.data.cameras.new("ak_side_cam")
    cam_data.type = "ORTHO"
    cam_data.ortho_scale = 1.08
    cam = bpy.data.objects.new("ak_side_cam", cam_data)
    cam["os_ak"] = 1
    bpy.context.scene.collection.objects.link(cam)
    cam.location = centre + Vector((0.0, -1.8, 0.0))
    cam.rotation_euler = (math.radians(90), 0.0, 0.0)
    scene.camera = cam
    scene.render.filepath = r"C:\Users\siR\AppData\Local\Temp\ak_exterior_side.png"
    bpy.ops.render.render(write_still=True)

    quarter = bpy.data.cameras.new("ak_quarter_cam")
    quarter.type = "PERSP"
    quarter.lens = 85
    qob = bpy.data.objects.new("ak_quarter_cam", quarter)
    qob["os_ak"] = 1
    bpy.context.scene.collection.objects.link(qob)
    qob.location = centre + Vector((-0.55, 0.72, 0.28))
    qob.rotation_euler = (centre - qob.location).to_track_quat("-Z", "Y").to_euler()
    scene.camera = qob
    scene.render.resolution_x = 1100
    scene.render.resolution_y = 700
    scene.render.filepath = r"C:\Users\siR\AppData\Local\Temp\ak_exterior_quarter.png"
    bpy.ops.render.render(write_still=True)
    report["render"] = r"C:\Users\siR\AppData\Local\Temp\ak_exterior_side.png"
    return report


report = build()
# Drop the unused knob object if the puck was joined badly: hide nothing.
result = frame_and_render(report)
