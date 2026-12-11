"""Open-Strike asset tools for Blender (single-file add-on).

Install: Edit > Preferences > Add-ons > Install from Disk > pick this file, enable "Open-Strike".
Then open the sidebar in the 3D view (N key) > "Open-Strike" tab:
  1. pick the asset type and type its id (file name, e.g. "smg"),
  2. press Validate - every problem is listed with how to fix it,
  3. press Export - writes assets/models/<folder>/<id>.glb with the engine's export settings.

Headless (CI / batch), validates a scene or an existing file and exits non-zero on errors:
  blender -b my_gun.blend --python openstrike_addon.py -- --type weapon --id smg [--export]
  blender -b --python openstrike_addon.py -- --type character --import assets/models/characters/default.glb
"""
import bpy, os, re, sys

bl_info = {"name": "Open-Strike", "author": "Open-Strike", "version": (1, 0, 0), "blender": (5, 3, 0),
           "location": "View3D > Sidebar > Open-Strike", "category": "Import-Export",
           "description": "Validate and export assets for the Open-Strike engine"}

# type -> (assets/models folder, triangle budget). Budgets match game/maps/asset_validation.cpp.
TYPES = {"weapon": ("weapons", 15000), "viewmodel": ("viewmodels", 30000),
         "character": ("characters", 40000), "prop": ("props", 100000)}
REQUIRED_CLIPS = ("idle", "run")
# Must match kViewmodelClipNames in game/maps/viewmodel_animator.h.
VIEWMODEL_CLIPS = ("idle", "draw", "fire", "reload", "reload_empty", "inspect")
OPTIONAL_CLIPS = ("walk", "crouch_idle", "crouch_walk", "jump", "fall", "land", "death", "fire", "reload")
MAX_JOINTS = 64
ID_PATTERN = re.compile(r"^[a-z0-9_]+$")
MIN_BLENDER_VERSION = (5, 3, 0)
FINGERS = ("thumb", "index", "middle", "ring", "pinky")


def find_assets_root(start=None):
    """The repository's assets/ folder: from OS_ASSETS, else upwards from the .blend file."""
    if os.environ.get("OS_ASSETS"):
        return os.environ["OS_ASSETS"]
    path = os.path.abspath(start or bpy.data.filepath or os.getcwd())
    while True:
        candidate = os.path.join(path, "assets")
        if os.path.isdir(os.path.join(candidate, "models")):
            return candidate
        parent = os.path.dirname(path)
        if parent == path:
            return None
        path = parent


def bone_shapes():
    """Meshes used only as armature bone display shapes (the glTF importer adds these)."""
    return {pb.custom_shape for a in bpy.data.objects if a.type == 'ARMATURE'
            for pb in a.pose.bones if pb.custom_shape}


def triangles(obj):
    return sum(len(p.vertices) - 2 for p in obj.data.polygons)


def weighted_bones(meshes):
    weighted = set()
    for obj in meshes:
        group_names = {group.index: group.name for group in obj.vertex_groups}
        for vertex in obj.data.vertices:
            weighted.update(
                group_names[assignment.group]
                for assignment in vertex.groups
                if assignment.weight > 1e-4 and assignment.group in group_names
            )
    return weighted


def validate_skin_weights(meshes, err):
    for obj in meshes:
        if not any(mod.type == 'ARMATURE' and mod.object for mod in obj.modifiers):
            continue
        group_names = {group.index: group.name for group in obj.vertex_groups}
        invalid = False
        for vertex in obj.data.vertices:
            weights = [
                assignment.weight
                for assignment in vertex.groups
                if assignment.group in group_names and assignment.weight > 1e-4
            ]
            if not weights or len(weights) > 4 or abs(sum(weights) - 1.0) > 0.01:
                invalid = True
                break
        if invalid:
            err(f"'{obj.name}' has unweighted, non-normalized, or >4-influence vertices")


