"""Generate the original Open-Strike skinned viewmodel placeholder.

Run headless:
  blender.exe --background --python tools/blender/create_viewmodel.py

Output: assets/models/vm_knife.glb, vm_m9.glb, vm_ak47.glb
"""

import math
import os

import bpy
import mathutils
from mathutils import Quaternion


def clear_scene():
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.object.delete(use_global=False)
    for block in (
        bpy.data.meshes,
        bpy.data.armatures,
        bpy.data.materials,
        bpy.data.actions,
    ):
        for item in list(block):
            if item.users == 0:
                block.remove(item)


def make_material(name, color, metallic, roughness):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    shader = material.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Base Color"].default_value = (*color, 1.0)
    shader.inputs["Metallic"].default_value = metallic
    shader.inputs["Roughness"].default_value = roughness
    return material


def add_box(vertices, faces, material_indices, center, half, material_index):
    cx, cy, cz = center
    hx, hy, hz = half
    base = len(vertices)
    vertices.extend(
        [
            (cx - hx, cy - hy, cz - hz),
            (cx + hx, cy - hy, cz - hz),
            (cx + hx, cy + hy, cz - hz),
            (cx - hx, cy + hy, cz - hz),
            (cx - hx, cy - hy, cz + hz),
            (cx + hx, cy - hy, cz + hz),
            (cx + hx, cy + hy, cz + hz),
            (cx - hx, cy + hy, cz + hz),
        ]
    )
    box_faces = [
        (0, 3, 2, 1),
        (4, 5, 6, 7),
        (0, 1, 5, 4),
        (1, 2, 6, 5),
        (2, 3, 7, 6),
        (3, 0, 4, 7),
    ]
    for face in box_faces:
        faces.append(tuple(base + i for i in face))
        material_indices.append(material_index)


def build_mesh(include_knife=True):
    vertices = []
    faces = []
    material_indices = []

    rings = [0.0, -0.07, -0.14, -0.21, -0.28, -0.35]
    for z in rings:
        depth_from_base = -z
        width = 0.075 - depth_from_base * 0.06
        depth = 0.055 - depth_from_base * 0.03
        base = len(vertices)
        vertices.extend(
            [
                (-width, -depth, z),
                (width, -depth, z),
                (width, depth, z),
                (-width, depth, z),
            ]
        )
        if z < 0.0:
            for i in range(4):
                faces.append(
                    (base - 4 + i, base - 4 + (i + 1) % 4, base + (i + 1) % 4, base + i)
                )
                material_indices.append(0)
    faces.append((0, 1, 2, 3))
    material_indices.append(0)
    top = len(vertices) - 4
    faces.append((top, top + 3, top + 2, top + 1))
    material_indices.append(0)

    # Left arm / support hand. Mirrored toward the weapon so both arms are visible.
    for z in rings:
        depth_from_base = -z
        width = 0.065 - depth_from_base * 0.045
        depth = 0.050 - depth_from_base * 0.025
        center_x = -0.24 + depth_from_base * 0.08
        base = len(vertices)
        vertices.extend(
            [
                (center_x - width, -depth, z),
                (center_x + width, -depth, z),
                (center_x + width, depth, z),
                (center_x - width, depth, z),
            ]
        )
        if z < 0.0:
            for i in range(4):
                faces.append(
                    (base - 4 + i, base - 4 + (i + 1) % 4, base + (i + 1) % 4, base + i)
                )
                material_indices.append(0)
    add_box(
        vertices,
        faces,
        material_indices,
        (-0.10, -0.02, -0.40),
        (0.035, 0.03, 0.055),
        0,
    )

    if include_knife:
        add_box(
            vertices,
            faces,
            material_indices,
            (0.0, 0.0, -0.42),
            (0.018, 0.018, 0.06),
            1,
        )
        add_box(
            vertices,
            faces,
            material_indices,
            (0.0, 0.0, -0.535),
            (0.012, 0.006, 0.07),
            1,
        )
        add_box(
            vertices,
            faces,
            material_indices,
            (0.04, 0.0, -0.40),
            (0.005, 0.04, 0.012),
            1,
        )

    mesh = bpy.data.meshes.new("vm_arms")
    mesh.from_pydata(vertices, [], faces)
    mesh.update()
    obj = bpy.data.objects.new("vm_arms", mesh)
    bpy.context.collection.objects.link(obj)
    obj.data.materials.append(make_material("glove", (0.22, 0.16, 0.12), 0.0, 0.85))
    obj.data.materials.append(
        make_material("knife_metal", (0.55, 0.58, 0.62), 0.8, 0.3)
    )
    for polygon, material_index in zip(mesh.polygons, material_indices):
        polygon.material_index = material_index
    return obj


