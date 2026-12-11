# Builds Open-Strike's default "starter content" (like an engine's default mannequin):
#   assets/models/characters/default.glb   grey mannequin: skeleton, body and all clips
#   assets/models/characters/{attacker,defender}.glb   team characters (-- character <id>)
#   assets/models/weapons/{usp_s,glock17,awp,m9_bayonet,rifle,smg,lmg,...}.glb
#   assets/models/viewmodels/<same id>.glb   first-person arms + weapon
#
# Run headless (no Blender window needed), from the repository root on Windows:
#   blender.exe -b --python tools\blender\build_defaults.py
#
# Everything here is original and built from code: the mannequin (skeleton, segmented body and
# every animation clip), the weapons and the first-person arms. No third-party models or clips.
#
# Axis conventions (see AGENTS.md):
#   world weapon : metres, barrel along -X, up +Z, origin at the grip
#   viewmodel    : metres, eye at the origin, looking +Y, up +Z, screen-right = +X
#   character    : metres, faces +X after export, feet at the origin
import bpy, bmesh, json, math, os, sys
from mathutils import Matrix, Vector

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "assets", "models")
PROCEDURAL_WEAPON_LENGTHS_M = {
    "shotgun": 1.003,
    "smg": 0.470,
    "lmg": 1.035,
    "m9_bayonet": 0.305,
    "butterfly": 0.239,
    "zeus": 0.152,
}

# Mannequin palette (linear RGB): light grey shell, dark joints, like engine mannequins.
MANNEQUIN = {"body": (0.42, 0.43, 0.45), "joints": (0.05, 0.05, 0.055), "head": (0.30, 0.31, 0.33),
             "gear": (0.15, 0.16, 0.13)}

def reset():
    # read_homefile, not read_factory_settings: the live MCP sandbox blocks the latter.
    bpy.ops.wm.read_homefile(use_empty=True, use_factory_startup=True)


def material(name, color, roughness=0.6, metallic=0.0):
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    m.use_nodes = True
    bsdf = m.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = (*color, 1.0)
    bsdf.inputs["Roughness"].default_value = roughness
    bsdf.inputs["Metallic"].default_value = metallic
    m.diffuse_color = (*color, 1.0)
    return m


def select_only(objs, active=None):
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = active or objs[0]


def export(path, objs, animations=False):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    select_only(objs)
    kwargs = dict(filepath=path, export_format='GLB', use_selection=True, export_yup=True,
                  export_apply=not animations)
    if animations:
        kwargs.update(export_animation_mode='NLA_TRACKS', export_skins=True)
    else:
        kwargs.update(export_animations=False)
    bpy.ops.export_scene.gltf(**kwargs)
    print("wrote", os.path.relpath(path, ROOT))


def validate_weapon_length(obj, weapon_id):
    spec_path = os.path.join(ROOT, "assets_src", "weapons", weapon_id + ".json")
    expected_m = PROCEDURAL_WEAPON_LENGTHS_M.get(weapon_id)
    if os.path.isfile(spec_path):
        with open(spec_path, encoding="utf-8") as f:
            spec = json.load(f)
        expected_m = spec.get("overall_length_m", spec["scale"]["length_m"])
    if expected_m is None:
        return
    xs = [vertex.co.x for vertex in obj.data.vertices]
    if not xs:
        raise ValueError(f"{weapon_id}: world weapon mesh has no vertices")
    actual_m = max(xs) - min(xs)
    error = abs(actual_m - expected_m) / expected_m
    if error > 0.01:
        raise ValueError(
            f"{weapon_id}: world mesh length {actual_m:.4f} m differs from "
            f"the documented {expected_m:.4f} m by {error:.1%} (limit 1%)"
        )
    print(f"verified {weapon_id} overall length: {actual_m:.3f} m")


# --- Mannequin -------------------------------------------------------------------------------

CHAR_FPS = 30
# Grip points in character space (metres, facing +X, left +Y): right hand on the grip, left hand on
# the handguard. Hands are IK targets parented to the chest, so they follow torso motion.
GRIP_R = (0.18, -0.11, 1.44)
GRIP_L = (0.50, -0.06, 1.46)


def mannequin_skeleton(eb):
    """Original skeleton (UE-style bone names, which the engine's mask and aim code use)."""
    def bone(name, parent, head, tail, deform=True, roll_up=None):
        b = eb.new(name)
        b.head, b.tail = Vector(head), Vector(tail)
        b.parent = eb[parent] if parent else None
        b.use_deform = deform
        if roll_up is not None:
            b.align_roll(Vector(roll_up))
        return b
    bone("root", None, (0, 0, 0), (0, 0, 0.1))
    bone("pelvis", "root", (0, 0, 0.97), (0, 0, 1.07))
    bone("spine_01", "pelvis", (0, 0, 1.07), (0, 0, 1.19))
    bone("spine_02", "spine_01", (0, 0, 1.19), (0, 0, 1.32))
    bone("spine_03", "spine_02", (0, 0, 1.32), (0, 0, 1.48))
    bone("neck_01", "spine_03", (0, 0, 1.50), (0, 0, 1.58))
    bone("head", "neck_01", (0, 0, 1.58), (0, 0, 1.80))
    for side, s in (("l", 1.0), ("r", -1.0)):
        bone("clavicle_" + side, "spine_03", (0, 0.03 * s, 1.45), (0, 0.18 * s, 1.45))
        bone("upperarm_" + side, "clavicle_" + side, (0, 0.19 * s, 1.45), (-0.03, 0.20 * s, 1.16))
        bone("lowerarm_" + side, "upperarm_" + side, (-0.03, 0.20 * s, 1.16), (0, 0.20 * s, 0.88))
        # Hands point back (-X) with Z up: then the weapon socket's frame is a +90 degree yaw.
        bone("hand_" + side, "lowerarm_" + side, (0, 0.20 * s, 0.88), (-0.08, 0.20 * s, 0.88), roll_up=(0, 0, 1))
        bone("thigh_" + side, "pelvis", (0, 0.10 * s, 0.95), (0.03, 0.10 * s, 0.52))
        bone("calf_" + side, "thigh_" + side, (0.03, 0.10 * s, 0.52), (0, 0.10 * s, 0.09))
        bone("foot_" + side, "calf_" + side, (0, 0.10 * s, 0.09), (0.15, 0.10 * s, 0.03), roll_up=(0, 0, 1))
    eb["upperarm_l"].use_connect = eb["upperarm_r"].use_connect = False
    for side in ("l", "r"):
        eb["lowerarm_" + side].use_connect = True
        eb["calf_" + side].use_connect = True
    # Fingers, built curled into a grip (the hand hangs down from the wrist in the rest pose; the
    # grip axis is vertical just in front of the palm). Five fingers, three segments each.
    for side, s in (("l", 1.0), ("r", -1.0)):
        wrist = Vector(eb["hand_" + side].head)
        outer = Vector((0, 0.028 * s, 0))
        for i, finger in enumerate(("index", "middle", "ring", "pinky")):
            z = -0.045 - 0.017 * i
            base = wrist + Vector((0.022, 0, z)) + outer
            knuckle = wrist + Vector((0.058, 0.010 * s, z - 0.004))
            tip = wrist + Vector((0.052, -0.022 * s, z - 0.008))
            middle = knuckle.lerp(tip, 0.55)
            bone(finger + "_01_" + side, "hand_" + side, base, knuckle)
            bone(finger + "_02_" + side, finger + "_01_" + side, knuckle, middle)
            bone(finger + "_03_" + side, finger + "_02_" + side, middle, tip)
        thumb_base = wrist + Vector((0.012, -0.026 * s, -0.030))
        thumb_joint = wrist + Vector((0.040, -0.034 * s, -0.045))
        thumb_middle = thumb_joint.lerp(wrist + Vector((0.062, -0.022 * s, -0.050)), 0.55)
        thumb_tip = wrist + Vector((0.062, -0.022 * s, -0.050))
        bone("thumb_01_" + side, "hand_" + side, thumb_base, thumb_joint)
        bone("thumb_02_" + side, "thumb_01_" + side, thumb_joint, thumb_middle)
        bone("thumb_03_" + side, "thumb_02_" + side, thumb_middle, thumb_tip)
    sock = bone("weapon_socket", "hand_r", eb["hand_r"].head, eb["hand_r"].head + Vector((-0.05, 0, 0)),
                roll_up=(0, 0, 1))
    # Controls (not skinned): hand and foot IK targets, elbow and knee poles.
    bone("ik_hand_r", "spine_01", GRIP_R, Vector(GRIP_R) + Vector((-0.08, 0, 0)), False, (0, 0, 1))
    bone("ik_hand_l", "spine_01", GRIP_L, Vector(GRIP_L) + Vector((-0.08, 0, 0)), False, (0, 0, 1))
    bone("pole_arm_r", "spine_01", (-0.10, -0.55, 0.95), (-0.10, -0.55, 1.0), False)
    bone("pole_arm_l", "spine_01", (0.30, 0.15, 0.70), (0.30, 0.15, 0.75), False)
    for side, s in (("l", 1.0), ("r", -1.0)):
        bone("ik_foot_" + side, "root", (0, 0.10 * s, 0.09), (0.15, 0.10 * s, 0.03), False, (0, 0, 1))
        bone("pole_leg_" + side, "root", (0.7, 0.10 * s, 0.55), (0.7, 0.10 * s, 0.6), False)
    return sock


def blob(name, center, radii, mat):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=20, ring_count=12, location=center)
    o = bpy.context.active_object
    o.name = name
    o.scale = radii
    o.data.materials.append(mat)
    return o


def mannequin_body(arm, mats):
    """Segmented mannequin shell: each part rigidly skinned to one bone (joints hide the seams)."""
    bones = arm.data.bones
    head_of = lambda b: bones[b].head_local
    tail_of = lambda b: bones[b].tail_local
    body, joint, skull = mats["body"], mats["joints"], mats["head"]
    parts = [  # (bone, object)
        ("pelvis", blob("pelvis", (0, 0, 0.98), (0.15, 0.18, 0.12), body)),
        ("spine_01", blob("abdomen", (0, 0, 1.13), (0.13, 0.16, 0.09), joint)),
        ("spine_02", blob("ribs", (0, 0, 1.25), (0.14, 0.18, 0.10), body)),
        ("spine_03", blob("chest", (0.01, 0, 1.39), (0.15, 0.22, 0.12), body)),
        ("neck_01", arm_segment("neck", (0, 0, 1.47), (0, 0, 1.62), 0.05, joint)),
        ("head", blob("skull", (0.0, 0, 1.70), (0.11, 0.095, 0.125), skull)),
        ("head", blob("visor", (0.075, 0, 1.715), (0.045, 0.08, 0.03), joint)),
        # Kit: helmet, plate carrier, belt.
        ("head", blob("helmet", (-0.008, 0, 1.745), (0.128, 0.112, 0.098), mats["gear"])),
        ("spine_03", blob("plate_carrier", (0.025, 0, 1.33), (0.158, 0.205, 0.165), mats["gear"])),
        ("spine_03", blob("pouches", (0.135, 0, 1.24), (0.05, 0.15, 0.05), mats["gear"])),
        ("pelvis", blob("belt", (0, 0, 1.05), (0.158, 0.188, 0.04), mats["gear"])),
    ]
    for side in ("l", "r"):
        parts += [
            ("upperarm_" + side, blob("shoulder_" + side, head_of("upperarm_" + side), (0.065,) * 3, joint)),
            ("upperarm_" + side, arm_segment("upperarm_" + side, head_of("upperarm_" + side),
                                             tail_of("upperarm_" + side), 0.05, body)),
            ("lowerarm_" + side, blob("elbow_" + side, head_of("lowerarm_" + side), (0.047,) * 3, joint)),
            ("lowerarm_" + side, arm_segment("lowerarm_" + side, head_of("lowerarm_" + side),
                                             tail_of("lowerarm_" + side), 0.042, body)),
            ("hand_" + side, blob("glove_" + side, head_of("hand_" + side) + Vector((0.012, 0, -0.045)),
                                  (0.022, 0.04, 0.05), mats["gear"])),
            ("lowerarm_" + side, blob("cuff_" + side, head_of("hand_" + side) + Vector((0, 0, 0.03)),
                                      (0.045, 0.045, 0.03), mats["gear"])),
            ("thigh_" + side, blob("hip_" + side, head_of("thigh_" + side), (0.08,) * 3, joint)),
            ("thigh_" + side, arm_segment("thigh_" + side, head_of("thigh_" + side), tail_of("thigh_" + side),
                                          0.075, body)),
            ("calf_" + side, blob("knee_" + side, head_of("calf_" + side), (0.062,) * 3, joint)),
            ("calf_" + side, arm_segment("calf_" + side, head_of("calf_" + side), tail_of("calf_" + side),
                                         0.055, body)),
            ("foot_" + side, blob("boot_" + side, head_of("foot_" + side) + Vector((0.05, 0, -0.045)),
                                  (0.13, 0.055, 0.05), mats["gear"])),
            ("calf_" + side, blob("boot_cuff_" + side, tail_of("calf_" + side) + Vector((0, 0, 0.06)),
                                  (0.065, 0.062, 0.07), mats["gear"])),
            ("calf_" + side, blob("knee_pad_" + side, head_of("calf_" + side) + Vector((0.045, 0, -0.01)),
                                  (0.04, 0.058, 0.07), mats["gear"])),
        ]
        for finger in ("index", "middle", "ring", "pinky", "thumb"):
            for seg in ("01", "02", "03"):
                b = f"{finger}_{seg}_{side}"
                parts.append((b, arm_segment(b, head_of(b), tail_of(b), 0.0095 if finger != "thumb" else 0.011,
                                             mats["gear"])))
    objs = []
    for bone, o in parts:
        select_only([o])
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        bpy.ops.object.shade_smooth()
        skin_rigid(o, bone)
        objs.append(o)
    mesh = join(objs, "Mannequin")
    mesh.parent = arm
    mesh.modifiers.new("Armature", 'ARMATURE').object = arm
    return mesh


# --- Mannequin clips ---------------------------------------------------------------------------
# Key format: (frame, bone, location offset, rotation degrees), both in character space (metres,
# +X forward, +Y left, +Z up). Converted to each bone's local space when keyed.

def gait(period, step, lift, bob, direction, crouch=0.0, lean=0.0, sway=0.0):
    """Looping two-step cycle: each foot plants at +step/2 along `direction`, slides back to
    -step/2 while planted (stance), then lifts and swings forward. Pelvis is lowest at contact.
    Feet roll heel-to-toe (heel strike, flat, toe push-off). `lean` flexes the hips forward;
    spine_01 takes it back so the weapon (hands hang off spine_01) stays level."""
    d = Vector((direction[0], direction[1], 0.0))
    # Foot pitch over the cycle (q: 0 = contact at the front, 0.5 = toe-off); - = toe up.
    roll = [(0.0, -15), (0.1, 0), (0.35, 0), (0.5, 25), (0.6, 10), (0.9, -12), (1.0, -15)]

    def foot_pitch(q):
        for (q0, a0), (q1, a1) in zip(roll, roll[1:]):
            if q <= q1:
                return a0 + (a1 - a0) * (q - q0) / (q1 - q0)
        return roll[-1][1]
    keys = []
    samples = 16
    for k in range(samples + 1):
        f = round(period * k / samples)
        p = k / samples
        for side, offset in (("l", 0.0), ("r", 0.5)):
            q = (p + offset) % 1.0
            if q < 0.5:
                s, z = step / 2 - step * (q / 0.5), 0.0
            else:
                u = (q - 0.5) / 0.5
                s, z = -step / 2 + step * u, lift * math.sin(math.pi * u)
            # Backwards the roll reverses (toe lands first); sideways it fades out.
            keys.append((f, "ik_foot_" + side, tuple(d * s + Vector((0, 0, z))), (0, foot_pitch(q) * d.x, 0)))
        drop = -crouch - bob * (math.cos(4 * math.pi * p) + 1) / 2
        keys.append((f, "pelvis", (0, 0, drop), (0, lean, sway * math.sin(2 * math.pi * p))))
        keys.append((f, "spine_01", (0, 0, 0), (0, -lean, 0)))
    return keys


