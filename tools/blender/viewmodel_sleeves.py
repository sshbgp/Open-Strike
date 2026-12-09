import bmesh
import bpy
import math
from mathutils import Vector


def remove_shared_sleeve(mesh_object):
    sleeve_indices = {
        index
        for index, material in enumerate(mesh_object.data.materials)
        if material is not None and material.name.split(".")[0] == "os_arms_sleeve"
    }
    glove = next(
        (
            material
            for material in mesh_object.data.materials
            if material is not None and material.name.split(".")[0] == "os_arms_glove"
        ),
        None,
    )
    if not sleeve_indices or glove is None:
        raise RuntimeError(f"{mesh_object.name} is missing sleeve or glove materials")

    bm = bmesh.new()
    bm.from_mesh(mesh_object.data)
    faces = [face for face in bm.faces if face.material_index in sleeve_indices]
    if not faces:
        bm.free()
        raise RuntimeError(f"{mesh_object.name} has no sleeve faces")
    bmesh.ops.delete(bm, geom=faces, context="FACES")
    loose_edges = [edge for edge in bm.edges if not edge.link_faces]
    if loose_edges:
        bmesh.ops.delete(bm, geom=loose_edges, context="EDGES")
    loose_vertices = [vertex for vertex in bm.verts if not vertex.link_edges]
    if loose_vertices:
        bmesh.ops.delete(bm, geom=loose_vertices, context="VERTS")
    bm.to_mesh(mesh_object.data)
    bm.free()

    mesh_object.data.materials.clear()
    mesh_object.data.materials.append(glove)
    for polygon in mesh_object.data.polygons:
        polygon.material_index = 0
    mesh_object.data.update()


def _profile(team, bone):
    if bone.startswith("upperarm"):
        if team == "ct":
            return [(0.0, 0.050), (0.12, 0.052), (0.88, 0.047), (1.0, 0.044)]
        return [
            (0.0, 0.050),
            (0.32, 0.052),
            (0.36, 0.056),
            (0.42, 0.056),
            (0.46, 0.052),
            (0.88, 0.047),
            (1.0, 0.044),
        ]

    if team == "ct":
        return [
            (0.0, 0.044),
            (0.72, 0.038),
            (0.84, 0.034),
            (0.88, 0.038),
            (0.95, 0.038),
            (0.98, 0.034),
            (1.0, 0.032),
        ]
    return [
        (0.0, 0.044),
        (0.68, 0.038),
        (0.80, 0.034),
        (0.83, 0.040),
        (0.91, 0.040),
        (0.94, 0.036),
        (0.97, 0.040),
        (1.0, 0.036),
    ]


def _append_tube(vertices, faces, face_uvs, groups, bone, head, tail, profile):
    direction = tail - head
    if direction.length < 1e-5:
        return
    axis = direction.normalized()
    reference = Vector((0.0, 0.0, 1.0))
    if abs(axis.dot(reference)) > 0.95:
        reference = Vector((0.0, 1.0, 0.0))
    tangent = axis.cross(reference).normalized()
    bitangent = axis.cross(tangent).normalized()
    radial_segments = 16
    rings = []

    for t, radius in profile:
        center = head.lerp(tail, t)
        ring = []
        for segment in range(radial_segments):
            angle = 2.0 * math.pi * segment / radial_segments
            point = center + radius * (
                tangent * math.cos(angle) + bitangent * math.sin(angle)
            )
            ring.append(len(vertices))
            vertices.append(tuple(point))
            groups.setdefault(bone, []).append(ring[-1])
        rings.append(ring)

    for ring_index in range(len(rings) - 1):
        v0, v1 = profile[ring_index][0], profile[ring_index + 1][0]
        for segment in range(radial_segments):
            next_segment = (segment + 1) % radial_segments
            faces.append(
                (
                    rings[ring_index][segment],
                    rings[ring_index][next_segment],
                    rings[ring_index + 1][next_segment],
                    rings[ring_index + 1][segment],
                )
            )
            face_uvs.append(
                (
                    (segment / radial_segments, v0),
                    ((segment + 1) / radial_segments, v0),
                    ((segment + 1) / radial_segments, v1),
                    (segment / radial_segments, v1),
                )
            )

    faces.append(tuple(reversed(rings[0])))
    faces.append(tuple(rings[-1]))
    face_uvs.extend(
        [
            tuple(
                (
                    0.5 + 0.5 * math.cos(2.0 * math.pi * segment / radial_segments),
                    0.5 + 0.5 * math.sin(2.0 * math.pi * segment / radial_segments),
                )
                for segment in reversed(range(radial_segments))
            ),
            tuple(
                (
                    0.5 + 0.5 * math.cos(2.0 * math.pi * segment / radial_segments),
                    0.5 + 0.5 * math.sin(2.0 * math.pi * segment / radial_segments),
                )
                for segment in range(radial_segments)
            ),
        ]
    )


def _make_variant(team, rest, material):
    vertices = []
    faces = []
    face_uvs = []
    groups = {}
    for side in ("l", "r"):
        for bone in (f"upperarm_{side}", f"lowerarm_{side}"):
            head, tail = rest[bone]
            profile = _profile(team, bone)
            _append_tube(vertices, faces, face_uvs, groups, bone, head, tail, profile)

    mesh_data = bpy.data.meshes.new(f"viewmodel_sleeves_{team}")
    mesh_data.from_pydata(vertices, [], faces)
    mesh_data.update()
    uv_layer = mesh_data.uv_layers.new(name="UVMap")
    for polygon, face_uv in zip(mesh_data.polygons, face_uvs):
        for loop_index, uv in zip(polygon.loop_indices, face_uv):
            uv_layer.data[loop_index].uv = uv

    bm = bmesh.new()
    bm.from_mesh(mesh_data)
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    bm.to_mesh(mesh_data)
    bm.free()

    mesh_data.materials.append(material)
    mesh_object = bpy.data.objects.new(f"viewmodel_sleeves_{team}", mesh_data)
    bpy.context.scene.collection.objects.link(mesh_object)
    for bone, vertex_indices in groups.items():
        group = mesh_object.vertex_groups.new(name=bone)
        group.add(vertex_indices, 1.0, "REPLACE")
    for polygon in mesh_data.polygons:
        polygon.use_smooth = True
    return mesh_object


def build_team_sleeves(rest, material_factory):
    return [
        _make_variant("ct", rest, material_factory("ct")),
        _make_variant("t", rest, material_factory("t")),
    ]