def build_armature():
    armature_data = bpy.data.armatures.new("vm_rig")
    armature = bpy.data.objects.new("vm_rig", armature_data)
    bpy.context.collection.objects.link(armature)
    bpy.context.view_layer.objects.active = armature
    bpy.ops.object.mode_set(mode="EDIT")
    root = armature_data.edit_bones.new("root")
    root.head = (0.0, 0.0, 0.0)
    root.tail = (0.0, 0.0, -0.14)
    forearm = armature_data.edit_bones.new("forearm")
    forearm.head = (0.0, 0.0, -0.14)
    forearm.tail = (0.0, 0.0, -0.32)
    forearm.parent = root
    forearm.use_connect = True
    hand = armature_data.edit_bones.new("hand")
    hand.head = (0.0, 0.0, -0.32)
    hand.tail = (0.0, 0.0, -0.46)
    hand.parent = forearm
    hand.use_connect = True
    bpy.ops.object.mode_set(mode="OBJECT")
    return armature


def assign_weights(obj, armature):
    groups = {
        name: obj.vertex_groups.new(name=name) for name in ("root", "forearm", "hand")
    }
    for vertex in obj.data.vertices:
        z = -vertex.co.z
        if z < 0.12:
            groups["root"].add([vertex.index], 1.0, "REPLACE")
        elif z < 0.22:
            blend = (z - 0.12) / 0.10
            groups["root"].add([vertex.index], 1.0 - blend, "REPLACE")
            groups["forearm"].add([vertex.index], blend, "REPLACE")
        elif z < 0.32:
            groups["forearm"].add([vertex.index], 1.0, "REPLACE")
        elif z < 0.40:
            blend = (z - 0.32) / 0.08
            groups["forearm"].add([vertex.index], 1.0 - blend, "REPLACE")
            groups["hand"].add([vertex.index], blend, "REPLACE")
        else:
            groups["hand"].add([vertex.index], 1.0, "REPLACE")
    modifier = obj.modifiers.new("Armature", "ARMATURE")
    modifier.object = armature
    obj.parent = armature


def key_pose(armature, action_name, frames):
    action = bpy.data.actions.new(action_name)
    action.use_fake_user = True
    armature.animation_data_create()
    armature.animation_data.action = action
    for bone_name, rotations in frames.items():
        bone = armature.pose.bones[bone_name]
        bone.rotation_mode = "QUATERNION"
        for frame, euler in rotations:
            bone.rotation_quaternion = Quaternion(
                (math.radians(euler[0]), math.radians(euler[1]), math.radians(euler[2]))
            )
            bone.keyframe_insert(data_path="rotation_quaternion", frame=frame)
    return action