def validate_bone_chains(armature, chains, label, err, weighted=None):
    bones = armature.data.bones
    missing = set()
    invalid_parents = set()
    unweighted = set()
    for chain in chains:
        for name in chain:
            if name not in bones:
                missing.add(name)
            elif weighted is not None and name not in weighted:
                unweighted.add(name)
        for parent_name, child_name in zip(chain, chain[1:]):
            if child_name in bones and parent_name in bones:
                parent = bones[child_name].parent
                if parent is None or parent.name != parent_name:
                    invalid_parents.add(f"{child_name} -> {parent_name}")
    if missing:
        err(f"{label} rig is missing required bones: {', '.join(sorted(missing))}")
    if invalid_parents:
        err(f"{label} rig has incorrect bone parents: {', '.join(sorted(invalid_parents))}")
    if unweighted:
        err(f"{label} has required bones with no weighted vertices: {', '.join(sorted(unweighted))}")


def finger_chains(side):
    return [
        tuple([f"hand_{side}"] + [f"{finger}_{segment:02d}_{side}" for segment in range(1, 4)])
        for finger in FINGERS
    ]


def validate(objects, kind, asset_id):
    """Returns a list of (severity, message). severity is 'ERROR' or 'WARNING'."""
    issues = []
    err = lambda m: issues.append(("ERROR", m))
    warn = lambda m: issues.append(("WARNING", m))
    if bpy.app.version < MIN_BLENDER_VERSION:
        running = bpy.app.version_string
        err(f"Blender 5.3.0 or newer is required; found {running}")
    if kind not in TYPES:
        err(f"unknown asset type '{kind}'")
        return issues
    if not ID_PATTERN.match(asset_id or ""):
        err("id must be lowercase letters, digits or _ (it becomes the file name)")
    scene = bpy.context.scene
    if scene.unit_settings.system != 'METRIC' or abs(scene.unit_settings.scale_length - 1.0) > 1e-4:
        err("scene units must be Metric with Unit Scale 1.0 (Scene Properties > Units)")
    meshes = [o for o in objects if o.type == 'MESH' and o not in bone_shapes()]
    if not meshes:
        err("nothing to export: no mesh objects")
        return issues
    validate_skin_weights(meshes, err)

    tris = sum(triangles(o) for o in meshes)
    budget = TYPES[kind][1]
    if tris > budget:
        warn(f"{tris} triangles is over the {kind} budget of {budget}")
    for o in meshes:
        if o.parent is None and any(abs(s - 1.0) > 1e-4 for s in o.scale):
            warn(f"'{o.name}' has unapplied scale {tuple(round(s, 3) for s in o.scale)} (Ctrl+A > Scale)")
        if not o.data.materials:
            warn(f"'{o.name}' has no material (it will render default grey)")
        if not o.data.uv_layers and any(m and m.use_nodes and any(n.type == 'TEX_IMAGE' for n in m.node_tree.nodes)
                                        for m in o.data.materials):
            err(f"'{o.name}' uses a texture but has no UV map (U > Unwrap)")
    for m in {m for o in meshes for m in o.data.materials if m}:
        if re.match(r"^Material(\.\d+)?$", m.name):
            warn(f"material '{m.name}' has Blender's default name; use os_<name> to bind a game material")
        if m.use_nodes:
            for n in m.node_tree.nodes:
                if n.type == 'TEX_IMAGE':
                    if n.image is None:
                        err(f"material '{m.name}' has an empty Image Texture node")
                    elif not (n.image.packed_file or n.image.has_data or os.path.exists(bpy.path.abspath(n.image.filepath))):
                        err(f"material '{m.name}' is missing texture file {n.image.filepath}")

    # Bounds in world space (metres): catches wrong scale / unit mistakes.
    points = [o.matrix_world @ v.co for o in meshes for v in o.data.vertices]
    lo = [min(p[i] for p in points) for i in range(3)]
    hi = [max(p[i] for p in points) for i in range(3)]
    size = [hi[i] - lo[i] for i in range(3)]
    if kind == "weapon":
        if max(size) > 2.5 or max(size) < 0.05:
            err(f"weapon is {max(size):.2f} m long; model it in metres (rifle ~0.9 m, pistol ~0.2 m)")
        if size[0] < max(size) * 0.9:
            err("weapon's long axis must align with X, with the barrel pointing to -X")
        if not all(lo[i] - 0.05 <= 0.0 <= hi[i] + 0.05 for i in range(3)):
            warn("origin should be at the grip (inside the weapon); it is used as the hand pivot")
    elif kind == "viewmodel":
        rigs = [o for o in objects if o.type == 'ARMATURE']
        if len(rigs) != 1:
            err("viewmodel needs exactly one armature")
        if rigs:
            armature = rigs[0]
            weighted = weighted_bones(meshes)
            chains = []
            for side in ("l", "r"):
                chains.append((f"upperarm_{side}", f"lowerarm_{side}", f"hand_{side}"))
                chains.extend(finger_chains(side))
            validate_bone_chains(armature, chains, "viewmodel", err, weighted)
            tracks = {t.name for t in armature.animation_data.nla_tracks} if armature.animation_data else set()
            tracks = {t[len(asset_id) + 1:] if t.startswith(asset_id + "_") else t for t in tracks}  # "galil_idle" -> "idle"
            if "idle" not in tracks:
                err("animated viewmodel needs an 'idle' animation (NLA track)")
            optional = {"reload_empty"} | ({"reload"} if asset_id.startswith(("knife", "m9_bayonet", "butterfly")) else set())  # melee never reloads
            missing = [c for c in VIEWMODEL_CLIPS[1:] if c not in tracks and c not in optional]
            if missing:
                warn("viewmodel animations missing (skipped in game): " + ", ".join(missing))
            if len(rigs[0].data.bones) > MAX_JOINTS:
                err(f"viewmodel rig has more than {MAX_JOINTS} bones")
        if hi[1] < 0.05:
            err("viewmodel must be in front of the camera: eye at the origin, looking along +Y")
        if max(size) > 3.0:
            err(f"viewmodel is {max(size):.2f} m across; check units (metres)")
    elif kind == "character":
        if not 1.0 <= size[2] <= 2.5:
            err(f"character is {size[2]:.2f} m tall; expected 1.0-2.5 m (feet at the origin)")
        if abs(lo[2]) > 0.1:
            warn(f"feet are at Z={lo[2]:.2f} m; put the feet at Z=0")
        arms = {o for o in objects if o.type == 'ARMATURE'} | {o.parent for o in meshes if o.parent and o.parent.type == 'ARMATURE'}
        if len(arms) != 1:
            err("character needs exactly one armature (parent the mesh to it, Armature Deform)")
        else:
            arm = arms.pop()
            bones = arm.data.bones
            if len(bones) > MAX_JOINTS:
                err(f"{len(bones)} bones exceeds the engine limit of {MAX_JOINTS} (delete leaf/twist bones)")
            chains = [
                ("pelvis", "spine_01", "spine_02", "spine_03", "neck_01", "head"),
            ]
            for side in ("l", "r"):
                chains.extend(
                    (
                        ("spine_03", f"clavicle_{side}", f"upperarm_{side}",
                         f"lowerarm_{side}", f"hand_{side}"),
                        (f"thigh_{side}", f"calf_{side}", f"foot_{side}"),
                    )
                )
                chains.extend(finger_chains(side))
            validate_bone_chains(arm, chains, "character", err)
            if "weapon_socket" not in bones:
                err("missing bone 'weapon_socket' (child of the right hand, where the gun attaches)")
            elif bones["weapon_socket"].parent is None or bones["weapon_socket"].parent.name != "hand_r":
                err("bone 'weapon_socket' must be parented to 'hand_r'")
            clips = set()
            if arm.animation_data:
                clips |= {t.name for t in arm.animation_data.nla_tracks}
                clips |= {s.action.name for t in arm.animation_data.nla_tracks for s in t.strips if s.action}
            for c in REQUIRED_CLIPS:
                if c not in clips:
                    err(f"missing animation '{c}' (an NLA track with this name)")
            missing = [c for c in OPTIONAL_CLIPS if c not in clips]
            if missing:
                warn("optional animations missing (fall back to idle): " + ", ".join(missing))
    return issues