def mannequin_clips():
    crouch = 0.32
    clips = {}
    breathe = lambda depth, extra=(): [(0, "spine_03", (0, 0, 0), (0, 0, 0)), (30, "spine_03", (0, 0, 0), (0, -1.5, 0)),
                                       (60, "spine_03", (0, 0, 0), (0, 0, 0)),
                                       (0, "pelvis", (0, 0, -depth), (0, 0, 0)), (60, "pelvis", (0, 0, -depth), (0, 0, 0))]
    def stance(depth, lean, width=1.0):
        keys = []
        for f in (0, 60):
            # Hips sit back a little so the shoulders end up over the front (left) foot.
            keys += [(f, "ik_foot_l", (0.20 * width, 0.04, 0), (0, 0, 10)),
                     (f, "ik_foot_r", (-0.16 * width, -0.08, 0), (0, 0, -35)),
                     (f, "pelvis", (-0.06, 0, -depth), (0, lean, -25)),
                     (f, "spine_01", (0, 0, 0), (0, -lean, 25))]
        keys += [(0, "spine_03", (0, 0, 0), (0, 0, 0)), (30, "spine_03", (0, 0, 0), (0, -1.5, 0)),
                 (60, "spine_03", (0, 0, 0), (0, 0, 0))]
        return keys
    clips["idle"] = stance(0.05, 8)
    clips["crouch_idle"] = stance(crouch, 20, 1.3)
    # Directions: forward +X, left +Y, back -X, right -Y. Side and back steps are shorter.
    directions = {"": ((1, 0), 1.0), "_left": ((0, 1), 0.55), "_back": ((-1, 0), 0.8), "_right": ((0, -1), 0.55)}
    for suffix, (d, scale) in directions.items():
        side = suffix in ("_left", "_right")
        clips["walk" + suffix] = gait(22, 0.75 * scale, 0.10, 0.025, d, lean=4, sway=0 if side else 4)
        clips["run" + suffix] = gait(16, 1.10 * scale, 0.20, 0.05, d, lean=6 if side else 12, sway=0 if side else 7)
        clips["crouch_walk" + suffix] = gait(24, 0.60 * scale, 0.07, 0.015, d, crouch=crouch, lean=18)
    tuck = [(0, "ik_foot_l", (0.06, 0, 0.22), (0, 0, 0)), (0, "ik_foot_r", (-0.08, 0, 0.16), (0, 0, 0)),
            (10, "ik_foot_l", (0.06, 0, 0.22), (0, 0, 0)), (10, "ik_foot_r", (-0.08, 0, 0.16), (0, 0, 0))]
    clips["jump"] = tuck
    clips["fall"] = [(0, "ik_foot_l", (0.10, 0, 0.12), (0, 0, 0)), (0, "ik_foot_r", (-0.10, 0, 0.08), (0, 0, 0)),
                     (20, "ik_foot_l", (0.12, 0, 0.10), (0, 0, 0)), (20, "ik_foot_r", (-0.12, 0, 0.10), (0, 0, 0))]
    clips["land"] = [(0, "pelvis", (0, 0, 0), (0, 0, 0)), (3, "pelvis", (0, 0, -0.14), (0, 0, 0)),
                     (14, "pelvis", (0, 0, 0), (0, 0, 0)),
                     (0, "spine_01", (0, 0, 0), (0, 0, 0)), (3, "spine_01", (0, 0, 0), (0, 10, 0)),
                     (14, "spine_01", (0, 0, 0), (0, 0, 0))]
    # Death: knees give, the body falls backwards and the arms drop away from the weapon.
    clips["death"] = [(0, "pelvis", (0, 0, 0), (0, 0, 0)), (8, "pelvis", (-0.05, 0, -0.30), (0, -15, 0)),
                      (20, "pelvis", (-0.35, 0, -0.80), (0, -80, 0)), (30, "pelvis", (-0.38, 0, -0.84), (0, -86, 0)),
                      (0, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (14, "ik_hand_r", (-0.15, -0.30, -0.35), (0, 0, 0)),
                      (30, "ik_hand_r", (-0.15, -0.35, -0.40), (0, 0, 0)),
                      (0, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (14, "ik_hand_l", (-0.40, 0.45, -0.35), (0, 0, 0)),
                      (30, "ik_hand_l", (-0.42, 0.50, -0.40), (0, 0, 0)),
                      (0, "ik_foot_l", (0, 0, 0), (0, 0, 0)), (20, "ik_foot_l", (0.25, 0.05, 0), (0, 0, 0)),
                      (0, "ik_foot_r", (0, 0, 0), (0, 0, 0)), (20, "ik_foot_r", (0.10, -0.08, 0), (0, 0, 0))]
    # Upper-body actions (played on the engine's upper-body layer over any movement).
    clips["fire"] = [(0, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (1, "ik_hand_r", (-0.035, 0, 0.012), (0, -4, 0)),
                     (6, "ik_hand_r", (0, 0, 0), (0, 0, 0)),
                     (0, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (1, "ik_hand_l", (-0.035, 0, 0.02), (0, 0, 0)),
                     (6, "ik_hand_l", (0, 0, 0), (0, 0, 0)),
                     (0, "spine_03", (0, 0, 0), (0, 0, 0)), (1, "spine_03", (0, 0, 0), (0, -2.5, 0)),
                     (6, "spine_03", (0, 0, 0), (0, 0, 0))]
    mag = (-0.22, -0.02, -0.12)       # left hand from the handguard to the magazine well
    pouch = (-0.45, 0.10, -0.40)      # down to the belt for a fresh magazine
    clips["reload"] = [(0, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (8, "ik_hand_r", (-0.04, 0.03, -0.04), (25, 0, 0)),
                       (46, "ik_hand_r", (-0.04, 0.03, -0.04), (25, 0, 0)), (56, "ik_hand_r", (0, 0, 0), (0, 0, 0)),
                       (0, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (8, "ik_hand_l", mag, (0, 0, 0)),
                       (16, "ik_hand_l", (mag[0], mag[1], mag[2] - 0.08), (0, 0, 0)), (26, "ik_hand_l", pouch, (0, 0, 0)),
                       (36, "ik_hand_l", (mag[0], mag[1], mag[2] - 0.06), (0, 0, 0)), (42, "ik_hand_l", mag, (0, 0, 0)),
                       (52, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (56, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    clips["hit"] = [(0, "spine_03", (0, 0, 0), (0, 0, 0)), (3, "spine_03", (0, 0, 0), (6, -10, 0)),
                    (14, "spine_03", (0, 0, 0), (0, 0, 0)),
                    (0, "neck_01", (0, 0, 0), (0, 0, 0)), (3, "neck_01", (0, 0, 0), (0, -12, 0)),
                    (14, "neck_01", (0, 0, 0), (0, 0, 0))]
    clips["switching"] = [(0, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (6, "ik_hand_r", (-0.10, 0.02, -0.22), (40, 0, 0)),
                          (14, "ik_hand_r", (0, 0, 0), (0, 0, 0)),
                          (0, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (6, "ik_hand_l", (-0.30, 0.05, -0.25), (0, 0, 0)),
                          (14, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    clips.update(weapon_type_clips(clips))
    return clips


# Per-weapon-type upper body: a hold pose plus fire/reload/switching played from that hold.
# Offsets move the hand IK targets from the rest (rifle) grips; rotations are degrees.
HOLDS = {
    # Rifle-class: stock in the shoulder pocket (the rest grips), chest bladed 20 degrees, head
    # turned back to the target and dropped onto the stock (cheek weld).
    "rifle":   {"ik_hand_r": ((0, 0, 0), (0, 0, 0)), "ik_hand_l": ((0, 0, 0), (0, 0, 0)),
                "spine_02": ((0, 0, 0), (0, 10, 0)), "spine_03": ((0, 0, 0), (0, 18, -20)), "neck_01": ((0, 0, 0), (0, 6, 20)),
                "head": ((0, 0, 0), (-8, 10, 0))},
    "shotgun": {"ik_hand_r": ((0, 0, -0.01), (0, 0, 0)), "ik_hand_l": ((-0.04, 0, -0.02), (0, 0, 0)),
                "spine_02": ((0, 0, 0), (0, 10, 0)), "spine_03": ((0, 0, 0), (0, 20, -22)), "neck_01": ((0, 0, 0), (0, 6, 22)),
                "head": ((0, 0, 0), (-8, 10, 0))},
    # Sniper: tighter, lower cheek weld behind the scope.
    "sniper":  {"ik_hand_r": ((0, 0, 0.01), (0, 0, 0)), "ik_hand_l": ((0.02, 0, 0.0), (0, 0, 0)),
                "spine_02": ((0, 0, 0), (0, 10, 0)), "spine_03": ((0, 0, 0), (0, 18, -25)), "neck_01": ((0, 0, 0), (0, 18, 25)),
                "head": ((0, 0, 0), (-10, 16, 0))},
    # Weaver: gun arm nearly straight at eye level, support hand wrapped under it with the elbow
    # bent down (push-pull), chest bladed, head upright over the sights.
    "pistol":  {"ik_hand_r": ((0.38, 0.06, 0.06), (0, 0, 0)), "ik_hand_l": ((0.02, 0.03, 0.03), (0, 0, 0)),
                "spine_02": ((0, 0, 0), (0, 10, 0)), "spine_03": ((0, 0, 0), (0, 14, -18)), "neck_01": ((0, 0, 0), (0, -7, 18)),
                "head": ((0, 0, 0), (0, 2, 0))},
    # Knife: blade low and forward, free arm up as a guard.
    "knife":   {"ik_hand_r": ((0.12, -0.08, -0.29), (0, 10, 0)), "ik_hand_l": ((-0.22, 0.17, -0.14), (0, 0, 0)),
                "spine_02": ((0, 0, 0), (0, 10, 0)), "spine_03": ((0, 0, 0), (0, 16, -15)), "neck_01": ((0, 0, 0), (0, -8, 15)),
                "head": ((0, 0, 0), (0, 0, 0))},
}


def from_hold(kind, keys):
    """Action keys authored relative to a weapon type's hold; hand keys get the hold added and
    both hands are always keyed so the hold never drops out mid-clip."""
    hold = HOLDS[kind]
    last = max(k[0] for k in keys)
    out = []
    for frame, bone, loc, rot in keys:
        if bone in hold:
            (hx, hy, hz), (rx, ry, rz) = hold[bone]
            loc = (loc[0] + hx, loc[1] + hy, loc[2] + hz)
            rot = (rot[0] + rx, rot[1] + ry, rot[2] + rz)
        out.append((frame, bone, loc, rot))
    for bone, (loc, rot) in hold.items():
        if not any(k[1] == bone for k in keys):
            out += [(0, bone, loc, rot), (last, bone, loc, rot)]
    return out


def weapon_type_clips(clips):
    def kick(back, up, pitch, length=6, left=True):
        k = [(0, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (1, "ik_hand_r", (-back, 0, up), (0, -pitch, 0)),
             (length, "ik_hand_r", (0, 0, 0), (0, 0, 0)),
             (0, "spine_03", (0, 0, 0), (0, 0, 0)), (1, "spine_03", (0, 0, 0), (0, -pitch * 0.5, 0)),
             (length, "spine_03", (0, 0, 0), (0, 0, 0))]
        if left:
            k += [(0, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (1, "ik_hand_l", (-back, 0, up), (0, 0, 0)),
                  (length, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
        return k

    def switching():
        return [(0, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (6, "ik_hand_r", (-0.10, 0.02, -0.22), (40, 0, 0)),
                (14, "ik_hand_r", (0, 0, 0), (0, 0, 0)),
                (0, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (6, "ik_hand_l", (-0.30, 0.05, -0.25), (0, 0, 0)),
                (14, "ik_hand_l", (0, 0, 0), (0, 0, 0))]

    hold_pose = lambda: [(0, "spine_03", (0, 0, 0), (0, 0, 0)), (2, "spine_03", (0, 0, 0), (0, 0, 0))]
    pump = [(0, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (8, "ik_hand_l", (0, 0, 0), (0, 0, 0)),
            (12, "ik_hand_l", (-0.10, 0, 0), (0, 0, 0)), (17, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    bolt = [(0, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (1, "ik_hand_r", (-0.05, 0, 0.02), (0, -6, 0)),
            (10, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (14, "ik_hand_r", (-0.02, -0.05, 0.09), (0, 0, 0)),
            (18, "ik_hand_r", (-0.02, -0.07, 0.11), (-40, 0, 0)), (23, "ik_hand_r", (-0.10, -0.07, 0.11), (-40, 0, 0)),
            (28, "ik_hand_r", (-0.02, -0.07, 0.11), (-40, 0, 0)), (31, "ik_hand_r", (-0.02, -0.05, 0.09), (0, 0, 0)),
            (38, "ik_hand_r", (0, 0, 0), (0, 0, 0)),
            (0, "spine_03", (0, 0, 0), (0, 0, 0)), (1, "spine_03", (0, 0, 0), (0, -4, 0)), (10, "spine_03", (0, 0, 0), (0, 0, 0))]
    port = (-0.12, -0.06, -0.10)         # left hand from the pump to the loading port
    belt = (-0.40, 0.10, -0.35)
    shells = [(0, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (4, "ik_hand_r", (0, 0, 0), (-20, 0, 0)),
              (0, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (80, "ik_hand_r", (0, 0, 0), (-20, 0, 0)),
              (90, "ik_hand_r", (0, 0, 0), (0, 0, 0))]
    for i in range(4):
        f = 6 + i * 20
        shells += [(f, "ik_hand_l", belt, (0, 0, 0)), (f + 10, "ik_hand_l", port, (0, 0, 0)),
                   (f + 14, "ik_hand_l", (port[0] - 0.03, port[1], port[2] + 0.02), (0, 0, 0))]
    shells += [(90, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    pistol_reload = [(0, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (8, "ik_hand_r", (-0.08, 0, -0.04), (0, 0, 20)),
                     (34, "ik_hand_r", (-0.08, 0, -0.04), (0, 0, 20)), (42, "ik_hand_r", (0, 0, 0), (0, 0, 0)),
                     (0, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (12, "ik_hand_l", (-0.40, 0.15, -0.30), (0, 0, 0)),
                     (24, "ik_hand_l", (-0.10, -0.02, -0.12), (0, 0, 0)), (30, "ik_hand_l", (-0.08, -0.02, -0.06), (0, 0, 0)),
                     (42, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    slash = [(0, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (3, "ik_hand_r", (0.0, -0.12, 0.28), (0, -30, -30)),
             (7, "ik_hand_r", (0.25, 0.25, 0.05), (0, 20, 50)), (10, "ik_hand_r", (0.20, 0.25, 0.0), (0, 20, 45)),
             (16, "ik_hand_r", (0, 0, 0), (0, 0, 0)),
             (0, "spine_03", (0, 0, 0), (0, 0, 0)), (3, "spine_03", (0, 0, 0), (0, 0, -15)),
             (7, "spine_03", (0, 0, 0), (0, 4, 20)), (16, "spine_03", (0, 0, 0), (0, 0, 0))]
    actions = {
        "rifle":   {"fire": clips["fire"], "reload": clips["reload"]},
        "shotgun": {"fire": kick(0.06, 0.02, 7, 8, left=False) + pump, "reload": shells},
        "sniper":  {"fire": bolt, "reload": clips["reload"]},
        "pistol":  {"fire": kick(0.025, 0.02, 8, 5), "reload": pistol_reload},
        "knife":   {"fire": slash},
    }
    out = {}
    for kind, acts in actions.items():
        out["hold_" + kind] = from_hold(kind, hold_pose())
        out["switching_" + kind] = from_hold(kind, switching())
        for action, keys in acts.items():
            out[f"{action}_{kind}"] = from_hold(kind, keys)
    return out


CONTROLS = ("pelvis", "spine_01", "spine_02", "spine_03", "neck_01", "head",
            "ik_hand_r", "ik_hand_l", "ik_foot_l", "ik_foot_r")


def animate_character(arm, clips):
    """One NLA track per clip. Every control is keyed in every clip (rest where unspecified), so no
    pose leaks between clips. Offsets are converted from character space to bone-local space."""
    from mathutils import Euler, Matrix
    arm.animation_data_create()
    bpy.context.scene.render.fps = CHAR_FPS
    for name, keys in clips.items():
        act = bpy.data.actions.new(name)
        arm.animation_data.action = act
        last = max(k[0] for k in keys)
        keyed = {k[1] for k in keys}
        keys = list(keys) + [(f, b, (0, 0, 0), (0, 0, 0)) for b in CONTROLS if b not in keyed for f in (0, last)]
        for frame, bone, loc, rot in sorted(keys, key=lambda k: k[0]):
            pb = arm.pose.bones[bone]
            basis = pb.bone.matrix_local.to_3x3()
            inv = basis.inverted()
            pb.rotation_mode = 'QUATERNION'
            pb.location = inv @ Vector(loc)
            world = Euler(tuple(math.radians(r) for r in rot), 'XYZ').to_matrix()
            pb.rotation_quaternion = (inv @ world @ basis).to_quaternion()
            pb.keyframe_insert("location", frame=frame)
            pb.keyframe_insert("rotation_quaternion", frame=frame)
        track = arm.animation_data.nla_tracks.new()
        track.name = name
        track.strips.new(name, 0, act)
        arm.animation_data.action = None


def mannequin_rig():
    """Shared starter rig (skeleton and IK limbs); the default and the team characters use it."""
    reset()
    bpy.ops.object.armature_add(location=(0, 0, 0))
    arm = bpy.context.active_object
    arm.name = "mannequin_rig"
    bpy.ops.object.mode_set(mode='EDIT')
    eb = arm.data.edit_bones
    eb.remove(eb[0])
    mannequin_skeleton(eb)
    bpy.ops.object.mode_set(mode='POSE')
    for side in ("l", "r"):
        ik = arm.pose.bones["lowerarm_" + side].constraints.new('IK')
        ik.target, ik.subtarget = arm, "ik_hand_" + side
        ik.pole_target, ik.pole_subtarget = arm, "pole_arm_" + side
        ik.pole_angle, ik.chain_count = math.pi, 2  # elbows down and out
        cr = arm.pose.bones["hand_" + side].constraints.new('COPY_ROTATION')
        cr.target, cr.subtarget = arm, "ik_hand_" + side
        ik = arm.pose.bones["calf_" + side].constraints.new('IK')
        ik.target, ik.subtarget = arm, "ik_foot_" + side
        ik.pole_target, ik.pole_subtarget = arm, "pole_leg_" + side
        ik.pole_angle, ik.chain_count = 0.0, 2
        cr = arm.pose.bones["foot_" + side].constraints.new('COPY_ROTATION')
        cr.target, cr.subtarget = arm, "ik_foot_" + side
    bpy.ops.object.mode_set(mode='OBJECT')
    return arm


def build_mannequin():
    arm = mannequin_rig()
    mats = {k: material("os_mannequin_" + k, c, 0.55) for k, c in MANNEQUIN.items()}
    body = mannequin_body(arm, mats)
    clips = mannequin_clips()
    animate_character(arm, clips)

    # Sanity report: elbows should sit below and outside the hands, knees in front of the shins.
    arm.animation_data.action = bpy.data.actions["idle"]
    bpy.context.scene.frame_set(0)
    bpy.context.view_layer.update()
    for b in ("lowerarm_r", "lowerarm_l", "hand_r", "calf_l", "foot_l", "weapon_socket"):
        pb = arm.pose.bones[b]
        print("pose", b, tuple(round(v, 3) for v in pb.head), "y-axis", tuple(round(v, 2) for v in pb.matrix.col[1][:3]))
    arm.animation_data.action = None

    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import openstrike_addon as addon
    print("wrote", os.path.relpath(addon.export_glb([arm, body], "character", "default", os.path.join(ROOT, "assets")), ROOT))
    print("character clips:", list(clips))


# Team characters: the shared rig, dressed in the viewmodel sleeve colours so first and third
# person read as one set. Ids match the client's slots: attacker = slot 0 (Terrorists), defender =
# slot 1 (Counter-Terrorists). Each team is built in its own run (textures are named per asset).
TEAM_CHARACTERS = {
    "attacker": {"team": "t", "gear": (0.20, 0.14, 0.07), "rough": 0.66, "seed": 61},
    "defender": {"team": "ct", "gear": (0.08, 0.11, 0.18), "rough": 0.62, "seed": 59},
}


def build_team_character(asset_id):
    spec = TEAM_CHARACTERS[asset_id]
    arm = mannequin_rig()
    mats = {
        "body": viewmodel_sleeve_material(spec["team"]),  # torso and arms
        "head": material("skin", (0.55, 0.40, 0.31), 0.5),
        "joints": material("joints", MANNEQUIN["joints"], 0.55),
        "gear": textured_material("gear", spec["gear"], 0.0, spec["rough"], spec["seed"], wear=0.2),
    }
    body = mannequin_body(arm, mats)
    animate_character(arm, mannequin_clips())
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import openstrike_addon as addon
    print("wrote", os.path.relpath(addon.export_glb([arm, body], "character", asset_id, os.path.join(ROOT, "assets")), ROOT))


# --- Weapons (built from primitives; world space = barrel -X, up +Z, grip at origin) ---------

def box(name, size, location, mat, rotation=(0.0, 0.0, 0.0)):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=location, rotation=rotation)
    o = bpy.context.active_object
    o.name = name
    o.scale = size
    o.data.materials.append(mat)
    return o


def soften(parts):
    """Round the corners of every plain cube part (the weapon builders' `box`): a 3-segment bevel
    on all edges, scale baked first so the width is in metres. Cylinders and imported meshes are
    left alone. Extents do not change, so hold points and lengths stay valid."""
    for o in parts:
        if o.type != 'MESH' or len(o.data.polygons) != 6 or len(o.data.vertices) != 8:
            continue
        o.data.transform(Matrix.Diagonal((*o.scale, 1.0)))
        dims = [abs(c) for c in o.scale]
        o.scale = (1.0, 1.0, 1.0)
        bm = bmesh.new()
        bm.from_mesh(o.data)
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=min(0.003, min(dims) * 0.25), segments=3,
                        affect='EDGES', profile=0.5)
        bm.to_mesh(o.data)
        bm.free()
    return parts


def cylinder(name, radius, length, location, mat, axis='X', vertices=16):
    rotation = {'X': (0.0, math.pi / 2, 0.0), 'Y': (math.pi / 2, 0.0, 0.0), 'Z': (0.0, 0.0, 0.0)}[axis]
    bpy.ops.mesh.primitive_cylinder_add(vertices=vertices, radius=radius, depth=length,
                                        location=location, rotation=rotation)
    o = bpy.context.active_object
    o.name = name
    o.data.materials.append(mat)
    return o


def _join_operator():
    # The live session rejects object.join without a 3D viewport context; headless has none.
    area = next((a for a in bpy.context.screen.areas if a.type == 'VIEW_3D'), None) if bpy.context.screen else None
    if area is None:
        bpy.ops.object.join()
        return
    region = next(r for r in area.regions if r.type == 'WINDOW')
    with bpy.context.temp_override(area=area, region=region):
        bpy.ops.object.join()


def join(objs, name):
    active = bpy.context.view_layer.objects.active
    if active and active.mode != 'OBJECT':
        bpy.ops.object.mode_set(mode='OBJECT')  # join needs Object mode; exterior build leaves Edit
    select_only(objs)
    _join_operator()
    o = bpy.context.view_layer.objects.active
    o.name = name
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    bpy.ops.object.shade_flat()
    return o


def noise(size, cells, seed):
    """Smooth value noise in [0, 1]: random grid upsampled bilinearly."""
    import numpy as np
    rng = np.random.default_rng(seed)
    grid = rng.random((cells + 1, cells + 1))
    t = np.linspace(0, cells, size, endpoint=False)
    i = t.astype(int); f = t - i
    f = f * f * (3 - 2 * f)
    a = grid[i][:, i]; b = grid[i][:, i + 1]; c = grid[i + 1][:, i]; d = grid[i + 1][:, i + 1]
    fx = f[None, :]; fy = f[:, None]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


def image_from(name, rgb, non_color=False):
    import numpy as np
    size = rgb.shape[0]
    img = bpy.data.images.new(name, size, size, alpha=True)
    if non_color:  # set before writing pixels: changing it afterwards resets a generated image
        img.colorspace_settings.name = 'Non-Color'
    px = np.ones((size, size, 4), dtype=np.float32)
    px[:, :, :3] = rgb
    img.pixels.foreach_set(px.ravel())
    img.pack()
    return img


def textured_material(name, base_rgb, metallic, rough_base, seed, wear=0.0):
    """Principled material with base colour, roughness and normal images (what an artist
    would paint in Substance/Blender); the add-on turns these into engine layer files."""
    import numpy as np
    size = 512
    height = 0.5 * noise(size, 128, seed) + 0.3 * noise(size, 32, seed + 1) + 0.2 * noise(size, 256, seed + 2)
    scratches = np.clip((noise(size, 96, seed + 3) - 0.78) * 6.0, 0.0, 1.0) * wear
    base = np.array(base_rgb, dtype=np.float32)[None, None, :] * (0.9 + 0.2 * height[:, :, None])
    base = base * (1 - scratches[:, :, None]) + np.float32(0.55) * scratches[:, :, None]
    rough = np.clip(rough_base + 0.25 * (height - 0.5) - 0.3 * scratches, 0.05, 1.0)
    gy, gx = np.gradient(height * 0.9)  # gentle cast/moulded surface relief
    n = np.stack([-gx, gy, np.ones_like(gx)], axis=2)  # OpenGL (Blender) convention
    n /= np.linalg.norm(n, axis=2, keepdims=True)
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nodes, links = m.node_tree.nodes, m.node_tree.links
    bsdf = nodes.get("Principled BSDF")
    tex = nodes.new("ShaderNodeTexImage"); tex.image = image_from(name + "_base", base)
    links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    rtex = nodes.new("ShaderNodeTexImage"); rtex.image = image_from(name + "_rough", np.repeat(rough[:, :, None], 3, 2), True)
    links.new(rtex.outputs["Color"], bsdf.inputs["Roughness"])
    ntex = nodes.new("ShaderNodeTexImage"); ntex.image = image_from(name + "_normal", n * 0.5 + 0.5, True)
    nmap = nodes.new("ShaderNodeNormalMap")
    links.new(ntex.outputs["Color"], nmap.inputs["Color"])
    links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
    bsdf.inputs["Metallic"].default_value = metallic
    m.diffuse_color = (*base_rgb, 1.0)
    return m


def viewmodel_sleeve_material(team):
    if team == "ct":
        name, color, seed = "os_viewmodel_sleeve_ct", (0.16, 0.22, 0.34), 83
    elif team == "t":
        name, color, seed = "os_viewmodel_sleeve_t", (0.28, 0.30, 0.17), 97
    else:
        raise ValueError(f"unknown viewmodel sleeve team: {team}")
    existing = bpy.data.materials.get(name)
    if existing is not None:
        return existing

    import numpy as np

    size = 512
    y, x = np.mgrid[0:size, 0:size].astype(np.float32) / size
    broad = noise(size, 24, seed)
    fine = noise(size, 192, seed + 1)
    weave = 0.5 * (
        np.sin(2.0 * math.pi * 64.0 * x) + np.sin(2.0 * math.pi * 64.0 * y)
    )
    height = 0.25 * noise(size, 128, seed + 2) + 0.25 * fine
    height += 0.50 * (weave + 1.0) * 0.5
    shade = 0.96 + 0.05 * (broad - 0.5) + 0.02 * weave + 0.015 * (fine - 0.5)
    base = np.clip(np.asarray(color, dtype=np.float32)[None, None, :] * shade[:, :, None], 0, 1)
    rough = np.clip(0.88 + 0.05 * (broad - 0.5) + 0.02 * weave, 0.05, 1.0)
    gy, gx = np.gradient(height)
    normal = np.stack([-gx * 0.8, gy * 0.8, np.ones_like(gx)], axis=2)
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)

    sleeve = bpy.data.materials.new(name)
    sleeve.use_nodes = True
    nodes, links = sleeve.node_tree.nodes, sleeve.node_tree.links
    bsdf = nodes.get("Principled BSDF")
    base_texture = nodes.new("ShaderNodeTexImage")
    base_texture.image = image_from(name + "_base", base)
    links.new(base_texture.outputs["Color"], bsdf.inputs["Base Color"])
    rough_texture = nodes.new("ShaderNodeTexImage")
    rough_texture.image = image_from(
        name + "_rough", np.repeat(rough[:, :, None], 3, axis=2), True
    )
    links.new(rough_texture.outputs["Color"], bsdf.inputs["Roughness"])
    normal_texture = nodes.new("ShaderNodeTexImage")
    normal_texture.image = image_from(name + "_normal", normal * 0.5 + 0.5, True)
    normal_map = nodes.new("ShaderNodeNormalMap")
    links.new(normal_texture.outputs["Color"], normal_map.inputs["Color"])
    links.new(normal_map.outputs["Normal"], bsdf.inputs["Normal"])
    bsdf.inputs["Metallic"].default_value = 0.0
    sleeve.diffuse_color = (*color, 1.0)
    return sleeve


def viewmodel_sleeve_detail_material(team):
    if team == "ct":
        name, color = "patch_viewmodel_sleeve_ct", (0.12, 0.17, 0.26)
    elif team == "t":
        name, color = "patch_viewmodel_sleeve_t", (0.21, 0.23, 0.13)
    else:
        raise ValueError(f"unknown viewmodel sleeve team: {team}")
    detail = bpy.data.materials.get(name)
    if detail is None:
        detail = material(name, color, 0.98)
    bsdf = detail.node_tree.nodes.get("Principled BSDF")
    if bsdf is not None:
        bsdf.inputs["Specular IOR Level"].default_value = 0.1
    return detail


def finish_material(name, kind, base_rgb, metallic, rough_base, seed):
    """Gold-standard weapon finish (512 px base/roughness/normal), by surface kind:
    'blued' polished steel with lengthwise polish lines, 'wood' varnished grain with growth rings,
    'checkered' moulded bakelite/polymer with a diamond grip pattern, 'matte' stamped/moulded."""
    import numpy as np
    size = 512
    y, x = np.mgrid[0:size, 0:size].astype(np.float32) / size
    n1, n2 = noise(size, 64, seed), noise(size, 16, seed + 1)
    if kind == "blued":
        streak = np.repeat(noise(size, 4, seed + 2)[:1], size, 0)  # polish lines run along U
        height = 0.02 * n1 + 0.03 * streak  # polished: almost no relief, or it reads as blotches
        shade = 0.95 + 0.08 * streak + 0.03 * (n1 - 0.5)
        rough = rough_base + 0.12 * (n2 - 0.5) - 0.08 * streak
    elif kind == "wood":
        warp = 0.08 * noise(size, 128, seed + 3) + 0.02 * n2
        rings = 0.5 + 0.5 * np.sin(2 * np.pi * (y * 9.0 + warp * 6.0))
        fibre = np.repeat(noise(size, 3, seed + 4)[:1], size, 0)  # fine pores along the grain
        grain = np.clip(0.6 * rings ** 3 + 0.4 * fibre, 0, 1)
        height = 0.25 * grain
        shade = 1.12 - 0.42 * grain + 0.08 * (n1 - 0.5)
        rough = rough_base + 0.15 * grain
    elif kind == "checkered":
        d = 0.5 + 0.25 * (np.abs(((x + y) * 48) % 1 - 0.5) + np.abs(((x - y) * 48) % 1 - 0.5))
        height = 0.6 * d + 0.05 * n1
        shade = 0.95 + 0.1 * (d - 0.75) + 0.05 * (n1 - 0.5)
        rough = rough_base + 0.15 * (d - 0.75)
    else:
        height = 0.2 * n1 + 0.1 * n2
        shade = 0.95 + 0.1 * (n1 - 0.5)
        rough = rough_base + 0.1 * (n2 - 0.5)
    base = np.clip(np.array(base_rgb, dtype=np.float32)[None, None, :] * shade[:, :, None], 0, 1)
    rough = np.clip(rough, 0.05, 1.0)
    gy, gx = np.gradient(height)
    nrm = np.stack([-gx * 4, gy * 4, np.ones_like(gx)], axis=2)
    nrm /= np.linalg.norm(nrm, axis=2, keepdims=True)
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nodes, links = m.node_tree.nodes, m.node_tree.links
    bsdf = nodes.get("Principled BSDF")
    tex = nodes.new("ShaderNodeTexImage"); tex.image = image_from(name + "_base", base)
    links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    rtex = nodes.new("ShaderNodeTexImage"); rtex.image = image_from(name + "_rough", np.repeat(rough[:, :, None], 3, 2), True)
    links.new(rtex.outputs["Color"], bsdf.inputs["Roughness"])
    ntex = nodes.new("ShaderNodeTexImage"); ntex.image = image_from(name + "_normal", nrm * 0.5 + 0.5, True)
    nmap = nodes.new("ShaderNodeNormalMap")
    links.new(ntex.outputs["Color"], nmap.inputs["Color"])
    links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
    bsdf.inputs["Metallic"].default_value = metallic
    m.diffuse_color = (*base_rgb, 1.0)
    return m


def finish_materials():
    """Material set for traced (gold-standard) weapons; keys are the specs' 'mat' names."""
    return {"metal": finish_material("os_blued", "blued", (0.045, 0.048, 0.056), 1.0, 0.38, 11),
            "steel": finish_material("os_steel_grey", "matte", (0.09, 0.095, 0.10), 0.9, 0.55, 13),
            "wood": finish_material("os_wood", "wood", (0.40, 0.14, 0.05), 0.0, 0.38, 37),
            "bakelite": finish_material("os_bakelite", "checkered", (0.36, 0.11, 0.04), 0.0, 0.42, 29),
            "polymer": finish_material("os_polymer", "matte", (0.06, 0.058, 0.055), 0.0, 0.72, 23),
            "green": finish_material("os_green_polymer", "matte", (0.10, 0.13, 0.07), 0.0, 0.7, 41),
            "accent": material("os_weapon_accent", (0.55, 0.36, 0.12), 0.5),
            "blade": material("os_weapon_blade", (0.6, 0.62, 0.65), 0.25, 1.0)}


def textured_weapon_materials():
    return {"metal": textured_material("metal", (0.05, 0.052, 0.056), 1.0, 0.38, 11, wear=0.6),
            "wood": textured_material("wood", (0.30, 0.14, 0.06), 0.0, 0.55, 37),
            "polymer": textured_material("polymer", (0.07, 0.068, 0.062), 0.0, 0.72, 23),
            "accent": material("os_weapon_accent", (0.55, 0.36, 0.12), 0.5),
            "blade": material("os_weapon_blade", (0.6, 0.62, 0.65), 0.25, 1.0),
            "green": textured_material("green_polymer", (0.10, 0.13, 0.07), 0.0, 0.7, 41)}


def unwrap(obj, cube_size=0.25):
    select_only([obj])
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.cube_project(cube_size=cube_size)
    bpy.ops.object.mode_set(mode='OBJECT')


def rifle_parts(m):
    """Original 5.56 carbine for the defender rifle (M4A4 role): polymer stock, straight
    magazine, flat-top rail, birdcage muzzle. Barrel -X, up +Z, origin at the grip. Overall
    length stays with the previous rifle so the SMG and LMG span checks still hold. Moving
    parts are named 'magazine*' and 'bolt*' so the viewmodel rig can skin them."""
    p = m["polymer"]
    return [
        box("receiver", (0.28, 0.046, 0.062), (-0.08, 0, 0.048), m["metal"]),
        box("rail", (0.40, 0.026, 0.012), (-0.18, 0, 0.086), m["metal"]),
        box("trigger_guard", (0.08, 0.012, 0.01), (-0.03, 0, -0.002), m["metal"]),
        box("trigger", (0.008, 0.006, 0.022), (-0.02, 0, 0.006), m["metal"]),
        box("handguard", (0.26, 0.046, 0.046), (-0.40, 0, 0.046), p),
        cylinder("barrel", 0.009, 0.30, (-0.66, 0, 0.05), m["metal"]),
        cylinder("muzzle", 0.014, 0.07, (-0.86, 0, 0.05), m["metal"]),
        box("front_sight", (0.02, 0.014, 0.04), (-0.52, 0, 0.095), m["metal"]),
        box("rear_sight", (0.028, 0.018, 0.016), (-0.24, 0, 0.10), m["metal"]),
        box("grip", (0.042, 0.036, 0.11), (0.02, 0, -0.03), p, (0, math.radians(18), 0)),
        box("stock", (0.24, 0.038, 0.065), (0.20, 0, 0.03), p),
        box("stock_butt", (0.025, 0.045, 0.13), (0.36, 0, 0.0), p),
        box("bolt_handle", (0.018, 0.042, 0.012), (0.04, 0.04, 0.072), m["metal"]),
        box("magazine", (0.038, 0.026, 0.17), (-0.12, 0, -0.045), m["metal"]),
    ]


def build_rifle(m):
    return join(rifle_parts(m), "rifle")


def shotgun_parts(m):
    """Mossberg 590A1-style pump shotgun with an 18.5-inch barrel and synthetic furniture."""
    w = m["polymer"]
    parts = [
        box("receiver", (0.24, 0.05, 0.075), (-0.10, 0, 0.05), m["metal"]),
        cylinder("receiver_top", 0.025, 0.24, (-0.10, 0, 0.088), m["metal"]),
        box("ejection_port", (0.07, 0.004, 0.03), (-0.09, 0.026, 0.065), m["polymer"]),
        box("loading_port", (0.08, 0.03, 0.004), (-0.12, 0, 0.011), m["polymer"]),
        box("trigger_guard", (0.08, 0.012, 0.01), (-0.04, 0, -0.005), m["metal"]),
        box("trigger", (0.008, 0.006, 0.025), (-0.03, 0, 0.005), m["metal"]),
        cylinder("barrel", 0.014, 0.47, (-0.455, 0, 0.075), m["metal"]),
        box("barrel_rib", (0.44, 0.008, 0.006), (-0.45, 0, 0.094), m["metal"]),
        box("front_bead", (0.008, 0.008, 0.008), (-0.695, 0, 0.1), m["accent"]),
        cylinder("tube_magazine", 0.012, 0.40, (-0.42, 0, 0.042), m["metal"]),
        cylinder("tube_cap", 0.015, 0.03, (-0.635, 0, 0.042), m["metal"]),
        box("barrel_clamp", (0.02, 0.03, 0.05), (-0.60, 0, 0.06), m["metal"]),
        box("pump", (0.16, 0.055, 0.045), (-0.31, 0, 0.04), w),
        box("grip", (0.045, 0.04, 0.12), (0.02, 0, -0.035), m["polymer"], (0, math.radians(18), 0)),
        box("stock", (0.24, 0.042, 0.08), (0.17, 0, 0.03), m["polymer"], (0, math.radians(5), 0)),
        box("stock_pad", (0.02, 0.046, 0.13), (0.29, 0, 0.015), m["polymer"]),
        box("rear_sight_base", (0.04, 0.02, 0.016), (-0.02, 0, 0.115), m["metal"]),
        box("rear_sight_aperture", (0.012, 0.012, 0.02), (-0.02, 0, 0.13), m["metal"]),
        box("safety", (0.025, 0.018, 0.008), (0.055, 0, 0.095), m["metal"]),
    ]
    for i in range(6):  # grip grooves on the fore-end
        parts.append(box(f"pump_rib_{i}", (0.008, 0.058, 0.04), (-0.25 - i * 0.022, 0, 0.04), w))
    return parts


def build_shotgun(m):
    return join(shotgun_parts(m), "shotgun")


def smg_parts(m):
    """Full-size IMI Uzi-style submachine gun with a folded stock and 10-inch barrel."""
    p = m["polymer"]
    parts = [
        box("receiver", (0.22, 0.040, 0.058), (-0.055, 0, 0.038), m["metal"]),
        box("top_cover", (0.19, 0.034, 0.010), (-0.05, 0, 0.074), m["metal"]),
        box("barrel_sleeve", (0.10, 0.036, 0.038), (-0.16, 0, 0.040), m["metal"]),
        cylinder("barrel", 0.0075, 0.26, (-0.22, 0, 0.040), m["metal"]),
        box("front_sight", (0.010, 0.008, 0.024), (-0.34, 0, 0.073), m["metal"]),
        box("rear_sight", (0.016, 0.014, 0.010), (0.02, 0, 0.078), m["metal"]),
        box("grip", (0.038, 0.030, 0.095), (0.02, 0, -0.028), p, (0, math.radians(12), 0)),
        box("trigger_guard", (0.055, 0.010, 0.008), (-0.025, 0, -0.002), m["metal"]),
        box("trigger", (0.006, 0.005, 0.018), (-0.018, 0, 0.006), m["metal"]),
        box("magazine", (0.028, 0.020, 0.15), (-0.015, 0, -0.065), m["metal"]),
        box("magazine_base", (0.032, 0.024, 0.010), (-0.015, 0, -0.145), p),
        box("charging_knob", (0.045, 0.010, 0.012), (-0.04, 0, 0.084), m["metal"]),
        box("stock_hinge", (0.018, 0.018, 0.018), (0.06, 0.018, 0.028), m["metal"]),
        box("stock_arm", (0.08, 0.010, 0.010), (0.08, 0.04, 0.028), m["metal"]),
        box("stock_wire", (0.010, 0.14, 0.010), (0.11, 0.09, 0.018), m["metal"]),
    ]
    for i in range(4):
        parts.append(box(f"receiver_rib_{i}", (0.018, 0.004, 0.026), (-0.12 - i * 0.024, 0.022, 0.040), m["metal"]))
    return parts


def lmg_parts(m):
    """FN M249 SAW-style light machine gun with an 18.5-inch barrel, feed box, and bipod."""
    p = m["green"]
    parts = [
        box("receiver", (0.24, 0.058, 0.072), (-0.05, 0, 0.046), m["metal"]),
        box("feed_cover", (0.10, 0.07, 0.04), (-0.07, 0.01, 0.09), m["metal"]),
        box("feed_tray", (0.12, 0.045, 0.01), (-0.10, 0.0, 0.105), m["metal"]),
        cylinder("barrel", 0.012, 0.465, (-0.455, 0, 0.055), m["metal"]),
        cylinder("heat_shield", 0.022, 0.34, (-0.44, 0, 0.055), p),
        box("muzzle", (0.05, 0.032, 0.032), (-0.6975, 0, 0.055), m["metal"]),
        box("front_sight", (0.016, 0.012, 0.045), (-0.62, 0, 0.095), m["metal"]),
        box("carry_handle", (0.18, 0.012, 0.035), (-0.05, 0, 0.125), m["metal"]),
        box("carry_post_f", (0.012, 0.012, 0.04), (-0.14, 0, 0.10), m["metal"]),
        box("carry_post_r", (0.012, 0.012, 0.04), (0.04, 0, 0.10), m["metal"]),
        box("grip", (0.046, 0.038, 0.11), (0.02, 0, -0.032), p, (0, math.radians(16), 0)),
        box("trigger_guard", (0.07, 0.012, 0.010), (-0.03, 0, 0.0), m["metal"]),
        box("stock_strut", (0.22, 0.012, 0.012), (0.18, 0, 0.045), m["metal"]),
        box("stock_strut_low", (0.22, 0.012, 0.012), (0.18, 0, 0.0), m["metal"]),
        box("buttstock", (0.022, 0.042, 0.11), (0.299, 0, 0.02), p),
        box("magazine_box", (0.10, 0.075, 0.12), (-0.10, 0.065, -0.035), m["metal"]),
        box("magazine_lid", (0.11, 0.078, 0.012), (-0.10, 0.065, 0.031), m["metal"]),
        box("feed_latch", (0.02, 0.02, 0.04), (-0.05, 0.04, 0.05), m["metal"]),
        box("bolt_handle", (0.04, 0.032, 0.012), (0.04, 0.045, 0.07), m["metal"]),
        box("bipod_head", (0.03, 0.03, 0.02), (-0.57, 0, 0.02), m["metal"]),
        box("bipod_leg_l", (0.012, 0.012, 0.16), (-0.59, -0.045, -0.05), m["metal"],
            (0, math.radians(10), math.radians(-14))),
        box("bipod_leg_r", (0.012, 0.012, 0.16), (-0.59, 0.045, -0.05), m["metal"],
            (0, math.radians(10), math.radians(14))),
    ]
    for i in range(7):
        parts.append(box(f"slot_{i}", (0.024, 0.004, 0.03), (-0.30 - i * 0.035, 0.022, 0.055), m["metal"]))
    return parts


def pistol_parts(m):
    """Original polymer-frame 9 mm service pistol. 'slide*' parts recoil on their own bone and
    'magazine*' parts drop out of the grip. World space: barrel -X, up +Z, origin at the grip."""
    parts = [
        box("slide", (0.19, 0.03, 0.035), (-0.06, 0, 0.055), m["metal"]),
        box("slide_rear_sight", (0.012, 0.024, 0.008), (0.025, 0, 0.076), m["metal"]),
        box("slide_front_sight", (0.01, 0.006, 0.008), (-0.14, 0, 0.076), m["accent"]),
        cylinder("muzzle", 0.007, 0.012, (-0.16, 0, 0.055), m["metal"]),
        box("frame", (0.16, 0.028, 0.025), (-0.05, 0, 0.025), m["polymer"]),
        box("rail", (0.05, 0.024, 0.01), (-0.10, 0, 0.008), m["polymer"]),
        box("grip", (0.045, 0.03, 0.10), (0.02, 0, -0.025), m["polymer"], (0, math.radians(15), 0)),
        box("guard", (0.05, 0.01, 0.01), (-0.04, 0, -0.005), m["polymer"]),
        box("trigger", (0.006, 0.006, 0.02), (-0.03, 0, 0.005), m["metal"]),
        box("magazine", (0.034, 0.024, 0.105), (0.028, 0, -0.035), m["metal"], (0, math.radians(15), 0)),
        box("magazine_base", (0.04, 0.032, 0.01), (0.04, 0, -0.088), m["polymer"], (0, math.radians(15), 0)),
    ]
    return parts


def build_pistol(m):
    return join(pistol_parts(m), "pistol")


def sniper_parts(m):
    """Original bolt-action .338-class sniper rifle: heavy fluted barrel with brake, long receiver,
    scope on rings, detachable box magazine, polymer stock with cheek riser. 'bolt*' parts cycle on
    their own bone (handle on the right), 'magazine*' parts drop. Barrel -X, up +Z, grip at origin."""
    p = m["polymer"]
    parts = [
        box("receiver", (0.26, 0.05, 0.06), (-0.12, 0, 0.05), m["metal"]),
        cylinder("barrel", 0.015, 0.62, (-0.56, 0, 0.055), m["metal"]),
        cylinder("brake", 0.022, 0.07, (-0.90, 0, 0.055), m["metal"]),
        box("forend", (0.36, 0.06, 0.06), (-0.40, 0, 0.03), p),
        box("grip", (0.045, 0.04, 0.12), (0.02, 0, -0.035), p, (0, math.radians(18), 0)),
        box("trigger_guard", (0.08, 0.012, 0.01), (-0.04, 0, -0.005), m["metal"]),
        box("stock", (0.32, 0.045, 0.09), (0.21, 0, 0.03), p, (0, math.radians(4), 0)),
        box("cheek_riser", (0.16, 0.04, 0.03), (0.18, 0, 0.09), p),
        box("butt_pad", (0.02, 0.05, 0.14), (0.38, 0, 0.02), m["polymer"]),
        cylinder("scope_tube", 0.016, 0.30, (-0.12, 0, 0.13), m["metal"]),
        cylinder("scope_objective", 0.026, 0.09, (-0.30, 0, 0.13), m["metal"]),
        cylinder("scope_eyepiece", 0.021, 0.07, (0.06, 0, 0.13), m["metal"]),
        box("scope_turret", (0.025, 0.025, 0.03), (-0.12, 0, 0.155), m["metal"]),
        box("scope_ring_front", (0.015, 0.035, 0.05), (-0.20, 0, 0.1), m["metal"]),
        box("scope_ring_rear", (0.015, 0.035, 0.05), (-0.04, 0, 0.1), m["metal"]),
        box("magazine", (0.08, 0.035, 0.06), (-0.12, 0, -0.01), m["metal"]),
        box("bolt_body", (0.10, 0.02, 0.02), (0.02, 0.02, 0.07), m["metal"]),
        box("bolt_handle", (0.012, 0.05, 0.012), (0.0, 0.05, 0.07), m["metal"]),
        box("bolt_knob", (0.022, 0.022, 0.022), (0.0, 0.08, 0.07), m["metal"]),
    ]
    for i in range(4):  # barrel flutes
        parts.append(box(f"flute_{i}", (0.42, 0.004, 0.004), (-0.56, 0.014 if i < 2 else -0.014, 0.05 + 0.01 * (i % 2)), m["polymer"]))
    return parts


def build_sniper(m):
    return join(sniper_parts(m), "sniper")


def knife_parts(m):
    """Original fixed-blade utility knife: drop-point blade, steel guard, polymer handle.
    World space: blade -X, edge down, origin near the handle centre."""
    return [
        box("handle", (0.11, 0.025, 0.03), (0.04, 0, 0), m["polymer"]),
        box("guard", (0.012, 0.03, 0.05), (-0.02, 0, 0), m["metal"]),
        box("blade", (0.17, 0.004, 0.035), (-0.11, 0, 0.004), m["blade"]),
        box("tip", (0.04, 0.004, 0.02), (-0.205, 0, 0.012), m["blade"], (0, math.radians(25), 0)),
        box("pommel", (0.015, 0.028, 0.032), (0.10, 0, 0), m["metal"]),
    ]


def build_knife(m):
    return join(knife_parts(m), "knife")


def zeus_parts(m):
    """TASER X26-style electronic control device with its cartridge head, controls, and grip."""
    p = m["polymer"]
    parts = [
        box("body", (0.075, 0.040, 0.042), (-0.005, 0, 0.032), p),
        box("cartridge_head", (0.035, 0.048, 0.050), (-0.075, 0, 0.035), m["metal"]),
        box("grip", (0.032, 0.030, 0.085), (0.018, 0, -0.027), p, (0, math.radians(14), 0)),
        box("trigger_guard", (0.040, 0.010, 0.008), (-0.012, 0, -0.002), p),
        box("trigger", (0.006, 0.005, 0.018), (-0.01, 0, 0.008), m["metal"]),
        box("charge_indicator", (0.014, 0.012, 0.008), (0.02, 0, 0.058), m["accent"]),
        box("safety_switch", (0.018, 0.008, 0.008), (0.015, 0.023, 0.035), m["metal"]),
        cylinder("bolt_prong_l", 0.0035, 0.037, (-0.090, -0.012, 0.035), m["metal"]),
        cylinder("bolt_prong_r", 0.0035, 0.037, (-0.090, 0.012, 0.035), m["metal"]),
        box("bolt_yoke", (0.014, 0.036, 0.010), (-0.075, 0, 0.047), m["metal"]),
    ]
    return parts


def usp_s_parts(m):
    """USP-S style suppressed service pistol (defenders): long slide with rear serrations, polymer
    frame, and a long cylindrical suppressor. Barrel -X, up +Z, origin at the grip."""
    parts = [
        box("slide", (0.20, 0.031, 0.036), (-0.065, 0, 0.056), m["metal"]),
        box("slide_rear_sight", (0.012, 0.026, 0.009), (0.025, 0, 0.078), m["metal"]),
        box("slide_front_sight", (0.01, 0.006, 0.008), (-0.15, 0, 0.078), m["metal"]),
        box("frame", (0.17, 0.029, 0.026), (-0.055, 0, 0.025), m["polymer"]),
        box("rail", (0.055, 0.025, 0.012), (-0.11, 0, 0.008), m["polymer"]),
        box("grip", (0.048, 0.032, 0.105), (0.02, 0, -0.026), m["polymer"], (0, math.radians(16), 0)),
        box("guard", (0.055, 0.011, 0.011), (-0.045, 0, -0.006), m["polymer"]),
        box("trigger", (0.006, 0.006, 0.02), (-0.03, 0, 0.005), m["metal"]),
        box("decocker", (0.016, 0.006, 0.008), (0.0, 0.019, 0.05), m["metal"]),
        cylinder("suppressor", 0.0175, 0.17, (-0.25, 0, 0.056), m["metal"], vertices=24),
        cylinder("suppressor_cap", 0.0185, 0.012, (-0.33, 0, 0.056), m["polymer"], vertices=24),
        box("magazine", (0.034, 0.024, 0.11), (0.03, 0, -0.037), m["metal"], (0, math.radians(16), 0)),
        box("magazine_base", (0.042, 0.033, 0.01), (0.043, 0, -0.092), m["polymer"], (0, math.radians(16), 0)),
    ]
    return parts


def glock17_parts(m):
    """Glock-17 style striker pistol (attackers): flat-topped boxy slide, polymer frame with
    finger grooves, squared trigger guard, steeper grip angle. Barrel -X, up +Z, grip origin."""
    parts = [
        box("slide", (0.186, 0.026, 0.032), (-0.058, 0, 0.054), m["metal"]),
        box("slide_rear_sight", (0.01, 0.022, 0.008), (0.028, 0, 0.073), m["metal"]),
        box("slide_front_sight", (0.008, 0.005, 0.008), (-0.145, 0, 0.073), m["accent"]),
        cylinder("muzzle", 0.0065, 0.01, (-0.153, 0, 0.054), m["polymer"]),
        box("frame", (0.165, 0.027, 0.024), (-0.05, 0, 0.026), m["polymer"]),
        box("rail", (0.05, 0.024, 0.01), (-0.105, 0, 0.009), m["polymer"]),
        box("grip", (0.046, 0.03, 0.10), (0.022, 0, -0.026), m["polymer"], (0, math.radians(22), 0)),
        box("guard", (0.06, 0.012, 0.012), (-0.045, 0, -0.007), m["polymer"]),
        box("guard_front", (0.012, 0.012, 0.026), (-0.075, 0, 0.004), m["polymer"]),
        box("trigger", (0.006, 0.006, 0.02), (-0.03, 0, 0.005), m["metal"]),
        box("magazine", (0.033, 0.023, 0.105), (0.03, 0, -0.035), m["metal"], (0, math.radians(22), 0)),
        box("magazine_base", (0.04, 0.031, 0.01), (0.048, 0, -0.085), m["polymer"], (0, math.radians(22), 0)),
    ]
    for i in range(3):  # finger grooves on the front strap
        parts.append(box(f"finger_groove_{i}", (0.008, 0.031, 0.01), (-0.005 + i * 0.008, 0, -0.02 - i * 0.025),
                         m["polymer"], (0, math.radians(22), 0)))
    return parts


def awp_parts(m):
    """AWP style magnum bolt-action sniper: heavy barrel with large brake, big scope, olive-green
    polymer stock with a thumbhole (open frame) and adjustable cheek piece. 'bolt*' cycles,
    'magazine*' drops. Barrel -X, up +Z, grip at origin."""
    g = m.get("green", m["polymer"])
    parts = [
        box("receiver", (0.28, 0.05, 0.062), (-0.12, 0, 0.05), m["metal"]),
        cylinder("barrel", 0.018, 0.56, (-0.54, 0, 0.055), m["metal"]),
        cylinder("brake", 0.026, 0.085, (-0.86, 0, 0.055), m["metal"]),
        box("brake_port_l", (0.05, 0.004, 0.012), (-0.86, 0.026, 0.055), m["polymer"]),
        box("brake_port_r", (0.05, 0.004, 0.012), (-0.86, -0.026, 0.055), m["polymer"]),
        box("forend", (0.38, 0.065, 0.07), (-0.41, 0, 0.025), g),
        box("forend_rail", (0.2, 0.03, 0.01), (-0.45, 0, -0.012), m["metal"]),
        box("grip", (0.05, 0.045, 0.13), (0.03, 0, -0.03), g, (0, math.radians(8), 0)),  # thumbhole grip, near vertical
        box("trigger_guard", (0.08, 0.012, 0.01), (-0.04, 0, -0.005), m["metal"]),
        box("stock_top", (0.30, 0.05, 0.04), (0.21, 0, 0.075), g),
        box("stock_bottom", (0.26, 0.05, 0.035), (0.24, 0, -0.07), g),
        box("stock_rear", (0.05, 0.055, 0.19), (0.37, 0, 0.0), g),
        box("butt_pad", (0.02, 0.058, 0.2), (0.405, 0, 0.0), m["polymer"]),
        box("cheek_piece", (0.14, 0.046, 0.025), (0.2, 0, 0.108), g),
        box("monopod", (0.02, 0.02, 0.06), (0.32, 0, -0.11), m["metal"]),
        cylinder("scope_tube", 0.017, 0.34, (-0.12, 0, 0.14), m["metal"]),
        cylinder("scope_objective", 0.032, 0.10, (-0.33, 0, 0.14), m["metal"], vertices=24),
        cylinder("scope_eyepiece", 0.023, 0.08, (0.08, 0, 0.14), m["metal"]),
        box("scope_turret_top", (0.028, 0.028, 0.035), (-0.12, 0, 0.17), m["metal"]),
        box("scope_turret_side", (0.028, 0.035, 0.028), (-0.12, 0.03, 0.14), m["metal"]),
        box("scope_ring_front", (0.016, 0.038, 0.06), (-0.22, 0, 0.105), m["metal"]),
        box("scope_ring_rear", (0.016, 0.038, 0.06), (-0.03, 0, 0.105), m["metal"]),
        box("magazine", (0.09, 0.038, 0.065), (-0.12, 0, -0.012), m["metal"]),
        box("bolt_body", (0.11, 0.022, 0.022), (0.02, 0.02, 0.072), m["metal"]),
        box("bolt_handle", (0.012, 0.055, 0.012), (0.0, 0.05, 0.072), m["metal"]),
        box("bolt_knob", (0.026, 0.026, 0.026), (0.0, 0.082, 0.072), m["polymer"]),
    ]
    return parts


def m9_bayonet_parts(m):
    """M9 Phrobis III bayonet: 12-inch clip-point blade, saw-back, muzzle ring, and grooved handle."""
    parts = [
        box("handle", (0.11, 0.026, 0.032), (0.045, 0, 0), m["polymer"]),
        box("guard", (0.014, 0.034, 0.075), (-0.016, 0, 0.012), m["metal"]),
        cylinder("guard_ring", 0.011, 0.012, (-0.016, 0, 0.05), m["metal"], axis='X', vertices=16),
        box("blade", (0.154, 0.0045, 0.034), (-0.097, 0, 0.0), m["blade"]),
        box("clip_point", (0.022, 0.0045, 0.018), (-0.19, 0, 0.008), m["blade"], (0, math.radians(-18), 0)),
        box("fuller", (0.09, 0.0055, 0.006), (-0.083, 0, 0.004), m["metal"]),
        box("pommel", (0.015, 0.03, 0.034), (0.095, 0, 0), m["metal"]),
    ]
    for i in range(8):  # saw teeth on the spine
        parts.append(box(f"saw_{i}", (0.006, 0.005, 0.006), (-0.045 - i * 0.010, 0, 0.019), m["blade"], (0, math.radians(45), 0)))
    for i in range(5):  # handle ribs
        parts.append(box(f"rib_{i}", (0.004, 0.028, 0.034), (0.006 + i * 0.018, 0, 0), m["metal"]))
    return parts


def butterfly_parts(m):
    """Benchmade Model 42-style balisong with a 3.74-inch blade and skeletonized titanium handles."""
    parts = [
        box("blade", (0.075, 0.004, 0.026), (-0.0415, 0, 0.004), m["blade"]),
        box("tip", (0.018, 0.004, 0.014), (-0.087, 0, 0.009), m["blade"], (0, math.radians(20), 0)),
        box("tang", (0.02, 0.012, 0.02), (-0.004, 0, 0.0), m["metal"]),
        box("latch", (0.02, 0.022, 0.004), (0.128, 0, -0.012), m["metal"]),
        cylinder("pivot_pin_safe", 0.005, 0.018, (-0.004, 0.0, 0.0), m["metal"], axis="Y"),
        cylinder("pivot_pin_bite", 0.005, 0.018, (-0.004, 0.0, 0.0), m["metal"], axis="Y"),
    ]
    for side, y in (("safe", 0.0075), ("bite", -0.0075)):
        parts.append(box(f"handle_{side}_top", (0.144, 0.006, 0.008), (0.068, y, 0.009), m["metal"]))
        parts.append(box(f"handle_{side}_bottom", (0.144, 0.006, 0.008), (0.068, y, -0.009), m["metal"]))
        parts.append(box(f"handle_{side}_end", (0.012, 0.006, 0.026), (0.134, y, 0.0), m["metal"]))
        for i in range(3):  # skeleton cross-braces
            parts.append(box(f"handle_{side}_brace_{i}", (0.006, 0.006, 0.018), (0.018 + i * 0.038, y, 0.0), m["metal"]))
    return parts


# --- First-person arms (view space: eye at origin, +Y forward, +Z up, screen-right = +X) -----

def arm_segment(name, start, end, radius, mat):
    start, end = Vector(start), Vector(end)
    mid = (start + end) * 0.5
    direction = end - start
    bpy.ops.mesh.primitive_cylinder_add(vertices=12, radius=radius, depth=direction.length, location=mid)
    o = bpy.context.active_object
    o.name = name
    o.rotation_mode = 'QUATERNION'
    o.rotation_quaternion = Vector((0, 0, 1)).rotation_difference(direction.normalized())
    o.data.materials.append(mat)
    return o


FPS = 30
VIEW_OFFSET = Vector((0.11, 0.26, -0.17))   # grip position in view space


VIEW_TILT = Matrix.Identity(3)  # muzzle/blade-up pitch about the grip (knives)


def to_view(p):
    """Weapon world space (barrel -X) -> view space (barrel +Y), offset to the grip position."""
    return VIEW_TILT @ Vector((p[1], -p[0], p[2])) + VIEW_OFFSET


def rig_bone(eb, name, head, parent=None, length=0.06, deform=False):
    b = eb.new(name)
    b.head = Vector(head)
    b.tail = Vector(head) + Vector((0, length, 0))
    b.roll = 0.0
    b.parent = parent
    b.use_deform = deform
    return b


def arm_chain(eb, side, hand_pos, root, shoulder=None):
    sign = 1.0 if side == "r" else -1.0
    if shoulder is None:
        reach = Vector((0.26 * sign, -1.0, -0.5)).normalized()
        shoulder = hand_pos + reach * 0.50
    shoulder = Vector(shoulder)
    mid = (shoulder + hand_pos) * 0.5
    elbow = mid + Vector((0.08 * sign, 0.0, -0.12))  # bent outward and down
    up = eb.new("upperarm_" + side); up.head, up.tail, up.parent = shoulder, elbow, root
    fo = eb.new("lowerarm_" + side); fo.head, fo.tail, fo.parent, fo.use_connect = elbow, hand_pos, up, True
    hd = rig_bone(eb, "hand_" + side, hand_pos, fo, 0.09, deform=True)
    pole = rig_bone(eb, "pole_" + side, elbow + Vector((0.25 * sign, 0.0, -0.25)), root)
    return up, fo, hd, pole


# Fingers in view space, offsets from the hand position (right +X, forward +Y, up +Z).
# Right hand: palm on the right of the pistol grip, fingers round the front, index on the
# trigger, thumb over the left. Left hand: palm under the handguard, fingers curled up the right
# side, thumb along the left. (bone, head, mid, tip)
def finger_layout(side):
    if side == "r":
        out = [("index", (0.020, 0.010, 0.012), (0.012, 0.040, 0.012), (-0.002, 0.050, 0.006))]
        for i, f in enumerate(("middle", "ring", "pinky")):
            z = -0.022 - 0.018 * i
            out.append((f, (0.022, 0.006, z), (0.012, 0.032, z), (-0.012, 0.030, z - 0.002)))
        out.append(("thumb", (0.015, -0.006, 0.020), (-0.010, 0.0, 0.030), (-0.026, 0.020, 0.030)))
        return out
    # Left: back of the hand on the handguard's left (visible) side, fingers under it and up the
    # right side, thumb over the top-left.
    out = []
    for i, f in enumerate(("index", "middle", "ring", "pinky")):
        y = 0.026 - 0.017 * i
        out.append((f, (-0.022, y, -0.032), (0.012, y, -0.036), (0.030, y, -0.008)))
    out.append(("thumb", (-0.032, -0.026, -0.004), (-0.030, 0.0, 0.022), (-0.008, 0.026, 0.032)))
    return out


def finger_bones(eb, side, hand):
    """Two bones per finger (<finger>_01_<side>, _02_<side>) under hand_<side>."""
    base = Vector(eb["hand_" + side].head)
    for finger, head, mid, tip in finger_layout(side):
        b1 = eb.new(f"{finger}_01_{side}")
        b1.head, b1.tail, b1.parent = base + Vector(head), base + Vector(mid), hand
        b2 = eb.new(f"{finger}_02_{side}")
        b2.head, b2.tail, b2.parent, b2.use_connect = base + Vector(mid), base + Vector(tip), b1, True


def finger_keys(side, frame, open_amount):
    """Opens (+) or re-curls (0) the fingers of one hand at `frame` (degrees about the bones' X)."""
    keys = []
    for finger in ("index", "middle", "ring", "pinky", "thumb"):
        if side == "r" and finger == "index":
            continue  # the trigger finger is posed by its own keys
        keys.append((frame, f"{finger}_01_{side}", (0, 0, 0), (-open_amount, 0, 0)))
        keys.append((frame, f"{finger}_02_{side}", (0, 0, 0), (-open_amount * 0.6, 0, 0)))
    return keys


def fp_hold(left="handguard"):
    """Hand hints for fp_arms (view space), which measures the grip itself. left: "handguard"
    (cupped under the fore-end), "pistol" (wrapped round the right hand from the left) or "away"
    (relaxed, out of view: one-handed weapons)."""
    def hands(gr, gl, weapon_id=None):
        # Guns: index on the trigger. Knives: full fist.
        right = dict(anchor=Vector(gr), trigger=left != "away", fist=left == "away")
        l = dict(anchor=Vector(gl), style={"handguard": "cup", "pistol": "wrap"}.get(left))
        if left == "away":
            l.update(grip=gl + Vector((0.0, 0.0, -0.55)), fingers=Vector((0.2, 1.0, 0.0)),
                     palm=Vector((0.3, 0.0, 1.0)), no_contact=True)
        out = {"r": right, "l": l}
        override = load_hold(weapon_id)
        for side in ("r", "l"):
            out[side]["override"] = override.get(side, {})
        return out
    return hands


HOLDS_DIR = os.path.join(ROOT, "assets_src", "viewmodel_holds")


def load_hold(weapon_id):
    """assets_src/viewmodel_holds/<weapon_id>.json, or {} (see fp_hold)."""
    import json
    path = os.path.join(HOLDS_DIR, f"{weapon_id}.json") if weapon_id else ""
    if not path or not os.path.exists(path):
        return {}
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def skin_rigid(obj, bone):
    vg = obj.vertex_groups.new(name=bone)
    vg.add(list(range(len(obj.data.vertices))), 1.0, 'REPLACE')


def build_rifle_viewmodel_rig():
    build_viewmodel_rig("rifle", traced_or(rifle_parts, "rifle"), {"magazine": "magazine", "bolt": "bolt"},
                        grip_r=(0.02, 0.0, -0.02), grip_l=(-0.42, 0.0, 0.0),
                        bones={"magazine": (-0.19, 0.0, 0.01), "bolt": (-0.02, 0.04, 0.075)},
                        clips=rifle_viewmodel_clips(), fp_hands=fp_hold("handguard"))


RIGHT_GRIP_PARTS = ("pistol_grip", "grip")
LEFT_GRIP_PARTS = ("foregrip", "lower_handguard", "handguard", "forend", "pump", "fore_stock", "chassis")


def hold_points(weapon_id):
    """Hand points (weapon space) read from the gun's own trace (assets_src/weapons/<id>.json):
    right = palm centre high on the pistol grip, left = middle of the support part (foregrip,
    handguard, forend, or the front of a long chassis). None for a side the trace has no part for."""
    import json
    path = os.path.join(ROOT, "assets_src", "weapons", f"{weapon_id}.json")
    if not weapon_id or not os.path.exists(path):
        return None, None
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import trace_weapon
    spec = json.load(open(path, encoding="utf-8"))
    _, P = trace_weapon._mapper(spec)
    parts = spec["parts"]

    def outline(names):
        for n in names:
            if n in parts and "profile" in parts[n]:
                return n, [P(*q) for q in parts[n]["profile"]]
        return None, None

    right = left = None
    _, pts = outline(RIGHT_GRIP_PARTS)
    if pts:
        top = max(z for _, z in pts)
        h = top - min(z for _, z in pts)
        band = [x for x, z in pts if z >= top - 0.45 * h]
        right = (sum(band) / len(band), 0.0, top - min(0.35 * h, 0.045))
    hold = spec.get("hold", {})  # researched hold (playbook step 2b) picks the support part first
    left_parts = ((hold["part"],) if hold.get("part") else ()) + LEFT_GRIP_PARTS
    name, pts = outline(left_parts) if hold.get("support") not in ("two_hand_pistol", "one_hand") else (None, None)
    if pts:
        xs, zs = [x for x, _ in pts], [z for _, z in pts]
        lo, hi = min(xs), max(xs)  # -X is the muzzle end
        x = lo + 0.35 * (hi - lo) if name == "chassis" else (lo + hi) / 2
        if name == "foregrip":
            z = max(zs) - 0.3 * (max(zs) - min(zs))
        else:
            near = [z for xx, z in pts if abs(xx - x) < 0.05 * (hi - lo) + 0.01] or zs
            z = min(near) + 0.35 * (max(near) - min(near))  # the support hand holds the lower part
        left = (x, 0.0, z)
    return right, left


def build_viewmodel_rig(weapon_id, parts_fn, roles, grip_r, grip_l, bones, clips, offset=None,
                        materials=None, sockets=None, keep_scene=False, mesh_hook=None, export=True, keep_uvs=False, shoulders=None, fp_hands=None,
                        part_points=None, tilt=0.0):
    """Animated first-person rig: weapon parts whose names start with a key of `roles` are skinned to
    that bone (child of 'weapon', head at bones[bone], weapon space); arms follow ik_hand_r/l by IK.
    sockets: {name: weapon-space position} -> non-deforming bones under 'weapon' (muzzle, eject...).
    mesh_hook(meshes) runs on the posed weapon meshes before skinning (e.g. an AO bake)."""
    global VIEW_OFFSET, VIEW_TILT
    default_offset = VIEW_OFFSET
    VIEW_TILT = Matrix.Rotation(math.radians(tilt), 3, 'X')
    if offset is not None:  # where the grip sits in view space (short guns sit higher and closer)
        VIEW_OFFSET = Vector(offset)
    if not keep_scene:
        reset()
    m = materials() if materials else textured_weapon_materials()
    glove = material("os_arms_glove", (0.03, 0.03, 0.03), 0.7)
    groups = {"weapon": []}
    part_boxes = {}
    part_surfaces = {}
    part_centres = {}  # view-space centre of each named part, for trigger and socket bones
    for part in soften(parts_fn(m)):
        role = next((bone for prefix, bone in roles.items() if part.name.startswith(prefix)), "weapon")
        groups.setdefault(role, []).append(part)
        if part.type == 'MESH' and part.data.vertices:
            pts = [to_view(part.matrix_world @ v.co) for v in part.data.vertices]
            part_centres[part.name.split(".")[0]] = tuple(sum(p[i] for p in pts) / len(pts) for i in range(3))
        if part.type == 'MESH' and part.data.vertices and weapon_id == "ak47":
            # View-space vertices of this named part. The hands snap to these,
            # not to a corner of the bounding box.
            name = part.name.split(".")[0]
            cloud = part_surfaces.setdefault(name, [])
            for v in part.data.vertices:
                cloud.append(to_view(part.matrix_world @ v.co))
            lo = tuple(min(p[i] for p in cloud) for i in range(3))
            hi = tuple(max(p[i] for p in cloud) for i in range(3))
            part_boxes[name] = (lo, hi)
    if part_boxes:
        print("ak part list:", ", ".join(sorted(part_boxes)))
    meshes = {}
    for role, objs in groups.items():
        o = join(objs, "vm_" + role)
        if not keep_uvs:  # imported models keep their authored UVs
            unwrap(o)
        o.rotation_euler = (VIEW_TILT @ Matrix.Rotation(-math.pi / 2, 3, 'Z')).to_euler()
        o.location = VIEW_OFFSET
        select_only([o])
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        meshes[role] = o

    auto_r, auto_l = hold_points(weapon_id)  # from the gun's own geometry when it is traced
    if auto_r:
        if not auto_l:  # no support part (pistols, knives): the left hand keeps its place relative to the right
            grip_l = tuple(l + a - r for l, a, r in zip(grip_l, auto_r, grip_r))
        grip_r = auto_r
    if auto_l:
        grip_l = auto_l
    print(f"hold {weapon_id}: right {tuple(round(v, 3) for v in grip_r)} left {tuple(round(v, 3) for v in grip_l)}")
    grip_r = to_view(grip_r)
    grip_l = to_view(grip_l)
    fp = None
    if fp_hands:  # realistic MPFB arms posed onto this weapon, fingers gripping it
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        if weapon_id == "ak47" and part_boxes:
            import build_fp_arm
            fp = build_fp_arm.for_viewmodel(part_boxes, part_surfaces)
        else:
            import fp_arms
            holds = fp_hands(grip_r, grip_l, weapon_id)
            holds["r"]["trigger_at"] = part_centres.get("trigger")
            holds["r"]["tilt"] = VIEW_TILT
            fp = fp_arms.build_arms(list(meshes.values()), holds)

    bpy.ops.object.armature_add(location=(0, 0, 0))
    arm = bpy.context.active_object
    arm.name = "vm_rig"
    bpy.ops.object.mode_set(mode='EDIT')
    eb = arm.data.edit_bones
    eb.remove(eb[0])
    root = rig_bone(eb, "root", (0, 0, 0), None, 0.05, deform=True)
    weapon = rig_bone(eb, "weapon", grip_r, root, 0.1, deform=True)
    for bone, head in bones.items():
        rig_bone(eb, bone, to_view(head), weapon, 0.05, deform=True)
    for name, head in (sockets or {}).items():
        rig_bone(eb, name, to_view(head), weapon, 0.03)
    for name, part in (part_points or {}).items():  # bone at a named part's centre
        if part in part_centres:
            rig_bone(eb, name, part_centres[part], weapon, 0.03)
    rig_bone(eb, "socket_hand_r", grip_r, weapon, 0.03)  # grips are already in view space here
    rig_bone(eb, "socket_hand_l", grip_l, weapon, 0.03)
    if fp:
        for name, head, tail, z_axis, parent in fp[0]:
            b = eb.new(name)
            b.head, b.tail = head, tail
            b.align_roll(z_axis)
            b.parent = eb[parent] if parent else root
        # IK targets sit at the wrists so the rest pose is exactly the baked grip.
        rig_bone(eb, "ik_hand_r", eb["lowerarm_r"].tail, weapon, 0.09)
        rig_bone(eb, "ik_hand_l", eb["lowerarm_l"].tail, weapon, 0.09)
    else:
        rig_bone(eb, "ik_hand_r", grip_r, weapon, 0.09)
        rig_bone(eb, "ik_hand_l", grip_l, weapon, 0.09)
        chains = {side: arm_chain(eb, side, pos, root, (shoulders or {}).get(side))
                  for side, pos in (("r", grip_r), ("l", grip_l))}
        for side in ("r", "l"):
            finger_bones(eb, side, eb["hand_" + side])
    rest = {name: (b.head.copy(), b.tail.copy()) for name, b in eb.items()}
    bpy.ops.object.mode_set(mode='POSE')
    for side in ("r", "l"):
        ik = arm.pose.bones["lowerarm_" + side].constraints.new('IK')
        ik.target, ik.subtarget = arm, "ik_hand_" + side
        if not fp:
            ik.pole_target, ik.pole_subtarget = arm, "pole_" + side
            ik.pole_angle = math.radians(-90)
        ik.chain_count = 2
        cr = arm.pose.bones["hand_" + side].constraints.new('COPY_ROTATION')
        cr.target, cr.subtarget = arm, "ik_hand_" + side
        if fp:  # keep the baked hand orientation; follow only the target's rotation deltas
            cr.target_space = cr.owner_space = 'LOCAL'
    bpy.ops.object.mode_set(mode='OBJECT')

    # Replace the shared sleeve surface with team-specific geometry and keep gloves shared.
    import viewmodel_sleeves
    arm_meshes = []
    if fp:
        viewmodel_sleeves.remove_shared_sleeve(fp[1])
        arm_meshes.append(fp[1])
    arm_meshes.extend(
        viewmodel_sleeves.build_team_sleeves(
            rest, viewmodel_sleeve_material, viewmodel_sleeve_detail_material
        )
    )

    for side in (() if fp else ("r", "l")):
        head, _ = rest["hand_" + side]
        # Palm: back of the hand to the right of the grip (right) / under the handguard (left).
        palm_size, palm_offset = (((0.026, 0.075, 0.080), (0.030, 0.0, -0.018)) if side == "r"
                                  else ((0.024, 0.080, 0.070), (-0.034, 0.0, -0.012)))
        h = box(f"hand_{side}_palm", palm_size, head + Vector(palm_offset), glove)
        h.modifiers.new("bevel", 'BEVEL').width = 0.008
        select_only([h])
        bpy.ops.object.modifier_apply(modifier="bevel")
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        skin_rigid(h, "hand_" + side)
        arm_meshes.append(h)
        for finger, *_ in finger_layout(side):
            for seg, radius in (("01", 0.0095), ("02", 0.0085)):
                bone = f"{finger}_{seg}_{side}"
                f_head, f_tail = rest[bone]
                seg_mesh = arm_segment(bone + "_mesh", f_head, f_tail, radius, glove)
                bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
                skin_rigid(seg_mesh, bone)
                arm_meshes.append(seg_mesh)
    if mesh_hook:
        mesh_hook(list(meshes.values()), arm_meshes)
    for role, o in meshes.items():
        skin_rigid(o, role)
    body = join(list(meshes.values()) + arm_meshes, "vm_" + weapon_id)
    # Rounded gun edges and organic arms shade smooth; hard angles (above 45 degrees) stay sharp.
    bpy.ops.object.shade_smooth_by_angle(angle=math.radians(60 if fp else 45))
    body.parent = arm
    mod = body.modifiers.new("Armature", 'ARMATURE')
    mod.object = arm

    VIEW_OFFSET, VIEW_TILT = default_offset, Matrix.Identity(3)
    animate_rig(arm, clips)
    if export:
        import openstrike_addon as addon
        print("wrote", os.path.relpath(addon.export_glb([arm, body], "viewmodel", weapon_id, os.path.join(ROOT, "assets")), ROOT))
    print("viewmodel clips:", list(clips))
    return arm, body


def rifle_viewmodel_clips():
    """Keyframes per clip: {clip: [(frame, bone, location, rotation_degrees), ...]}.
    Bones not listed in a clip stay at rest. Timings are authored at 30 fps; reload clips are
    stretched by the game to the weapon's gameplay reload time."""
    rest = ((0, 0, 0), (0, 0, 0))
    hand_l_on_mag = (0.01, -0.39, -0.08)    # ik_hand_l offset from the handguard to the magazine
    hand_l_down = (0.02, -0.40, -0.32)
    hand_l_bolt = (0.07, -0.02, 0.07)       # reach over to the charging handle (right side)
    clip = {}
    clip["idle"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (30, "weapon", (0, 0.002, 0.003), (0.6, 0, 0)),
                    (60, "weapon", (0, 0, 0), (0, 0, 0))]
    clip["draw"] = [(0, "weapon", (0.04, -0.12, -0.28), (-55, 0, 25)), (12, "weapon", (0, 0.01, 0.005), (3, 0, 0)),
                    (18, "weapon", (0, 0, 0), (0, 0, 0))]
    clip["fire"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (1, "weapon", (0, -0.022, 0.004), (2.5, 0, 0.4)),
                    (5, "weapon", (0, 0, 0), (0, 0, 0)),
                    (0, "bolt", (0, 0, 0), (0, 0, 0)), (1, "bolt", (0, -0.07, 0), (0, 0, 0)), (4, "bolt", (0, 0, 0), (0, 0, 0))]
    tilt = (0.0, 0.03, 0.02)
    reload = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (10, "weapon", tilt, (8, 28, 0)), (52, "weapon", tilt, (8, 28, 0)),
              (64, "weapon", (0, 0, 0), (0, 0, 0)),
              (0, "magazine", (0, 0, 0), (0, 0, 0)), (14, "magazine", (0, 0, 0), (0, 0, 0)),
              (18, "magazine", (0, -0.02, -0.06), (-15, 0, 0)), (26, "magazine", (0, -0.03, -0.45), (-40, 0, 0)),
              (30, "magazine", (0.01, -0.02, -0.30), (-20, 0, 0)), (40, "magazine", (0, -0.01, -0.06), (-8, 0, 0)),
              (46, "magazine", (0, 0, 0), (0, 0, 0)),
              (0, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (12, "ik_hand_l", hand_l_on_mag, (0, 0, 0)),
              (18, "ik_hand_l", (0.01, -0.41, -0.14), (0, 0, 0)), (26, "ik_hand_l", hand_l_down, (0, 0, 0)),
              (32, "ik_hand_l", (0.01, -0.40, -0.30), (0, 0, 0)), (40, "ik_hand_l", (0.01, -0.40, -0.14), (0, 0, 0)),
              (46, "ik_hand_l", hand_l_on_mag, (0, 0, 0)), (56, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    clip["reload"] = reload + [(64, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    # Empty: same magazine change, then the left hand racks the bolt before returning.
    clip["reload_empty"] = [k for k in reload if not (k[1] == "weapon" and k[0] >= 52) and
                            not (k[1] == "ik_hand_l" and k[0] >= 56)] + [
        (60, "ik_hand_l", hand_l_bolt, (0, 0, 0)), (64, "ik_hand_l", (hand_l_bolt[0], hand_l_bolt[1] - 0.08, hand_l_bolt[2]), (0, 0, 0)),
        (70, "ik_hand_l", (0, 0, 0), (0, 0, 0)),
        (60, "bolt", (0, 0, 0), (0, 0, 0)), (64, "bolt", (0, -0.08, 0), (0, 0, 0)), (66, "bolt", (0, 0, 0), (0, 0, 0)),
        (66, "weapon", tilt, (8, 28, 0)), (78, "weapon", (0, 0, 0), (0, 0, 0))]
    clip["inspect"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (20, "weapon", (-0.06, 0.03, 0.06), (10, -15, 55)),
                       (50, "weapon", (-0.06, 0.03, 0.06), (10, -20, 60)), (65, "weapon", (-0.03, 0.04, 0.05), (-5, 60, 20)),
                       (90, "weapon", (-0.03, 0.04, 0.05), (-5, 65, 18)), (110, "weapon", (0, 0, 0), (0, 0, 0))]
    # Equip and raise reuse the draw; holster and lower play it backwards; dry fire is the kick alone.
    clip["equip"] = clip["draw"]
    clip["raise"] = clip["draw"]
    clip["holster"] = _reversed_keys(clip["draw"])
    clip["lower"] = _reversed_keys(clip["draw"])
    clip["dry_fire"] = [k for k in clip["fire"] if k[1] == "weapon"]
    return clip


def _reversed_keys(keys):
    end = max(k[0] for k in keys)
    return [(end - frame, bone, loc, rot) for frame, bone, loc, rot in keys]


def zeus_viewmodel_clips():
    """One charge: the prongs kick forward on fire. There is no magazine."""
    idle, draw = common_clips((0.02, -0.08, -0.16))
    clip = {"idle": idle, "draw": draw}
    clip["fire"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (1, "weapon", (0, -0.008, 0.004), (2, 0, 0.3)),
                    (6, "weapon", (0, 0, 0), (0, 0, 0)),
                    (0, "bolt", (0, 0, 0), (0, 0, 0)), (1, "bolt", (0, 0.025, 0), (0, 0, 0)),
                    (4, "bolt", (0, 0, 0), (0, 0, 0))]
    rearm = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (8, "weapon", (0.01, 0.02, -0.02), (8, 12, 0)),
             (16, "weapon", (0, 0, 0), (0, 0, 0))]
    clip["reload"] = rearm
    clip["reload_empty"] = rearm
    clip["inspect"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (14, "weapon", (-0.03, 0.02, 0.04), (6, -8, 30)),
                       (36, "weapon", (-0.03, 0.02, 0.04), (6, -12, 35)), (55, "weapon", (0, 0, 0), (0, 0, 0))]
    return clip


def smg_viewmodel_clips():
    """Compact SMG: a short kick and a top charging handle. Reload pulls the stick magazine."""
    idle, draw = common_clips((0.03, -0.10, -0.22))
    clip = {"idle": idle, "draw": draw}
    clip["fire"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (1, "weapon", (0, -0.012, 0.004), (1.5, 0, 0.3)),
                    (4, "weapon", (0, 0, 0), (0, 0, 0)),
                    (0, "bolt", (0, 0, 0), (0, 0, 0)), (1, "bolt", (0, -0.035, 0), (0, 0, 0)),
                    (3, "bolt", (0, 0, 0), (0, 0, 0))]
    swap = magazine_swap(0, (0.0, -0.05, -0.08), (0.0, -0.06, -0.28), (0, 0, -0.40),
                         (0.0, 0.02, 0.01), (6, 18, 0), 48)
    clip["reload"] = swap
    clip["reload_empty"] = swap + [(40, "bolt", (0, 0, 0), (0, 0, 0)), (44, "bolt", (0, -0.04, 0), (0, 0, 0)),
                                   (46, "bolt", (0, 0, 0), (0, 0, 0))]
    clip["inspect"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (16, "weapon", (-0.04, 0.02, 0.05), (8, -10, 40)),
                       (40, "weapon", (-0.04, 0.02, 0.05), (8, -14, 45)), (70, "weapon", (0, 0, 0), (0, 0, 0))]
    return clip


def lmg_viewmodel_clips():
    """Squad gun: a heavier kick. Reload pulls the side box out to the right."""
    idle, draw = common_clips((0.05, -0.14, -0.30))
    clip = {"idle": idle, "draw": draw}
    clip["fire"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (1, "weapon", (0, -0.03, 0.008), (3.5, 0, 0.6)),
                    (7, "weapon", (0, 0, 0), (0, 0, 0)),
                    (0, "bolt", (0, 0, 0), (0, 0, 0)), (1, "bolt", (0, -0.05, 0), (0, 0, 0)),
                    (4, "bolt", (0, 0, 0), (0, 0, 0))]
    swap = magazine_swap(0, (0.08, -0.12, 0.0), (0.22, -0.16, -0.12), (0.28, -0.02, -0.08),
                         (0.0, 0.02, 0.0), (4, -12, 0), 70)
    clip["reload"] = swap
    clip["reload_empty"] = swap + [(58, "bolt", (0, 0, 0), (0, 0, 0)), (64, "bolt", (0, -0.06, 0), (0, 0, 0)),
                                   (68, "bolt", (0, 0, 0), (0, 0, 0))]
    clip["inspect"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (22, "weapon", (-0.04, 0.02, 0.04), (6, -8, 25)),
                       (55, "weapon", (-0.04, 0.02, 0.04), (6, -12, 30)), (90, "weapon", (0, 0, 0), (0, 0, 0))]
    return clip


def shotgun_viewmodel_clips():
    """Pump shotgun clips. Fire kicks hard then racks the pump (left hand rides it); reload pushes
    shells one at a time into the loading port (the game stretches it to the reload time)."""
    pump_back = (0, -0.09, 0)      # weapon space -X is view +Y, so back toward the player is -Y
    clip = {}
    clip["idle"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (30, "weapon", (0, 0.002, 0.003), (0.6, 0, 0)),
                    (60, "weapon", (0, 0, 0), (0, 0, 0))]
    clip["draw"] = [(0, "weapon", (0.05, -0.12, -0.28), (-50, 0, 20)), (12, "weapon", (0, 0.01, 0.005), (3, 0, 0)),
                    (18, "weapon", (0, 0, 0), (0, 0, 0)),
                    (12, "pump", (0, 0, 0), (0, 0, 0)), (15, "pump", pump_back, (0, 0, 0)), (18, "pump", (0, 0, 0), (0, 0, 0)),
                    (12, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (15, "ik_hand_l", pump_back, (0, 0, 0)),
                    (18, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    clip["fire"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (1, "weapon", (0, -0.05, 0.012), (7, 0, 1)),
                    (8, "weapon", (0, -0.01, 0), (1, 0, 0)), (22, "weapon", (0, 0, 0), (0, 0, 0)),
                    (0, "pump", (0, 0, 0), (0, 0, 0)), (8, "pump", (0, 0, 0), (0, 0, 0)),
                    (12, "pump", pump_back, (0, 0, 0)), (17, "pump", (0, 0, 0), (0, 0, 0)),
                    (0, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (8, "ik_hand_l", (0, 0, 0), (0, 0, 0)),
                    (12, "ik_hand_l", pump_back, (0, 0, 0)), (17, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    roll = (0.02, 0.02, 0.03)
    reload = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (8, "weapon", roll, (6, -30, 0)), (92, "weapon", roll, (6, -30, 0)),
              (100, "weapon", (0, 0, 0), (0, 0, 0)),
              (0, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    port = (0.0, 0.22, -0.05)        # under the receiver, from the fore-end grip
    pocket = (0.06, 0.20, -0.30)     # down to the belt for the next shell
    for i in range(4):
        f = 10 + i * 20
        reload += [(f, "ik_hand_l", pocket, (0, 0, 0)), (f + 10, "ik_hand_l", port, (0, 0, 0)),
                   (f + 14, "ik_hand_l", (port[0], port[1] + 0.03, port[2] + 0.02), (0, 0, 0))]
    reload += [(96, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    clip["reload"] = reload
    clip["inspect"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (20, "weapon", (-0.05, 0.03, 0.06), (10, -10, 50)),
                       (50, "weapon", (-0.05, 0.03, 0.06), (10, -15, 55)), (65, "weapon", (-0.02, 0.04, 0.04), (-5, 55, 15)),
                       (85, "weapon", (-0.02, 0.04, 0.04), (-5, 60, 15)), (100, "weapon", (0, 0, 0), (0, 0, 0)),
                       (88, "pump", (0, 0, 0), (0, 0, 0)), (92, "pump", pump_back, (0, 0, 0)), (96, "pump", (0, 0, 0), (0, 0, 0)),
                       (88, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (92, "ik_hand_l", pump_back, (0, 0, 0)),
                       (96, "ik_hand_l", (0, 0, 0), (0, 0, 0))]
    return clip


def common_clips(draw_from):
    idle = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (30, "weapon", (0, 0.002, 0.003), (0.6, 0, 0)),
            (60, "weapon", (0, 0, 0), (0, 0, 0))]
    draw = [(0, "weapon", draw_from, (-50, 0, 20)), (12, "weapon", (0, 0.01, 0.005), (3, 0, 0)),
            (18, "weapon", (0, 0, 0), (0, 0, 0))]
    return idle, draw


def magazine_swap(start, hand_mag, hand_down, drop, tilt, tilt_rot, end):
    """Weapon tilts, the left hand pulls the magazine (it falls), fetches a fresh one and seats it."""
    s = start
    return [(s, "weapon", (0, 0, 0), (0, 0, 0)), (s + 8, "weapon", tilt, tilt_rot), (end - 10, "weapon", tilt, tilt_rot),
            (end, "weapon", (0, 0, 0), (0, 0, 0)),
            (s, "magazine", (0, 0, 0), (0, 0, 0)), (s + 12, "magazine", (0, 0, 0), (0, 0, 0)),
            (s + 20, "magazine", drop, (-35, 0, 0)), (s + 24, "magazine", (0, 0, -0.30), (0, 0, 0)),
            (s + 34, "magazine", (0, 0, -0.06), (0, 0, 0)), (s + 40, "magazine", (0, 0, 0), (0, 0, 0)),
            (s, "ik_hand_l", (0, 0, 0), (0, 0, 0)), (s + 10, "ik_hand_l", hand_mag, (0, 0, 0)),
            (s + 20, "ik_hand_l", hand_down, (0, 0, 0)),
            (s + 34, "ik_hand_l", (hand_mag[0], hand_mag[1], hand_mag[2] - 0.06), (0, 0, 0)),
            (s + 40, "ik_hand_l", hand_mag, (0, 0, 0)), (end - 4, "ik_hand_l", (0, 0, 0), (0, 0, 0))]


def pistol_viewmodel_clips():
    """Pistol: slide cycles on fire; empty reload starts with the slide locked back and releases it."""
    slide_back = (0, -0.035, 0)
    idle, draw = common_clips((0.03, -0.10, -0.26))
    clip = {"idle": idle, "draw": draw}
    clip["fire"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (1, "weapon", (0, -0.02, 0.01), (6, 0, 0.5)),
                    (6, "weapon", (0, 0, 0), (0, 0, 0)),
                    (0, "slide", (0, 0, 0), (0, 0, 0)), (1, "slide", slide_back, (0, 0, 0)), (3, "slide", (0, 0, 0), (0, 0, 0))]
    swap = magazine_swap(0, (0.0, 0.0, -0.10), (-0.06, -0.04, -0.30), (0, -0.01, -0.45),
                         (0.0, 0.02, 0.02), (10, -25, 0), 52)
    clip["reload"] = swap
    clip["reload_empty"] = swap + [(0, "slide", slide_back, (0, 0, 0)), (44, "slide", slide_back, (0, 0, 0)),
                                   (46, "slide", (0, 0, 0), (0, 0, 0))]
    clip["inspect"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (18, "weapon", (-0.04, 0.03, 0.05), (10, -10, 60)),
                       (45, "weapon", (-0.04, 0.03, 0.05), (10, -15, 65)), (60, "weapon", (-0.02, 0.03, 0.04), (0, 50, 15)),
                       (80, "weapon", (-0.02, 0.03, 0.04), (0, 55, 15)), (95, "weapon", (0, 0, 0), (0, 0, 0))]
    return clip


def bolt_cycle(start, hand_on_bolt):
    """Right hand leaves the grip, lifts the bolt, pulls it back, pushes it home and returns (16 frames)."""
    s = start
    lift = (0, -60, 0)            # rotate around the barrel axis: handle up
    back = (0, -0.08, 0)
    h = hand_on_bolt
    return [(s, "bolt", (0, 0, 0), (0, 0, 0)), (s + 4, "bolt", (0, 0, 0), (0, 0, 0)), (s + 7, "bolt", (0, 0, 0), lift),
            (s + 11, "bolt", back, lift), (s + 15, "bolt", (0, 0, 0), lift), (s + 18, "bolt", (0, 0, 0), (0, 0, 0)),
            (s, "ik_hand_r", (0, 0, 0), (0, 0, 0)), (s + 4, "ik_hand_r", h, (0, 0, 0)),
            (s + 7, "ik_hand_r", (h[0] - 0.01, h[1], h[2] + 0.03), (0, 0, 0)),
            (s + 11, "ik_hand_r", (h[0] - 0.01, h[1] - 0.08, h[2] + 0.03), (0, 0, 0)),
            (s + 15, "ik_hand_r", (h[0] - 0.01, h[1], h[2] + 0.03), (0, 0, 0)),
            (s + 18, "ik_hand_r", h, (0, 0, 0)), (s + 24, "ik_hand_r", (0, 0, 0), (0, 0, 0))]


def sniper_viewmodel_clips():
    """Bolt-action: every shot is followed by a bolt cycle by the right hand (fire clip ~1.4 s)."""
    hand_on_bolt = (0.07, 0.02, 0.09)   # grip -> bolt knob, view space
    idle, draw = common_clips((0.05, -0.14, -0.30))
    clip = {"idle": idle, "draw": draw}
    clip["fire"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (2, "weapon", (0, -0.06, 0.02), (9, 0, 1.5)),
                    (10, "weapon", (0, -0.01, 0), (1, 0, 0)), (14, "weapon", (0, 0, 0), (0, 0, 0)),
                    (30, "weapon", (0.0, 0.0, 0.0), (0, 8, 0)), (42, "weapon", (0, 0, 0), (0, 0, 0))] + bolt_cycle(14, hand_on_bolt)
    swap = magazine_swap(0, (0.0, -0.33, -0.06), (-0.04, -0.34, -0.32), (0, -0.01, -0.45),
                         (0.0, 0.03, 0.02), (8, 25, 0), 60)
    clip["reload"] = swap
    clip["reload_empty"] = [k for k in swap if not (k[1] == "weapon" and k[0] >= 50)] + bolt_cycle(56, hand_on_bolt) + [
        (78, "weapon", (0.0, 0.03, 0.02), (8, 25, 0)), (88, "weapon", (0, 0, 0), (0, 0, 0))]
    clip["inspect"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (20, "weapon", (-0.05, 0.03, 0.06), (10, -10, 50)),
                       (50, "weapon", (-0.05, 0.03, 0.06), (10, -15, 55)), (65, "weapon", (-0.02, 0.04, 0.04), (-5, 55, 15)),
                       (85, "weapon", (-0.02, 0.04, 0.04), (-5, 60, 15)), (100, "weapon", (0, 0, 0), (0, 0, 0))]
    return clip


def knife_viewmodel_clips():
    """One-handed knife: draw twirls the blade, fire is a right-to-left slash, inspect turns the
    blade over and flips it. No reload. Weapon-bone offsets are in view space (X right, Y fwd, Z up)."""
    idle, _ = common_clips((0, 0, 0))
    clip = {"idle": idle}
    clip["draw"] = [(0, "weapon", (0.04, -0.10, -0.25), (-40, -360, 0)), (14, "weapon", (0, 0.01, 0.01), (4, 0, 0)),
                    (20, "weapon", (0, 0, 0), (0, 0, 0))]
    clip["fire"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (3, "weapon", (0.07, -0.03, 0.05), (10, 0, -35)),
                    (7, "weapon", (-0.20, 0.10, -0.03), (-15, -35, 65)), (10, "weapon", (-0.17, 0.06, -0.05), (-10, -30, 55)),
                    (16, "weapon", (0, 0, 0), (0, 0, 0))]
    clip["inspect"] = [(0, "weapon", (0, 0, 0), (0, 0, 0)), (18, "weapon", (-0.08, 0.02, 0.07), (5, -80, 40)),
                       (48, "weapon", (-0.08, 0.02, 0.07), (5, -90, 45)), (62, "weapon", (-0.06, 0.03, 0.08), (5, 90, 45)),
                       (85, "weapon", (-0.06, 0.03, 0.08), (5, 95, 45)), (96, "weapon", (0.0, 0.0, 0.04), (0, 360, 0)),
                       (104, "weapon", (0, 0, 0), (0, 360, 0))]
    return clip


def animate_rig(arm, clips):
    arm.animation_data_create()
    bpy.context.scene.render.fps = FPS
    for name, keys in clips.items():
        act = bpy.data.actions.new(name)
        arm.animation_data.action = act
        for pb in arm.pose.bones:
            pb.rotation_mode = 'XYZ'
            pb.location = (0, 0, 0)
            pb.rotation_euler = (0, 0, 0)
        for frame, bone, loc, rot in sorted(keys, key=lambda k: k[0]):
            pb = arm.pose.bones[bone]
            pb.location = loc
            pb.rotation_euler = tuple(math.radians(r) for r in rot)
            pb.keyframe_insert("location", frame=frame)
            pb.keyframe_insert("rotation_euler", frame=frame)
        track = arm.animation_data.nla_tracks.new()
        track.name = name
        track.strips.new(name, 0, act)
        arm.animation_data.action = None


# Original proportion profiles for the competitive roster. Each gun is our own silhouette
# (barrel length, magazine, stock, optic). They are not copies of another game's models.
GUNS = {
    "p2000": {"kind": "pistol", "slide": 0.15, "barrel": 0.04, "rake": 12},
    "p250": {"kind": "pistol", "slide": 0.145, "barrel": 0.05, "rake": 14},
    "dual_berettas": {"kind": "dual"},
    "fiveseven": {"kind": "pistol", "slide": 0.20, "barrel": 0.05, "mag": "long", "rake": 10},
    "tec9": {"kind": "pistol", "slide": 0.13, "barrel": 0.16, "mag": "long", "rake": 8},
    "cz75": {"kind": "pistol", "slide": 0.155, "barrel": 0.04, "rake": 6, "width": 0.9},
    "deagle": {"kind": "pistol", "slide": 0.22, "barrel": 0.07, "rake": 18, "width": 1.35},
    "r8": {"kind": "revolver", "barrel": 0.14, "width": 1.15},
    "mac10": {"kind": "smg", "barrel": 0.10, "receiver": 0.16, "mag": "long", "stock": "fold"},
    "mp7": {"kind": "smg", "barrel": 0.16, "receiver": 0.20, "mag": "straight", "stock": "fold"},
    "mp5sd": {"kind": "smg", "barrel": 0.18, "receiver": 0.24, "mag": "straight", "stock": "full", "can": True},
    "ump45": {"kind": "smg", "barrel": 0.16, "receiver": 0.22, "mag": "long", "stock": "full", "width": 1.15},
    "p90": {"kind": "smg", "barrel": 0.22, "receiver": 0.32, "mag": "top", "stock": "bull"},
    "bizon": {"kind": "smg", "barrel": 0.18, "receiver": 0.22, "mag": "helical", "stock": "full"},
    "galil": {"kind": "rifle", "barrel": 0.34, "receiver": 0.30, "mag": "curved", "stock": "full"},
    "famas": {"kind": "rifle", "barrel": 0.26, "receiver": 0.34, "mag": "straight", "stock": "bull", "carry": True},
    "m4a1s": {"kind": "rifle", "barrel": 0.20, "receiver": 0.26, "mag": "straight", "stock": "full", "can": True},
    "sg553": {"kind": "rifle", "barrel": 0.32, "receiver": 0.28, "mag": "curved", "stock": "full", "optic": True},
    "aug": {"kind": "rifle", "barrel": 0.34, "receiver": 0.30, "mag": "straight", "stock": "bull", "optic": True},
    "ssg08": {"kind": "sniper", "barrel": 0.52, "receiver": 0.26, "mag": "straight", "stock": "full", "optic": True, "wood": True},
    "scar20": {"kind": "sniper", "barrel": 0.46, "receiver": 0.32, "mag": "straight", "stock": "full", "optic": True},
    "g3sg1": {"kind": "sniper", "barrel": 0.44, "receiver": 0.30, "mag": "straight", "stock": "full", "optic": True, "wood": True},
    "xm1014": {"kind": "shotgun", "barrel": 0.48, "mag": "tube", "stock": "full"},
    "mag7": {"kind": "shotgun", "barrel": 0.26, "mag": "box", "stock": "full"},
    "sawedoff": {"kind": "shotgun", "barrel": 0.16, "mag": "none", "stock": "none", "double": True, "wood": True},
    "negev": {"kind": "lmg", "barrel": 0.40, "receiver": 0.32, "mag": "side", "stock": "full", "bipod": True},
}


def family_parts(m, p):
    """One original gun from a proportion profile. Barrel -X, up +Z, grip at the origin."""
    metal = m["metal"]
    body = m["wood"] if p.get("wood") else m["polymer"]
    kind = p["kind"]
    width = p.get("width", 1.0)
    barrel_len = p.get("barrel", 0.22)
    parts = []

    def add(name, size, loc, mat, rot=(0.0, 0.0, 0.0)):
        sx, sy, sz = size
        parts.append(box(name, (sx, sy * width, sz), loc, mat, rot))

    add("grip", (0.042, 0.034, 0.11), (0.015, 0, -0.03), body, (0, math.radians(p.get("rake", 16)), 0))
    add("trigger_guard", (0.07, 0.01, 0.01), (-0.03, 0, 0.0), metal)
    if kind == "revolver":
        add("frame", (0.12, 0.04, 0.05), (-0.04, 0, 0.04), metal)
        parts.append(cylinder("slide", 0.02 * width, 0.07, (-0.06, 0, 0.045), metal))
        parts.append(cylinder("barrel", 0.008, barrel_len, (-0.10 - barrel_len * 0.5, 0, 0.058), metal))
        add("hammer", (0.02, 0.012, 0.03), (0.04, 0, 0.07), metal)
    elif kind == "dual":
        for side, y in (("a", -0.03), ("b", 0.03)):
            add(f"slide_{side}", (0.16, 0.022, 0.03), (-0.05, y, 0.055), metal)
            add(f"frame_{side}", (0.13, 0.02, 0.02), (-0.04, y, 0.028), body)
            add(f"magazine_{side}", (0.03, 0.014, 0.08), (0.01, y, -0.015), metal)
    elif kind == "pistol":
        slide = p.get("slide", 0.17)
        add("slide", (slide, 0.028, 0.032), (-0.02 - slide * 0.15, 0, 0.055), metal)
        add("frame", (0.14, 0.026, 0.022), (-0.04, 0, 0.028), body)
        mag_h = 0.14 if p.get("mag") == "long" else 0.09
        add("magazine", (0.034, 0.02, mag_h), (0.012, 0, -0.01 - mag_h * 0.25), metal)
        if p.get("can"):
            parts.append(cylinder("can", 0.014, 0.11, (-0.20, 0, 0.055), metal))
        else:
            parts.append(cylinder("barrel", 0.007, max(barrel_len, 0.03),
                                  (-0.12 - slide * 0.2 - barrel_len * 0.3, 0, 0.055), metal))
        add("sight", (0.012, 0.02, 0.008), (0.03, 0, 0.074), metal)
    elif kind == "shotgun":
        add("receiver", (0.22, 0.05, 0.07), (-0.08, 0, 0.05), metal)
        parts.append(cylinder("barrel", 0.013, barrel_len, (-0.18 - barrel_len * 0.5, 0, 0.07), metal))
        if p.get("double"):
            parts.append(cylinder("barrel_b", 0.013, barrel_len, (-0.18 - barrel_len * 0.5, 0, 0.042), metal))
        if p.get("mag") == "box":
            add("magazine", (0.07, 0.04, 0.10), (-0.02, 0, -0.01), metal)
        elif p.get("mag") != "none":
            parts.append(cylinder("tube", 0.011, barrel_len * 0.75, (-0.22 - barrel_len * 0.2, 0, 0.038), metal))
        add("pump", (0.14, 0.05, 0.04), (-0.26, 0, 0.04), body)
        if p.get("stock", "full") == "full":
            add("stock", (0.24, 0.04, 0.075), (0.18, 0, 0.03), body)
            add("stock_butt", (0.02, 0.045, 0.11), (0.31, 0, 0.02), body)
    else:
        rec = p.get("receiver", 0.28)
        add("receiver", (rec, 0.048, 0.06), (-0.04, 0, 0.045), metal)
        parts.append(cylinder("barrel", 0.01, barrel_len,
                              (-0.16 - rec * 0.35 - barrel_len * 0.45, 0, 0.05), metal))
        add("bolt_handle", (0.025, 0.04, 0.012), (0.02, 0.04, 0.072), metal)
        add("handguard", (min(0.22, barrel_len), 0.046, 0.04), (-0.22, 0, 0.042), body)
        mag = p.get("mag", "straight")
        if mag == "top":
            add("magazine", (0.18, 0.045, 0.07), (-0.02, 0, 0.12), metal)
        elif mag == "helical":
            parts.append(cylinder("magazine", 0.028, 0.30, (-0.28, 0, 0.018), metal))
        elif mag == "side":
            add("magazine", (0.16, 0.07, 0.18), (-0.08, 0.07, 0.02), metal)
        elif mag == "curved":
            add("magazine", (0.05, 0.03, 0.20), (-0.12, 0, -0.06), metal, (0, math.radians(-14), 0))
        elif mag == "long":
            add("magazine", (0.04, 0.028, 0.20), (-0.10, 0, -0.06), metal)
        else:
            add("magazine", (0.04, 0.026, 0.14), (-0.10, 0, -0.03), metal)
        stock = p.get("stock", "full")
        if stock == "full":
            add("stock", (0.24, 0.038, 0.07), (0.18, 0, 0.03), body)
            add("stock_butt", (0.02, 0.042, 0.11), (0.31, 0, 0.02), body)
        elif stock == "fold":
            add("stock", (0.16, 0.012, 0.035), (0.14, 0.028, 0.05), metal)
        elif stock == "bull":
            add("stock", (0.14, 0.05, 0.08), (0.12, 0, 0.02), body)
        if p.get("optic"):
            add("optic", (0.16, 0.032, 0.04), (-0.06, 0, 0.11), metal)
            parts.append(cylinder("lens", 0.012, 0.02, (-0.15, 0, 0.11), m["accent"]))
        if p.get("can"):
            parts.append(cylinder("can", 0.016, 0.16, (-0.34 - barrel_len * 0.2, 0, 0.05), metal))
        if p.get("carry"):
            add("carry", (0.18, 0.012, 0.045), (-0.04, 0, 0.12), metal)
        if p.get("bipod"):
            add("bipod_l", (0.012, 0.012, 0.16), (-0.42, -0.04, -0.04), metal)
            add("bipod_r", (0.012, 0.012, 0.16), (-0.42, 0.04, -0.04), metal)
    return parts


def traced_blend(weapon_id):
    """assets_src/weapons/<id>.blend when it was built by trace_weapon.py from a reference."""
    path = os.path.join(ROOT, "assets_src", "weapons", weapon_id + ".blend")
    return path if os.path.exists(path) and os.path.exists(path[:-6] + ".json") else None


def blend_parts(m, weapon_id):
    """Parts of a traced weapon with their cuts and bevels applied (evaluated meshes), each given
    the material its 'os_material' property names. Same convention: barrel -X, grip at origin."""
    path = traced_blend(weapon_id)
    with bpy.data.libraries.load(path, link=False) as (src, dst):
        dst.objects = list(src.objects)
    sources = [o for o in dst.objects if o is not None]
    cutters = bpy.data.collections.new("os_traced_cutters")
    bpy.context.scene.collection.children.link(cutters)
    for o in sources:
        (cutters if o.get("os_material") is None else bpy.context.scene.collection).objects.link(o)
    if weapon_id == "dual_berettas":
        for o in sources:
            if o.name.split(".")[0] in {"slide", "frame"}:
                # Blender 5.3's second bevel explodes the Boolean-cut geometry.
                # Retain the design bevel while skipping the broken micro bevel.
                for modifier in o.modifiers:
                    if modifier.name == "Bevel_micro":
                        modifier.show_viewport = False
                        modifier.show_render = False
    bpy.context.view_layer.update()
    depsgraph = bpy.context.evaluated_depsgraph_get()
    parts = []
    for o in sources:
        if o.type != 'MESH' or o.get("os_material") is None:
            continue
        me = bpy.data.meshes.new_from_object(o.evaluated_get(depsgraph))
        part = bpy.data.objects.new(o.name, me)
        part.matrix_world = o.matrix_world
        bpy.context.scene.collection.objects.link(part)
        me.materials.clear()
        me.materials.append(m.get(o["os_material"], m["metal"]))
        parts.append(part)
    for o in sources:
        bpy.data.objects.remove(o, do_unlink=True)
    bpy.data.collections.remove(cutters)
    return parts


def traced_or(parts_fn, weapon_id):
    """parts_fn, replaced by the traced reference model when assets_src/weapons/<id>.blend exists."""
    return (lambda m: blend_parts(finish_materials(), weapon_id)) if traced_blend(weapon_id) else parts_fn


def dual_blend_parts(m, weapon_id):
    """Two traced pistols side by side (parts suffixed _a/_b), like the procedural 'dual' kind."""
    parts = []
    for side, y in (("a", -0.03), ("b", 0.03)):
        for o in blend_parts(m, weapon_id):
            o.name = f"{o.name}_{side}"
            o.location.y += y
            parts.append(o)
    return parts


def bind_parts(profile, weapon_id=None):
    if weapon_id and traced_blend(weapon_id):
        if profile.get("kind") == "dual":
            return lambda m: dual_blend_parts(finish_materials(), weapon_id)
        return lambda m: blend_parts(finish_materials(), weapon_id)
    return lambda m: family_parts(m, profile)


def build_weapons():
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import openstrike_addon as addon
    assets = os.path.join(ROOT, "assets")
    # The rifle is the PBR vertical slice: textured materials exported through the add-on.
    reset()
    for name, parts_fn in (("rifle", rifle_parts), ("shotgun", shotgun_parts), ("usp_s", usp_s_parts),
                           ("glock17", glock17_parts), ("awp", awp_parts), ("m9_bayonet", m9_bayonet_parts),
                           ("butterfly", butterfly_parts), ("smg", smg_parts), ("lmg", lmg_parts),
                           ("zeus", zeus_parts)):
        reset()
        w = join(traced_or(parts_fn, name)(textured_weapon_materials()), name)
        validate_weapon_length(w, name)
        unwrap(w)
        print("wrote", os.path.relpath(addon.export_glb([w], "weapon", name, assets), ROOT))
    for name, profile in GUNS.items():
        reset()
        w = join(bind_parts(profile, name)(textured_weapon_materials()), name)
        validate_weapon_length(w, name)
        unwrap(w)
        print("wrote", os.path.relpath(addon.export_glb([w], "weapon", name, assets), ROOT))
    build_viewmodels()


def build_viewmodels(only=None):
    """First-person rigs (all, or the ids in `only`). Positions in view space: right +X,
    forward +Y, up +Z, metres."""
    rigs = {
        "rifle": build_rifle_viewmodel_rig,
        "shotgun": lambda: build_viewmodel_rig("shotgun", shotgun_parts, {"pump": "pump"},
                                               grip_r=(0.02, 0.0, -0.02), grip_l=(-0.36, 0.0, 0.01),
                                               bones={"pump": (-0.36, 0.0, 0.04)}, clips=shotgun_viewmodel_clips(),
                                               fp_hands=fp_hold("handguard")),
    }
    pistol_rig = lambda wid, fn: lambda: build_viewmodel_rig(  # noqa: E731
        wid, fn, {"slide": "slide", "magazine": "magazine"}, grip_r=(0.02, 0.0, -0.02), grip_l=(0.03, -0.03, -0.06),
        bones={"slide": (-0.06, 0.0, 0.055), "magazine": (0.028, 0.0, 0.0)}, clips=pistol_viewmodel_clips(),
        offset=(0.06, 0.28, -0.11), fp_hands=fp_hold("pistol"))  # arm's length, centred: isosceles
    knife_rig = lambda wid, fn: lambda: build_viewmodel_rig(  # noqa: E731
        wid, fn, {}, grip_r=(0.04, 0.0, 0.0), grip_l=(0.10, -0.30, -0.45), bones={}, clips=knife_viewmodel_clips(),
        offset=(0.15, 0.32, -0.16), fp_hands=fp_hold("away"), tilt=40.0)  # blade up, as a guard holds it
    rigs["usp_s"] = pistol_rig("usp_s", traced_or(usp_s_parts, "usp_s"))
    rigs["glock17"] = pistol_rig("glock17", traced_or(glock17_parts, "glock17"))
    rigs["m9_bayonet"] = knife_rig("m9_bayonet", m9_bayonet_parts)
    rigs["butterfly"] = knife_rig("butterfly", butterfly_parts)
    rigs["zeus"] = lambda: build_viewmodel_rig(
        "zeus", zeus_parts, {"bolt": "bolt"},
        grip_r=(0.02, 0.0, -0.02), grip_l=(-0.02, 0.03, 0.02),
        bones={"bolt": (-0.09, 0.0, 0.045)},
        clips=zeus_viewmodel_clips(), offset=(0.09, 0.38, -0.12), fp_hands=fp_hold("pistol"))
    rigs["smg"] = lambda: build_viewmodel_rig(
        "smg", smg_parts, {"magazine": "magazine", "bolt": "bolt"},
        grip_r=(0.02, 0.0, -0.02), grip_l=(-0.20, 0.0, 0.02),
        bones={"magazine": (-0.015, 0.0, -0.02), "bolt": (-0.01, 0.0, 0.078)},
        clips=smg_viewmodel_clips(), offset=(0.10, 0.30, -0.13), fp_hands=fp_hold("handguard"))
    rigs["lmg"] = lambda: build_viewmodel_rig(
        "lmg", lmg_parts, {"magazine": "magazine", "bolt": "bolt"},
        grip_r=(0.02, 0.0, -0.02), grip_l=(-0.42, 0.0, 0.03),
        bones={"magazine": (-0.10, 0.065, 0.03), "bolt": (0.04, 0.045, 0.07)},
        clips=lmg_viewmodel_clips(), offset=(0.14, 0.34, -0.19), fp_hands=fp_hold("handguard"))
    rigs["awp"] = lambda: build_viewmodel_rig("awp", traced_or(awp_parts, "awp"), {"bolt": "bolt", "magazine": "magazine"},
                                              grip_r=(0.03, 0.0, -0.02), grip_l=(-0.45, 0.0, 0.0),
                                              bones={"bolt": (0.02, 0.02, 0.072), "magazine": (-0.12, 0.0, 0.02)},
                                              clips=sniper_viewmodel_clips(), offset=(0.13, 0.31, -0.21),
                                              fp_hands=fp_hold("handguard"))

    def long_rig(wid, fn, kind):
        if kind == "shotgun":
            return lambda: build_viewmodel_rig(
                wid, fn, {"pump": "pump"}, grip_r=(0.02, 0.0, -0.02), grip_l=(-0.30, 0.0, 0.01),
                bones={"pump": (-0.26, 0.0, 0.04)}, clips=shotgun_viewmodel_clips(),
                offset=(0.12, 0.32, -0.16), fp_hands=fp_hold("handguard"))
        if kind == "sniper":
            return lambda: build_viewmodel_rig(
                wid, fn, {"bolt": "bolt", "magazine": "magazine"},
                grip_r=(0.03, 0.0, -0.02), grip_l=(-0.40, 0.0, 0.0),
                bones={"bolt": (0.02, 0.04, 0.072), "magazine": (-0.10, 0.0, 0.0)},
                clips=sniper_viewmodel_clips(), offset=(0.13, 0.32, -0.18), fp_hands=fp_hold("handguard"))
        if kind == "lmg":
            return lambda: build_viewmodel_rig(
                wid, fn, {"magazine": "magazine", "bolt": "bolt"},
                grip_r=(0.02, 0.0, -0.02), grip_l=(-0.36, 0.0, 0.02),
                bones={"magazine": (-0.08, 0.06, 0.0), "bolt": (0.02, 0.04, 0.07)},
                clips=lmg_viewmodel_clips(), offset=(0.14, 0.34, -0.18), fp_hands=fp_hold("handguard"))
        if kind == "rifle":
            return lambda: build_viewmodel_rig(
                wid, fn, {"magazine": "magazine", "bolt": "bolt"},
                grip_r=(0.02, 0.0, -0.02), grip_l=(-0.36, 0.0, 0.0),
                bones={"magazine": (-0.12, 0.0, -0.02), "bolt": (0.02, 0.04, 0.07)},
                clips=rifle_viewmodel_clips(), offset=(0.12, 0.32, -0.16), fp_hands=fp_hold("handguard"),
                part_points={"trigger": "trigger", "socket_muzzle": "muzzle_device",
                             "socket_eject": "receiver", "socket_magazine": "magazine"})
        if kind == "smg":
            return lambda: build_viewmodel_rig(
                wid, fn, {"magazine": "magazine", "bolt": "bolt"},
                grip_r=(0.02, 0.0, -0.02), grip_l=(-0.22, 0.0, 0.02),
                bones={"magazine": (-0.08, 0.0, -0.02), "bolt": (0.0, 0.04, 0.07)},
                clips=smg_viewmodel_clips(), offset=(0.10, 0.30, -0.13), fp_hands=fp_hold("handguard"))
        return lambda: build_viewmodel_rig(
            wid, fn, {"magazine": "magazine", "bolt": "bolt"},
            grip_r=(0.02, 0.0, -0.02), grip_l=(-0.36, 0.0, 0.0),
            bones={"magazine": (-0.12, 0.0, -0.02), "bolt": (0.02, 0.04, 0.07)},
            clips=rifle_viewmodel_clips(), offset=(0.12, 0.32, -0.16), fp_hands=fp_hold("handguard"))

    for wid, profile in GUNS.items():
        fn = bind_parts(profile, wid)
        kind = profile["kind"]
        if kind in ("pistol", "revolver", "dual"):
            rigs[wid] = pistol_rig(wid, fn)
        else:
            rigs[wid] = long_rig(wid, fn, kind)
    for weapon_id, build in rigs.items():
        if only is None or weapon_id in only:
            build()

if __name__ == "__main__":
    only = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if len(only) == 2 and only[0] == "viewmodel":  # -- viewmodel <id>: rebuild one rig (Wrench)
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        build_viewmodels({only[1]})
        sys.exit(0)
    if only and only[0] == "weapon":  # -- weapon <id>: world mesh and viewmodel
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import openstrike_addon as addon
        assets = os.path.join(ROOT, "assets")
        fns = {
            "shotgun": shotgun_parts,
            "smg": smg_parts,
            "lmg": lmg_parts,
            "m9_bayonet": m9_bayonet_parts,
            "butterfly": butterfly_parts,
            "zeus": zeus_parts,
        }
        for name, fn in (("rifle", rifle_parts), ("glock17", glock17_parts), ("usp_s", usp_s_parts), ("awp", awp_parts)):
            fns[name] = traced_or(fn, name)
        for name, profile in GUNS.items():
            fns[name] = bind_parts(profile, name)
        names = list(dict.fromkeys(list(GUNS) + [
            "rifle", "shotgun", "glock17", "usp_s", "awp", "m9_bayonet", "butterfly", "smg", "lmg", "zeus"
        ])) if only[1:] == ["roster"] else only[1:]
        for name in names:
            reset()
            mesh = join(soften(fns[name](textured_weapon_materials())), name)
            select_only([mesh])
            bpy.ops.object.shade_smooth_by_angle(angle=math.radians(45))
            validate_weapon_length(mesh, name)
            unwrap(mesh)
            print("wrote", os.path.relpath(addon.export_glb([mesh], "weapon", name, assets), ROOT))
        build_viewmodels(set(names))
        sys.exit(0)
    if not only or "weapons" in only:
        build_weapons()
    if not only or "mannequin" in only:
        build_mannequin()
    if only and only[0] == "character":  # -- character attacker|defender: one team model
        build_team_character(only[1])
    elif not only or "characters" in only:
        for asset_id in TEAM_CHARACTERS:
            build_team_character(asset_id)