def build_animations(armature):
    key_pose(
        armature,
        "idle",
        {
            "root": [(1, (0, 0, 0)), (30, (1.5, 0, 1.2)), (60, (0, 0, 0))],
            "forearm": [(1, (0, 0, 0)), (30, (-2.0, 0, 0)), (60, (0, 0, 0))],
        },
    )
    key_pose(
        armature,
        "fire",
        {
            "hand": [(1, (0, 0, 0)), (3, (-14, 0, 0)), (8, (5, 0, 0)), (12, (0, 0, 0))],
            "forearm": [
                (1, (0, 0, 0)),
                (3, (-8, 0, 0)),
                (8, (3, 0, 0)),
                (12, (0, 0, 0)),
            ],
        },
    )
    key_pose(
        armature,
        "reload",
        {
            "forearm": [
                (1, (0, 0, 0)),
                (18, (-35, 12, 0)),
                (35, (-35, 12, 0)),
                (52, (0, 0, 0)),
            ],
            "hand": [
                (1, (0, 0, 0)),
                (18, (-20, 0, 25)),
                (35, (-20, 0, 25)),
                (52, (0, 0, 0)),
            ],
        },
    )
    key_pose(
        armature,
        "walk",
        {
            "root": [
                (1, (0, 0, 0)),
                (12, (2.5, 0, -2)),
                (24, (0, 0, 0)),
                (36, (2.5, 0, 2)),
                (48, (0, 0, 0)),
            ],
            "forearm": [
                (1, (0, 0, 0)),
                (12, (-3, 0, 0)),
                (24, (0, 0, 0)),
                (36, (3, 0, 0)),
                (48, (0, 0, 0)),
            ],
        },
    )


def attach_weapon(mesh_obj, weapon_path, scale, center_z):
    bpy.ops.object.select_all(action="DESELECT")
    bpy.ops.import_scene.gltf(filepath=weapon_path)
    weapon_meshes = [o for o in bpy.context.selected_objects if o.type == "MESH"]
    if not weapon_meshes:
        raise RuntimeError("no mesh imported from " + weapon_path)

    bpy.context.view_layer.objects.active = weapon_meshes[0]
    for weapon in weapon_meshes:
        weapon.select_set(True)
    if len(weapon_meshes) > 1:
        bpy.ops.object.join()
    weapon = bpy.context.view_layer.objects.active
    bpy.ops.object.parent_clear(type="CLEAR_KEEP_TRANSFORM")
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    weapon.rotation_mode = "XYZ"
    weapon.rotation_euler[1] = math.radians(90.0)
    weapon.scale = (scale, scale, scale)
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)

    corners = [
        weapon.matrix_world @ mathutils.Vector(corner) for corner in weapon.bound_box
    ]
    center = sum(corners, mathutils.Vector((0.0, 0.0, 0.0))) / 8.0
    weapon.location.x -= center.x
    weapon.location.y -= center.y
    weapon.location.z += center_z - center.z
    bpy.ops.object.transform_apply(location=True, rotation=False, scale=False)

    hand_group = weapon.vertex_groups.new(name="root")
    hand_group.add([v.index for v in weapon.data.vertices], 1.0, "REPLACE")

    bpy.ops.object.select_all(action="DESELECT")
    weapon.select_set(True)
    mesh_obj.select_set(True)
    bpy.context.view_layer.objects.active = mesh_obj
    bpy.ops.object.join()


def main():
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    external = os.path.join(root, "assets", "models", "external")
    outputs = [
        ("vm_knife.glb", True, None, 1.0, 0.0),
        ("vm_m9.glb", False, os.path.join(external, "m9_bayonet_cc0.glb"), 0.11, -0.58),
        (
            "vm_ak47.glb",
            False,
            os.path.join(external, "ak47_quaternius_cc0.glb"),
            0.32,
            -0.50,
        ),
    ]

    for filename, include_knife, weapon_path, scale, center_z in outputs:
        clear_scene()
        mesh_obj = build_mesh(include_knife)
        armature = build_armature()
        assign_weights(mesh_obj, armature)
        if weapon_path is not None:
            attach_weapon(mesh_obj, weapon_path, scale, center_z)
        build_animations(armature)

        output = os.path.join(root, "assets", "models", filename)
        os.makedirs(os.path.dirname(output), exist_ok=True)
        bpy.ops.object.select_all(action="DESELECT")
        mesh_obj.select_set(True)
        armature.select_set(True)
        bpy.context.view_layer.objects.active = mesh_obj
        bpy.ops.export_scene.gltf(
            filepath=output,
            export_format="GLB",
            use_selection=True,
            export_animations=True,
            export_animation_mode="ACTIONS",
            export_force_sampling=True,
            export_apply=False,
            export_yup=True,
        )
        print("WROTE", output)


if __name__ == "__main__":
    main()
