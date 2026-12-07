"""Open-Strike AK-47: rig, sockets, arms and animations built from code around the CC-BY-4.0
"Ak47" model by wburton (credited in NOTICE and docs/third-party-assets.md).

Run headless (writes every output, then saves the editable .blend):
    blender -b --factory-startup --python tools/blender/build_ak47.py
or live in an open Blender (see live_build.py): live('ak47').

Outputs (paths follow the engine's conventions, see docs/ak47-production-pipeline.md):
    assets/models/viewmodels/ak47.glb    first-person arms + weapon rig, 12 clips (ak47_*)
    assets/models/weapons/ak47.glb       third-person / world model (lighter detail)
    assets/models/weapons/ak47_dropped.glb  dropped-on-the-ground model (origin at its centre)
    assets/materials/ak47_*.png          PBR layers: base colour, _normal, _orm (AO/rough/metal)
    assets_src/weapons/rifles/ak47/source/ak47.blend   editable source (all three configurations)

Design: generic AK pattern (stamped receiver, wood furniture, slant brake), real proportions
from docs/research/ak47-reference.md. Weapon space: barrel -X, up +Z, right +Y, metres, origin
where the right hand holds the pistol grip.
"""
import math
import os
import sys

import bmesh
import bpy
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_defaults as bd  # noqa: E402

ROOT = bd.ROOT
ASSETS = os.path.join(ROOT, "assets")
SOURCE = os.path.join(ROOT, "assets_src", "weapons", "rifles", "ak47", "source", "ak47.blend")

# Where the hands hold it (weapon space) and the moving parts' pivots.
GRIP_R = (0.012, 0.0, -0.048)   # pistol grip centre, from assets/source/weapons/ak47.json
GRIP_L = (-0.300, 0.0, 0.005)   # lower handguard
BONES = {
    "magazine": (-0.168, 0.0, 0.006),     # front top of the magazine: it rocks about this lug
    "bolt": (-0.166, 0.023, 0.060),       # bolt carrier + charging handle
    "trigger": (-0.054, 0.0, -0.002),
    "selector": (-0.020, 0.0165, 0.027),
    "magrelease": (-0.099, 0.0, -0.007),
}
# trigger_guard is listed before trigger so the guard stays on the weapon.
# mag_catch is the paddle; its bone is magrelease.
ROLES = {
    "trigger_guard": "weapon",
    "magazine": "magazine",
    "bolt": "bolt",
    "trigger": "trigger",
    "selector": "selector",
    "mag_catch": "magrelease",
}
SOCKETS = {
    "socket_muzzle": (-0.606, 0.0, 0.031),
    "socket_eject": (-0.129, 0.025, 0.052),
    "socket_magazine": (-0.175, 0.0, -0.045),
    "socket_hand_r": GRIP_R,
    "socket_hand_l": GRIP_L,
}


# --- Source model (CC-BY-4.0, see assets_src/.../wburton_cc_by/license.txt) -------------------
# "Ak47" by wburton, https://sketchfab.com/3d-models/ak47-831519a097d84e079fd8bc4b15e5b57d.
# Source space: millimetre-ish units, muzzle -Z, up +Y, right +X. Parts by vertex group.
SRC = os.path.join(ROOT, "assets_src", "weapons", "rifles", "ak47", "source", "wburton_cc_by", "scene.gltf")
SRC_LENGTH = 938.2           # source units, butt plate to muzzle
SCALE = 0.880 / SRC_LENGTH   # to the real overall length (docs/research/ak47-reference.md)
SRC_ORIGIN = (185.0, 30.0)   # (z, y) of the grip top: becomes the weapon origin
SRC_ROLES = {"Bone_00": "receiver", "Bone.001_02": "magazine", "Bone.003_03": "bolt"}  # rest dropped


def to_weapon(co):
    """Source (x, y, z) -> weapon space (barrel -X, right +Y, up +Z), metres, origin at the grip."""
    return Vector(((co.z - SRC_ORIGIN[0]) * SCALE, co.x * SCALE, (co.y - SRC_ORIGIN[1]) * SCALE))