# --- PBR texture export -------------------------------------------------------------------------
# The engine keeps every material in shared texture arrays (assets/materials/<key>.png plus
# <key>_normal.png and <key>_orm.png). A textured Principled BSDF is written out as those three
# files and exported under the name os_<key>, which the game binds to that layer.
TEXTURE_SIZE = 512


def material_key(name):
    key = name.split(".")[0].lower()
    return key[3:] if key.startswith("os_") else key


def linked_image(socket):
    """(image, channel) feeding a socket: directly, through Separate Color, or a Normal Map node."""
    if socket is None or not socket.is_linked:
        return None, None
    link = socket.links[0]
    node = link.from_node
    if node.type == 'NORMAL_MAP':
        return linked_image(node.inputs["Color"])
    if node.type in {'SEPARATE_COLOR', 'SEPRGB', 'SEPARATE_RGB'}:
        channel = {"Red": 0, "R": 0, "Green": 1, "G": 1, "Blue": 2, "B": 2}.get(link.from_socket.name, 0)
        image, _ = linked_image(node.inputs[0])
        return image, channel
    if node.type == 'TEX_IMAGE' and node.image is not None:
        return node.image, None
    return None, None


def image_pixels(image):
    import numpy as np
    img = image.copy()
    if tuple(img.size) != (TEXTURE_SIZE, TEXTURE_SIZE):
        img.scale(TEXTURE_SIZE, TEXTURE_SIZE)
    px = np.empty(TEXTURE_SIZE * TEXTURE_SIZE * 4, dtype=np.float32)
    img.pixels.foreach_get(px)
    bpy.data.images.remove(img)
    return px.reshape(TEXTURE_SIZE, TEXTURE_SIZE, 4)


