"""Build an isolated Open-Strike art review from the shipped character and viewmodel rigs.

Run inside Blender 5.3 with build_review(repo_root, output_path). The active file's
existing scenes and their objects are preserved. The editable review can be saved separately.
"""

import math
from pathlib import Path

import bmesh
import bpy
from mathutils import Euler, Vector


def material(name, color, metallic=0.0, roughness=0.6, grain=None):
    item = bpy.data.materials.new(name)
    item.diffuse_color = (*color, 1)
    item.use_nodes = True
    nodes = item.node_tree.nodes
    links = item.node_tree.links
    bsdf = nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = (*color, 1)
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = roughness
    if grain is not None:
        stretch, scale, color_variation, bump_strength = grain
        coordinates = nodes.new("ShaderNodeTexCoord")
        vector = nodes.new("ShaderNodeVectorMath")
        vector.operation = "MULTIPLY"
        vector.inputs[1].default_value = stretch
        noise = nodes.new("ShaderNodeTexNoise")
        noise.inputs["Scale"].default_value = scale
        noise.inputs["Detail"].default_value = 2.0
        ramp = nodes.new("ShaderNodeValToRGB")
        for chip, brightness in zip(ramp.color_ramp.elements, (1 - color_variation, 1 + color_variation)):
            chip.color = (*(component * brightness for component in color), 1)
        bump = nodes.new("ShaderNodeBump")
        bump.inputs["Strength"].default_value = bump_strength
        bump.inputs["Distance"].default_value = 0.001
        links.new(coordinates.outputs["Object"], vector.inputs[0])
        links.new(vector.outputs["Vector"], noise.inputs["Vector"])
        links.new(noise.outputs["Fac"], ramp.inputs["Fac"])
        links.new(noise.outputs["Fac"], bump.inputs["Height"])
        links.new(ramp.outputs["Color"], bsdf.inputs["Base Color"])
        links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return item


def import_rig(scene, path, label):
    before = set(scene.objects)
    bpy.ops.import_scene.gltf(filepath=str(path))
    imported = set(scene.objects) - before
    group = bpy.data.collections.new(label)
    scene.collection.children.link(group)
    for obj in imported:
        for collection in list(obj.users_collection):
            collection.objects.unlink(obj)
        group.objects.link(obj)
    rig, = (obj for obj in imported if obj.type == "ARMATURE")
    return group, rig


def retain_faces(obj, predicate):
    mesh = bmesh.new()
    mesh.from_mesh(obj.data)
    mesh.verts.ensure_lookup_table()
    removed = [face for face in mesh.faces if not predicate(face)]
    bmesh.ops.delete(mesh, geom=removed, context="FACES")
    mesh.to_mesh(obj.data)
    mesh.free()


def refinish_viewmodel(group):
    # Appearance-only materials for Blender review. Runtime maps are baked separately.
    finishes = {
        "os_ak47_blued": material("review_blued_finish", (0.105, 0.125, 0.155), 0.82, 0.31,
                                  ((1, 1, 1), 420, 0.24, 0.13)),
        "os_ak47_steel_grey": material("review_steel_finish", (0.22, 0.235, 0.25), 0.86, 0.34,
                                      ((1, 4, 6), 280, 0.17, 0.10)),
        "os_ak47_wood": material("review_laminated_finish", (0.26, 0.105, 0.049), 0.03, 0.36,
                                ((18, 1.5, 28), 52, 0.58, 0.22)),
        "os_ak47_bakelite": material("review_phenolic_finish", (0.24, 0.082, 0.038), 0.0, 0.4,
                                    ((6, 12, 4), 130, 0.46, 0.14)),
        "os_arms_glove": material("review_glove", (0.055, 0.064, 0.074), 0.0, 0.73,
                                 ((1, 1, 1), 620, 0.25, 0.22)),
        "os_viewmodel_sleeve_ct": material("review_sleeve", (0.10, 0.16, 0.21), 0.0, 0.87,
                                          ((1, 1, 1), 740, 0.20, 0.18)),
    }
    for obj in group.objects:
        if obj.type != "MESH":
            continue
        slots = obj.data.materials
        if slots:
            retain_faces(obj, lambda face: (
                face.material_index >= len(slots) or slots[face.material_index] is None
                or "_sleeve_t" not in slots[face.material_index].name))
        for index, slot in enumerate(slots):
            if slot is None:
                continue
            key = slot.name.split(".")[0]
            if key in finishes:
                slots[index] = finishes[key]