def ak47_parts(_materials=None, detail="view"):
    """Imports the source model and returns one object per role: receiver, magazine, bolt
    (named so the viewmodel rig skins them to their bones). Keeps the author's UVs and PBR
    material; the spare reload magazine and loose cartridges are left out."""
    if bd.traced_blend("ak47"):  # our own model, traced from the AKM reference photo
        parts = bd.blend_parts(bd.finish_materials(), "ak47")
        for o in parts:
            bd.unwrap(o)
        return parts
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=SRC)
    imported = [o for o in bpy.data.objects if o not in before]
    src = next(o for o in imported if o.type == 'MESH' and o.vertex_groups)
    world = src.matrix_world.copy()
    parts = []
    for group, role in SRC_ROLES.items():
        mesh = src.data.copy()
        index = src.vertex_groups[group].index
        bm = bmesh.new()
        bm.from_mesh(mesh)
        deform = bm.verts.layers.deform.active
        drop = [v for v in bm.verts
                if not v[deform] or max(v[deform].items(), key=lambda kv: kv[1])[0] != index]
        bmesh.ops.delete(bm, geom=drop, context='VERTS')
        for v in bm.verts:
            v.co = to_weapon(world @ v.co)
        bm.normal_update()
        bm.to_mesh(mesh)
        bm.free()
        obj = bpy.data.objects.new(role, mesh)
        obj.vertex_groups.clear()
        bpy.context.collection.objects.link(obj)
        parts.append(obj)
    for o in imported:
        bpy.data.objects.remove(o)
    return parts


# --- Build helpers -----------------------------------------------------------------------------

# --- Animations (viewmodel) --------------------------------------------------------------------
# Keys: (frame, bone, location, rotation degrees) in the bone's view-space axes (right +X,
# forward +Y, up +Z). ik_hand_l offsets are from its rest on the handguard. 30 fps.

ON_MAG = (0.004, -0.170, -0.085)
MAG_PALM = (0.004, -0.170, -0.150)
POUCH = (-0.060, -0.300, -0.420)
ON_HANDLE = (0.045, -0.232, 0.041)
REST = (0, 0, 0)


def k(frame, bone, loc=REST, rot=REST):
    return (frame, bone, loc, rot)