def save_pixels(px, path):
    img = bpy.data.images.new("os_export_tmp", TEXTURE_SIZE, TEXTURE_SIZE, alpha=True)
    img.pixels.foreach_set(px.astype("float32").ravel())
    img.filepath_raw = path
    img.file_format = 'PNG'
    img.save()
    bpy.data.images.remove(img)


def channel_or_value(socket, default):
    """Greyscale map (TEXTURE_SIZE^2) for a scalar input: its texture channel or constant value."""
    import numpy as np
    image, channel = linked_image(socket)
    if image is not None:
        return image_pixels(image)[:, :, channel if channel is not None else 0]
    value = socket.default_value if socket is not None and not socket.is_linked else default
    return np.full((TEXTURE_SIZE, TEXTURE_SIZE), float(value), dtype=np.float32)


def occlusion_socket(material):
    for node in material.node_tree.nodes:
        if node.type == 'GROUP' and node.node_tree and node.node_tree.name.startswith(("glTF Material Output", "glTF Settings")):
            return node.inputs.get("Occlusion")
    return None


def export_material_textures(material, asset_id, materials_dir):
    """Writes the layer files for a textured material; returns its layer key or None (untextured)."""
    import numpy as np
    if not material.use_nodes:
        return None
    bsdf = next((n for n in material.node_tree.nodes if n.type == 'BSDF_PRINCIPLED'), None)
    if bsdf is None:
        return None
    base_image, _ = linked_image(bsdf.inputs["Base Color"])
    if base_image is None:
        return None  # plain colour: the game uses the Base Color value, no layer needed
    key = material_key(material.name)
    if not key.startswith("viewmodel_sleeve_"):
        key = f"{asset_id}_{key}"
    os.makedirs(materials_dir, exist_ok=True)
    base = image_pixels(base_image)
    base[:, :, 3] = 1.0
    save_pixels(base, os.path.join(materials_dir, key + ".png"))
    normal_image, _ = linked_image(bsdf.inputs["Normal"])
    if normal_image is not None:
        n = image_pixels(normal_image)
        n[:, :, 1] = 1.0 - n[:, :, 1]  # Blender/OpenGL green-up -> engine DirectX convention
        n[:, :, 3] = 1.0
        save_pixels(n, os.path.join(materials_dir, key + "_normal.png"))
    orm = np.ones((TEXTURE_SIZE, TEXTURE_SIZE, 4), dtype=np.float32)
    orm[:, :, 0] = channel_or_value(occlusion_socket(material), 1.0)
    orm[:, :, 1] = channel_or_value(bsdf.inputs["Roughness"], 0.8)
    orm[:, :, 2] = channel_or_value(bsdf.inputs["Metallic"], 0.0)
    save_pixels(orm, os.path.join(materials_dir, key + "_orm.png"))
    return key