def rig_clothing(scene, group, rig):
    cloth = material("review_operator_cloth", (0.085, 0.115, 0.105), roughness=0.88,
                     grain=((1, 1, 1), 600, 0.25, 0.17))
    shell = material("review_operator_shell", (0.16, 0.20, 0.17), roughness=0.60)
    dark = material("review_operator_trim", (0.047, 0.059, 0.068), roughness=0.75)
    glass = material("review_operator_visor", (0.069, 0.14, 0.165), 0.22, 0.23)
    accent = material("review_operator_marker", (0.51, 0.23, 0.077), roughness=0.62)
    for obj in group.objects:
        if obj.type == "MESH":
            def hand_face(face):
                return all(any(obj.vertex_groups[g.group].name.startswith(
                    ("hand_", "thumb_", "index_", "middle_", "ring_", "pinky_"))
                    and g.weight > 0.5 for g in obj.data.vertices[v.index].groups)
                    for v in face.verts)
            retain_faces(obj, hand_face)
            for slot in obj.material_slots:
                slot.material = dark

    def head(bone):
        return rig.matrix_world @ rig.data.bones[bone].head_local

    def bind(obj, weights, item):
        for collection in list(obj.users_collection):
            collection.objects.unlink(obj)
        group.objects.link(obj)
        obj.data.materials.append(item)
        matrix = obj.matrix_world.copy()
        obj.parent = rig
        obj.matrix_world = matrix
        deform = obj.modifiers.new("operator_deformation", "ARMATURE")
        deform.object = rig
        for bone, influences in weights.items():
            vg = obj.vertex_groups.new(name=bone)
            for indices, amount in influences:
                vg.add(indices, amount, "REPLACE")

    def solid(name, center, half_extents, bone, item, kind="box"):
        if kind == "round":
            bpy.ops.mesh.primitive_uv_sphere_add(segments=24, ring_count=12, location=center)
        else:
            bpy.ops.mesh.primitive_cube_add(size=2, location=center)
        obj = bpy.context.object
        obj.name = name
        obj.scale = half_extents
        bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
        if kind == "round":
            for face in obj.data.polygons:
                face.use_smooth = True
        else:
            bevel = obj.modifiers.new("edge_rounding", "BEVEL")
            bevel.width = min(half_extents) * 0.39
            bevel.segments = 3
        bind(obj, {bone: [(list(range(len(obj.data.vertices))), 1.0)]}, item)

    def garment(name, rings, item):
        sides = 16
        positions, faces, influences = [], [], {}
        for center, radii, weights in rings:
            ids = list(range(len(positions), len(positions) + sides))
            for side in range(sides):
                angle = side * math.tau / sides
                cosine = math.cos(angle)
                fore, aft, width = (radii[0], *radii) if len(radii) == 2 else radii
                positions.append((center.x + (fore if cosine >= 0 else aft) * cosine,
                                  center.y + width * math.sin(angle), center.z))
            for bone, weight in weights.items():
                influences.setdefault(bone, []).append((ids, weight))
        faces.append(tuple(reversed(range(sides))))
        for ring in range(len(rings) - 1):
            for side in range(sides):
                left = ring * sides + side
                right = ring * sides + (side + 1) % sides
                faces.append((left, right, right + sides, left + sides))
        faces.append(tuple(range(len(positions) - sides, len(positions))))
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(positions, [], faces)
        mesh.update()
        uv = mesh.uv_layers.new(name="UVMap")
        for face in mesh.polygons:
            face.use_smooth = len(face.vertices) == 4
            crosses_seam = any(v % sides == 0 for v in face.vertices) and any(
                v % sides == sides - 1 for v in face.vertices)
            for li in face.loop_indices:
                vertex = mesh.loops[li].vertex_index
                u = vertex % sides
                if len(face.vertices) == sides:
                    angle = u * math.tau / sides
                    center = (0.25, 0.77) if vertex < sides else (0.75, 0.77)
                    uv.data[li].uv = (center[0] + 0.21 * math.cos(angle),
                                      center[1] + 0.21 * math.sin(angle))
                else:
                    uv.data[li].uv = (1 if u == 0 and crosses_seam else u / sides,
                                      0.52 * (vertex // sides) / (len(rings) - 1))
        obj = bpy.data.objects.new(name, mesh)
        scene.collection.objects.link(obj)
        bind(obj, influences, item)

    def boot(side):
        bone = f"foot_{side}"
        ankle = head(bone)

        def ring(z, shift, front, back, width):
            return (Vector((ankle.x + shift, ankle.y, z)), (front, back, width), {bone: 1})

        # A low toe box, narrower heel and rising ankle give a distinct silhouette in profile.
        upper = [
            ring(0.023, 0.052, 0.113, 0.133, 0.057),
            ring(0.037, 0.049, 0.113, 0.124, 0.061),
            ring(0.061, 0.044, 0.111, 0.119, 0.059),
            ring(0.081, 0.025, 0.106, 0.096, 0.055),
            ring(0.118, -0.003, 0.072, 0.061, 0.050),
            ring(0.151, -0.003, 0.059, 0.054, 0.048),
        ]
        sole = [
            ring(0.004, 0.050, 0.107, 0.126, 0.055),
            ring(0.011, 0.050, 0.119, 0.134, 0.063),
            ring(0.027, 0.050, 0.120, 0.135, 0.063),
            ring(0.034, 0.050, 0.113, 0.130, 0.059),
        ]
        garment(f"operator_boot_upper_{side}", upper, cloth)
        garment(f"operator_boot_sole_{side}", sole, dark)

    garment("operator_field_jacket", [
        (Vector((0, 0, 0.895)), (0.095, 0.15), {"pelvis": 1}),
        (head("pelvis"), (0.110, 0.16), {"pelvis": 1}),
        (head("spine_01"), (0.102, 0.142), {"pelvis": 0.25, "spine_01": 0.75}),
        (head("spine_02"), (0.132, 0.17), {"spine_01": 0.25, "spine_02": 0.75}),
        (head("spine_03"), (0.137, 0.182), {"spine_02": 0.25, "spine_03": 0.75}),
        (Vector((0, 0, 1.445)), (0.089, 0.12), {"spine_03": 1}),
        (Vector((0, 0, 1.473)), (0.066, 0.083), {"spine_03": 1}),
    ], cloth)
    solid("operator_carrier", (0.111, 0, 1.308), (0.063, 0.148, 0.126), "spine_03", shell)
    solid("operator_carrier_back", (-0.112, 0, 1.31), (0.054, 0.144, 0.133), "spine_03", shell)
    solid("operator_belt", (0, 0, 0.957), (0.111, 0.166, 0.032), "pelvis", dark)
    solid("operator_neck", (0, 0, 1.52), (0.057, 0.062, 0.074), "neck_01", dark, "round")
    solid("operator_hood", (-0.012, 0, 1.672), (0.104, 0.098, 0.111), "head", shell, "round")
    solid("operator_face_wrap", (0.046, 0, 1.616), (0.077, 0.078, 0.061), "head", dark, "round")
    solid("operator_visor", (0.075, 0, 1.655), (0.041, 0.081, 0.028), "head", glass)
    for index in range(3):
        y = (index - 1) * 0.081
        solid(f"operator_pocket_{index + 1}", (0.172, y, 1.258),
              (0.035, 0.034, 0.066), "spine_03", cloth)
        solid(f"operator_pocket_flap_{index + 1}", (0.192, y, 1.3),
              (0.022, 0.035, 0.019), "spine_03", dark)
    for side, sign in (("l", 1), ("r", -1)):
        for top, middle, bottom, label, r in (
                ("upperarm", "lowerarm", "hand", "sleeve", (0.070, 0.052, 0.038)),
                ("thigh", "calf", "foot", "trouser", (0.088, 0.069, 0.052))):
            a, b, c = (f"{joint}_{side}" for joint in (top, middle, bottom))
            p, q, t = head(a), head(b), head(c)
            garment(f"operator_{label}_{side}", [
                (t, (r[2], r[2]), {b: 1}),
                (t.lerp(q, 0.30), (r[2] * 1.12, r[2] * 1.12), {b: 1}),
                (q.lerp(t, 0.20), (r[1], r[1]), {b: 1}),
                (q, (r[1], r[1]), {a: 0.5, b: 0.5}),
                (q.lerp(p, 0.25), (r[1] * 1.1, r[1] * 1.1), {a: 1}),
                (p, (r[0], r[0]), {a: 1}),
            ], cloth)
        boot(side)
        solid(f"operator_knee_panel_{side}", (0.086, 0.10 * sign, 0.511),
              (0.036, 0.054, 0.073), f"calf_{side}", shell)
        solid(f"operator_shoulder_{side}", (0, 0.213 * sign, 1.418),
              (0.075, 0.053, 0.065), f"upperarm_{side}", shell, "round")
        solid(f"operator_cuff_marker_{side}", (0.006, 0.229 * sign, 0.941),
              (0.027, 0.016, 0.032), f"lowerarm_{side}", accent)


def build_review(repo_root, output_path):
    if bpy.app.version < (5, 3, 0):
        raise RuntimeError("Blender 5.3.0 or newer is required")
    root = Path(repo_root)
    scene = bpy.data.scenes.new("Open-Strike Art Review")
    scene.unit_settings.system = "METRIC"
    scene.render.fps = 30
    scene.frame_start = 0
    bpy.context.window.scene = scene

    character, character_rig = import_rig(
        scene, root / "assets/models/characters/default.glb", "Operator Clothing Study")
    weapon, weapon_rig = import_rig(
        scene, root / "assets/models/viewmodels/ak47.glb", "AK-47 Materials and Grip")
    rig_clothing(scene, character, character_rig)
    refinish_viewmodel(weapon)
    for obj in weapon.objects:
        if obj.parent is None:
            obj.location.y -= 1.35
            obj.location.z += 1.15
    character_rig.show_in_front = False
    weapon_rig.show_in_front = False
    scene.frame_set(1)
    bpy.ops.object.select_all(action="DESELECT")
    for area in bpy.context.window.screen.areas:
        if area.type != "VIEW_3D":
            continue
        view = area.spaces.active
        view.shading.type = "SOLID"
        view.shading.color_type = "MATERIAL"
        view.shading.show_cavity = True
        view.overlay.show_overlays = False
        view.region_3d.view_perspective = "ORTHO"
        view.region_3d.view_rotation = Euler((math.radians(79), 0, math.radians(59))).to_quaternion()
        view.region_3d.view_location = (0, -0.46, 0.94)
        view.region_3d.view_distance = 3.0
    bpy.data.libraries.write(str(output_path), {scene}, fake_user=True, compress=True)
    return {"scene": scene.name, "objects": len(scene.objects), "source": str(output_path)}


def export_operator_candidate(repo_root, output_dir):
    """Run on a disposable Blender session that opened the review project."""
    import sys

    sys.path.insert(0, str(Path(repo_root) / "tools/blender"))
    import openstrike_addon

    group, = (collection for collection in bpy.context.scene.collection.children
              if collection.name.startswith("Operator Clothing Study"))
    rig, = (obj for obj in group.objects if obj.type == "ARMATURE")
    meshes = [obj for obj in group.objects if obj.type == "MESH"]
    bpy.ops.object.select_all(action="DESELECT")
    for obj in meshes:
        bpy.context.view_layer.objects.active = obj
        obj.select_set(True)
        for modifier in list(obj.modifiers):
            if modifier.type == "BEVEL":
                bpy.ops.object.modifier_apply(modifier=modifier.name)
    # Export one mesh and skin so each garment reaches the runtime's single-skin loader.
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.object.join()
    body = bpy.context.object
    body.name = "operator_candidate"
    triangulate = body.modifiers.new("export_triangles", "TRIANGULATE")
    bpy.ops.object.modifier_move_to_index(modifier=triangulate.name, index=0)
    bpy.ops.object.modifier_apply(modifier=triangulate.name)
    # Use the authored flat material factors for qualification. Procedural textures stay in the
    # editable scene until their UV bake and runtime material layers have been approved.
    for item in body.data.materials:
        if item is None or item.node_tree is None:
            continue
        shader = item.node_tree.nodes.get("Principled BSDF")
        if shader:
            for name in ("Base Color", "Normal"):
                for link in list(shader.inputs[name].links):
                    item.node_tree.links.remove(link)
    return openstrike_addon.export_glb([rig, body], "character", "operator_candidate", str(output_dir))