def ak47_clips():
    fk = bd.finger_keys
    c = {}
    c["ak47_idle"] = [k(0, "weapon"), k(45, "weapon", (0, 0.001, 0.0025), (0.5, 0.2, 0)), k(90, "weapon")]
    # Idle variation: the support hand slides back and regrips, the weapon cants a touch.
    c["ak47_idle_variation"] = [
        k(0, "weapon"), k(18, "weapon", (0.004, 0, 0.004), (1.5, -6, 2)), k(55, "weapon", (0.004, 0, 0.004), (1.5, -6, 2)),
        k(75, "weapon"),
        k(0, "ik_hand_l"), k(20, "ik_hand_l", (0, -0.035, -0.012)), k(34, "ik_hand_l", (0, -0.035, -0.012)),
        k(48, "ik_hand_l"), *fk("l", 0, 0), *fk("l", 18, 35), *fk("l", 36, 35), *fk("l", 48, 0)]
    c["ak47_draw"] = [k(0, "weapon", (0.05, -0.14, -0.30), (-50, 0, 25)), k(12, "weapon", (0, 0.01, 0.006), (3, 0, 0)),
                      k(20, "weapon")]
    # Equip (first draw): up, then the left hand racks the charging handle.
    c["ak47_equip"] = [
        k(0, "weapon", (0.05, -0.14, -0.30), (-50, 0, 25)), k(12, "weapon", (0, 0, 0), (2, 8, 4)),
        k(30, "weapon", (0, 0, 0), (2, 12, 6)), k(42, "weapon"),
        k(0, "ik_hand_l"), k(12, "ik_hand_l"), k(19, "ik_hand_l", ON_HANDLE),
        k(23, "ik_hand_l", (ON_HANDLE[0], ON_HANDLE[1] - 0.085, ON_HANDLE[2])), k(25, "ik_hand_l", (0.03, -0.30, 0.0)),
        k(36, "ik_hand_l"),
        k(0, "bolt"), k(19, "bolt"), k(23, "bolt", (0, -0.085, 0)), k(25, "bolt"),
        *fk("l", 14, 0), *fk("l", 17, 40), *fk("l", 19, 0), *fk("l", 24, 40), *fk("l", 34, 0)]
    # Fire: one cycle fits the 0.1 s between shots at 600 rpm; restarted every shot.
    c["ak47_fire"] = [
        k(0, "weapon"), k(1, "weapon", (0, -0.020, 0.004), (2.2, 0, 0.5)), k(3, "weapon"),
        k(0, "bolt"), k(1, "bolt", (0, -0.080, 0)), k(3, "bolt"),
        k(0, "trigger"), k(1, "trigger", (0, 0, 0), (-12, 0, 0)), k(3, "trigger")]
    c["ak47_dry_fire"] = [k(0, "trigger"), k(2, "trigger", (0, 0, 0), (-14, 0, 0)), k(6, "trigger"),
                          k(0, "weapon"), k(2, "weapon", (0, -0.003, 0), (0.4, 0, 0)), k(6, "weapon")]
    # Reload: thumb the paddle, rock the magazine forward and out, fetch a fresh one, hook the
    # front lug, rock it back until it locks, slap and return to the handguard.
    tilt = ((0.0, 0.02, 0.03), (6, 24, -4))
    reload = [
        k(0, "weapon"), k(10, "weapon", *tilt), k(58, "weapon", *tilt), k(70, "weapon"),
        k(0, "ik_hand_l"), k(10, "ik_hand_l", ON_MAG), k(14, "ik_hand_l", (ON_MAG[0], ON_MAG[1] + 0.02, ON_MAG[2] - 0.02)),
        k(20, "ik_hand_l", (0.0, -0.20, -0.30)), k(30, "ik_hand_l", POUCH), k(40, "ik_hand_l", MAG_PALM),
        k(46, "ik_hand_l", ON_MAG), k(50, "ik_hand_l", (ON_MAG[0], ON_MAG[1], ON_MAG[2] + 0.012)),
        k(62, "ik_hand_l"),
        k(0, "magazine"), k(12, "magazine"), k(16, "magazine", (0, 0.004, -0.004), (14, 0, 0)),
        k(20, "magazine", (0.02, -0.04, -0.20), (40, 0, -10)), k(26, "magazine", (0.08, -0.10, -0.90), (80, 0, -30)),
        k(30, "magazine", (0.0, -0.13, -0.32), (25, 0, 0)), k(40, "magazine", (0, -0.01, -0.05), (16, 0, 0)),
        k(45, "magazine", (0, 0.004, -0.004), (14, 0, 0)), k(50, "magazine"),
        k(0, "magrelease"), k(11, "magrelease"), k(14, "magrelease", (0, 0, 0), (-18, 0, 0)), k(18, "magrelease"),
        *fk("l", 6, 0), *fk("l", 10, 30), *fk("l", 14, 0), *fk("l", 26, 45), *fk("l", 30, 0),
        *fk("l", 46, 20), *fk("l", 52, 45), *fk("l", 62, 0)]
    c["ak47_reload"] = reload
    # Empty: the same change, then over the top to the charging handle, pull it back and let go.
    early = [x for x in reload if not ((x[1] == "weapon" and x[0] >= 58) or (x[1] == "ik_hand_l" and x[0] >= 62)
                                       or (x[1].endswith("_l") and x[1] != "ik_hand_l" and x[0] >= 62))]
    c["ak47_reload_empty"] = early + [
        k(58, "ik_hand_l", (0.02, -0.20, 0.02)), k(64, "ik_hand_l", ON_HANDLE),
        k(68, "ik_hand_l", (ON_HANDLE[0], ON_HANDLE[1] - 0.085, ON_HANDLE[2])), k(70, "ik_hand_l", (0.03, -0.32, 0.0)),
        k(82, "ik_hand_l"),
        k(0, "bolt"), k(64, "bolt"), k(68, "bolt", (0, -0.085, 0)), k(70, "bolt"),
        k(64, "weapon", (0.0, 0.02, 0.03), (6, 32, -4)), k(72, "weapon", *tilt), k(84, "weapon"),
        *fk("l", 60, 30), *fk("l", 64, 0), *fk("l", 69, 40), *fk("l", 80, 0)]
    # Inspect: roll to show the left side, then the right (selector, ejection port), tap the
    # magazine, back to ready.
    c["ak47_inspect"] = [
        k(0, "weapon"), k(22, "weapon", (-0.07, 0.03, 0.07), (8, -18, 55)), k(55, "weapon", (-0.07, 0.03, 0.07), (8, -22, 60)),
        k(75, "weapon", (-0.02, 0.03, 0.04), (-6, 55, 18)), k(105, "weapon", (-0.02, 0.03, 0.04), (-6, 60, 15)),
        k(118, "weapon", (0, 0.01, 0.01), (2, 10, 2)), k(130, "weapon", (0, 0.01, 0.01), (2, 10, 2)), k(145, "weapon"),
        k(0, "ik_hand_l"), k(105, "ik_hand_l"), k(114, "ik_hand_l", ON_MAG), k(118, "ik_hand_l", (ON_MAG[0], ON_MAG[1], ON_MAG[2] + 0.015)),
        k(122, "ik_hand_l", ON_MAG), k(134, "ik_hand_l"),
        k(0, "selector"), k(80, "selector"), k(84, "selector", (0, 0, 0), (-12, 0, 0)), k(92, "selector", (0, 0, 0), (-12, 0, 0)),
        k(96, "selector"),
        *fk("l", 108, 30), *fk("l", 114, 0), *fk("l", 128, 0)]
    c["ak47_holster"] = [k(0, "weapon"), k(10, "weapon", (0.05, -0.14, -0.32), (-45, 0, 25))]
    c["ak47_lower"] = [k(0, "weapon"), k(10, "weapon", (0.04, -0.03, -0.10), (-28, 0, 30))]
    c["ak47_raise"] = [k(0, "weapon", (0.04, -0.03, -0.10), (-28, 0, 30)), k(10, "weapon")]
    # Every clip keys the index finger on the trigger at rest so it never drifts.
    for clip in c.values():
        last = max(x[0] for x in clip)
        clip += [k(0, "index_01_r"), k(last, "index_01_r")]
    return c