def export_glb(objects, kind, asset_id, assets_root):
    # Textured materials become engine layers; rename them os_<key> for the export only.
    renamed = {}
    materials_dir = os.path.join(assets_root, "materials")
    for m in {m for o in objects if o.type == 'MESH' for m in o.data.materials if m}:
        key = export_material_textures(m, asset_id, materials_dir)
        if key:
            renamed[m] = m.name
            m.name = "os_" + key
    try:
        return _export_glb(objects, kind, asset_id, assets_root)
    finally:
        for m, name in renamed.items():
            m.name = name


def _export_glb(objects, kind, asset_id, assets_root):
    path = os.path.join(assets_root, "models", TYPES[kind][0], asset_id + ".glb")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.ops.object.select_all(action='DESELECT')
    for o in objects:
        o.select_set(True)
    animated = kind == "character" or any(o.type == 'ARMATURE' for o in objects)  # rigged viewmodels too
    kwargs = dict(filepath=path, export_format='GLB', use_selection=True, export_yup=True,
                  export_apply=not animated, export_tangents=True,
                  export_image_format='NONE')  # textures live in assets/materials, not the GLB
    if any(o.type == 'MESH' and o.data.color_attributes for o in objects):
        kwargs["export_vertex_color"] = 'ACTIVE'  # baked AO (COLOR_0), multiplies the material colour
    if animated:
        kwargs.update(export_animation_mode='NLA_TRACKS', export_skins=True)
    else:
        kwargs.update(export_animations=False)
    bpy.ops.export_scene.gltf(**kwargs)
    return path


def export_objects(context):
    sel = list(context.selected_objects)
    objs = sel or [o for o in context.scene.objects if o.type in {'MESH', 'ARMATURE'} and o.visible_get()]
    # Include the armature of selected skinned meshes and the children of a selected armature.
    extra = {o.parent for o in objs if o.parent and o.parent.type == 'ARMATURE'}
    extra |= {c for o in objs if o.type == 'ARMATURE' for c in o.children}
    return [o for o in set(objs) | extra if o not in bone_shapes()]


def report_text(issues):
    if not issues:
        return "OK: ready to export."
    return "\n".join(f"{s}: {m}" for s, m in issues)


# --- UI ---------------------------------------------------------------------------------------

class OS_OT_validate(bpy.types.Operator):
    bl_idname = "openstrike.validate"
    bl_label = "Validate"
    bl_description = "Check the selection (or visible scene) against Open-Strike rules"

    def execute(self, context):
        s = context.scene
        issues = validate(export_objects(context), s.os_asset_type, s.os_asset_id)
        s.os_report = report_text(issues)
        errors = sum(1 for i in issues if i[0] == "ERROR")
        self.report({'WARNING' if errors else 'INFO'}, f"{errors} errors, {len(issues) - errors} warnings")
        return {'FINISHED'}