# --- Build -------------------------------------------------------------------------------------

def collection(name):
    col = bpy.data.collections.get(name) or bpy.data.collections.new(name)
    if col.name not in bpy.context.scene.collection.children:
        bpy.context.scene.collection.children.link(col)
    bpy.context.view_layer.active_layer_collection = bpy.context.view_layer.layer_collection.children[name]
    return col


def smooth(o):
    bd.select_only([o])
    bpy.ops.object.shade_smooth_by_angle(angle=math.radians(40))


def build_world_and_dropped():
    import openstrike_addon as addon
    collection("ak47_world")
    world = bd.join(ak47_parts(detail="world"), "ak47_world")
    smooth(world)
    print("wrote", os.path.relpath(addon.export_glb([world], "weapon", "ak47", ASSETS), ROOT))
    collection("ak47_dropped")
    dropped = world.copy()
    dropped.data = world.data.copy()
    dropped.name = "ak47_dropped"
    bpy.context.collection.objects.link(dropped)
    # Origin at the centre of the bounds so it lies and spins naturally on the ground.
    lo = Vector([min(v.co[i] for v in dropped.data.vertices) for i in range(3)])
    hi = Vector([max(v.co[i] for v in dropped.data.vertices) for i in range(3)])
    centre = (lo + hi) / 2
    for v in dropped.data.vertices:
        v.co -= centre
    print("wrote", os.path.relpath(addon.export_glb([dropped], "weapon", "ak47_dropped", ASSETS), ROOT))
    print("world bounds (m):", tuple(round(x, 3) for x in (hi - lo)))
    world.location = (0, 1.5, 0)  # out of the viewmodel's way in the saved file
    dropped.location = (0, 2.2, 0)
    return world, dropped


def build_viewmodel():
    import openstrike_addon as addon
    collection("ak47_viewmodel")
    arm, body = bd.build_viewmodel_rig(
        "ak47", lambda _m: ak47_parts(detail="view"), ROLES, grip_r=GRIP_R, grip_l=GRIP_L, bones=BONES,
        clips=ak47_clips(), materials=lambda: {}, sockets=SOCKETS, keep_scene=True, export=False, keep_uvs=True,
        fp_hands=bd.fp_hold("handguard"))
    smooth(body)
    print("wrote", os.path.relpath(addon.export_glb([arm, body], "viewmodel", "ak47", ASSETS), ROOT))
    return arm, body


def build_ak47():
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    bd.reset()
    build_world_and_dropped()
    build_viewmodel()
    os.makedirs(os.path.dirname(SOURCE), exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=SOURCE, compress=True)
    print("saved", os.path.relpath(SOURCE, ROOT))


if __name__ == "__main__":
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if args[:1] == ["viewmodel"]:  # rebuild only the first-person rig (Wrench > Rebuild)
        bd.reset()
        build_viewmodel()
    else:
        build_ak47()