class OS_OT_export(bpy.types.Operator):
    bl_idname = "openstrike.export"
    bl_label = "Export to Open-Strike"
    bl_description = "Validate, then write assets/models/<type>/<id>.glb"

    def execute(self, context):
        s = context.scene
        objs = export_objects(context)
        issues = validate(objs, s.os_asset_type, s.os_asset_id)
        s.os_report = report_text(issues)
        if any(i[0] == "ERROR" for i in issues):
            self.report({'ERROR'}, "Fix the errors listed in the Open-Strike panel first")
            return {'CANCELLED'}
        root = bpy.path.abspath(s.os_assets_root) if s.os_assets_root else find_assets_root()
        if not root:
            self.report({'ERROR'}, "Set 'Assets folder' to the game's assets directory")
            return {'CANCELLED'}
        path = export_glb(objs, s.os_asset_type, s.os_asset_id, root)
        s.os_report += f"\nExported {path}"
        self.report({'INFO'}, "Exported " + path)
        return {'FINISHED'}


class OS_PT_panel(bpy.types.Panel):
    bl_label = "Open-Strike"
    bl_space_type = 'VIEW_3D'
    bl_region_type = 'UI'
    bl_category = "Open-Strike"

    def draw(self, context):
        s = context.scene
        col = self.layout.column()
        col.prop(s, "os_asset_type")
        col.prop(s, "os_asset_id")
        col.prop(s, "os_assets_root")
        row = col.row(align=True)
        row.operator("openstrike.validate", icon='CHECKMARK')
        row.operator("openstrike.export", icon='EXPORT')
        for line in (s.os_report or "").splitlines():
            icon = 'ERROR' if line.startswith("ERROR") else 'INFO' if line.startswith("WARNING") else 'CHECKMARK'
            col.label(text=line, icon=icon)


CLASSES = (OS_OT_validate, OS_OT_export, OS_PT_panel)


def register():
    S = bpy.types.Scene
    S.os_asset_type = bpy.props.EnumProperty(name="Type", items=[
        ("weapon", "Weapon (world)", "Barrel along -X, up +Z, origin at the grip"),
        ("viewmodel", "Viewmodel (arms + weapon)", "Eye at origin looking +Y, right +X, up +Z"),
        ("character", "Character", "Faces +X, feet at origin, armature with weapon_socket"),
        ("prop", "Prop", "Map prop placed in Wrench")])
    S.os_asset_id = bpy.props.StringProperty(name="Id", description="File name, e.g. smg")
    S.os_assets_root = bpy.props.StringProperty(name="Assets folder", subtype='DIR_PATH',
                                                description="Blank = find assets/ above this .blend")
    S.os_report = bpy.props.StringProperty(name="Report")
    for c in CLASSES:
        bpy.utils.register_class(c)


def unregister():
    for c in reversed(CLASSES):
        bpy.utils.unregister_class(c)
    for p in ("os_asset_type", "os_asset_id", "os_assets_root", "os_report"):
        delattr(bpy.types.Scene, p)


def main(argv):
    import argparse
    ap = argparse.ArgumentParser(prog="openstrike_addon")
    ap.add_argument("--type", required=True, choices=list(TYPES))
    ap.add_argument("--id")
    ap.add_argument("--import", dest="source", help="validate an existing .glb instead of the scene")
    ap.add_argument("--export", action="store_true")
    a = ap.parse_args(argv)
    if a.source:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=a.source)
        bpy.context.scene.unit_settings.system = 'METRIC'
        bpy.context.scene.unit_settings.scale_length = 1.0
    asset_id = a.id or (os.path.splitext(os.path.basename(a.source))[0] if a.source else "")
    objs = [o for o in bpy.context.scene.objects if o.type in {'MESH', 'ARMATURE'} and o not in bone_shapes()]
    issues = validate(objs, a.type, asset_id)
    print(f"[openstrike] {a.type} '{asset_id}':\n" + report_text(issues))
    if any(i[0] == "ERROR" for i in issues):
        sys.exit(1)
    if a.export:
        root = find_assets_root()
        print("[openstrike] exported", export_glb(objs, a.type, asset_id, root))


if __name__ == "__main__":
    if "--" in sys.argv:
        main(sys.argv[sys.argv.index("--") + 1:])
    else:
        register()
