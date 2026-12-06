"""Watch the starter content being built inside an open Blender window.

Runs the same code as build_defaults.py, but in the live session: the scene is cleared without
resetting Blender (so the MCP server and UI survive), the viewport redraws after every part, and
the finished rig plays its clips. Sent through blender_bridge.py, e.g. from WSL:

    python3 tools/blender/blender_bridge.py -c "exec(open(r'<repo>/tools/blender/live_build.py').read()); live('mannequin')"

live(what, delay): what = "mannequin" | "weapons"; delay = seconds to pause per part.
Exports write the same files as the headless build.
"""
import importlib
import math
import os
import sys
import time

import bpy

HERE = os.path.dirname(os.path.abspath(__file__)) if "__file__" in globals() else \
    r"\\wsl.localhost\Debian\home\siR\open-strike\tools\blender"
sys.path.insert(0, HERE)
import build_defaults as bd  # noqa: E402

importlib.reload(bd)


def _show(delay):
    bpy.ops.wm.redraw_timer(type='DRAW_WIN_SWAP', iterations=1)
    time.sleep(delay)


def _soft_reset():
    for collection in (bpy.data.objects, bpy.data.meshes, bpy.data.armatures, bpy.data.actions,
                       bpy.data.materials, bpy.data.images):
        for item in list(collection):
            collection.remove(item)


def _frame_all():
    for area in bpy.context.screen.areas:
        if area.type == 'VIEW_3D':
            region = next(r for r in area.regions if r.type == 'WINDOW')
            with bpy.context.temp_override(area=area, region=region):
                bpy.ops.view3d.view_all()
            area.spaces[0].shading.type = 'SOLID'
            area.spaces[0].shading.color_type = 'MATERIAL'


def live(what="mannequin", delay=0.08):
    bd.reset = _soft_reset
    for name in ("blob", "arm_segment", "box", "cylinder"):  # redraw after every new part
        original = getattr(bd, name)

        def wrapped(*args, _original=original, **kwargs):
            obj = _original(*args, **kwargs)
            _frame_all()
            _show(delay)
            return obj
        setattr(bd, name, wrapped)
    if what == "ak47":
        import build_ak47
        importlib.reload(build_ak47)
        build_ak47.build_ak47()
    elif what == "mannequin":
        bd.build_mannequin()
    else:
        bd.build_weapons()
    _frame_all()
    rig = next((o for o in bpy.data.objects if o.type == 'ARMATURE'), None)
    if rig and rig.animation_data and rig.animation_data.nla_tracks:
        play({"mannequin": "run", "ak47": "ak47_reload"}.get(what, "fire"))
    return {"built": what, "objects": len(bpy.data.objects)}


def play(clip, rig_name=None):
    """Loop one clip of the rig in the viewport (other NLA tracks muted)."""
    rig = next(o for o in bpy.data.objects if o.type == 'ARMATURE' and (rig_name is None or o.name == rig_name))
    for track in rig.animation_data.nla_tracks:
        track.mute = track.name != clip
    action = bpy.data.actions[clip]
    scene = bpy.context.scene
    scene.frame_start, scene.frame_end = int(action.frame_range[0]), int(action.frame_range[1])
    if not bpy.context.screen.is_animation_playing:
        bpy.ops.screen.animation_play()
    return {"playing": clip}


def snap(path, clip, frame=0, view="FRONT_RIGHT", gun=None):
    """Save a viewport picture of one clip frame (views: FRONT, RIGHT, TOP, FRONT_RIGHT)."""
    from mathutils import Euler
    play(clip)
    _prop_gun(gun or clip)
    if bpy.context.screen.is_animation_playing:
        bpy.ops.screen.animation_cancel(restore_frame=False)
    bpy.context.scene.frame_set(frame)
    angles = {"FRONT": (90, 0, 90), "RIGHT": (90, 0, 0), "TOP": (0, 0, 90), "FRONT_RIGHT": (75, 0, 45)}
    for area in bpy.context.screen.areas:
        if area.type == 'VIEW_3D':
            r3d = area.spaces[0].region_3d
            r3d.view_perspective = 'PERSP'
            r3d.view_rotation = Euler([math.radians(a) for a in angles[view]]).to_quaternion()
            r3d.view_location, r3d.view_distance = (0, 0, 1.0), 3.2
            area.spaces[0].overlay.show_overlays = False
            region = next(r for r in area.regions if r.type == 'WINDOW')
            with bpy.context.temp_override(area=area, region=region):
                bpy.ops.render.opengl(view_context=True)
            bpy.data.images["Render Result"].save_render(path)
            area.spaces[0].overlay.show_overlays = True
            return {"saved": path}


def _prop_gun(clip):
    """Stand-in weapon on the hand socket (barrel along the socket's -Y, like the engine)."""
    rig = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
    old = bpy.data.objects.get("prop_gun")
    if old:
        bpy.data.objects.remove(old)
    length = {"pistol": 0.22, "knife": 0.25, "sniper": 1.15, "shotgun": 1.0}.get(clip.split("_")[-1], 0.85)
    back = {"pistol": 0.03, "knife": 0.0}.get(clip.split("_")[-1], 0.28)  # stock behind the grip
    bpy.ops.mesh.primitive_cube_add(size=1)
    gun = bpy.context.active_object
    gun.name = "prop_gun"
    gun.scale = (0.04, length, 0.07)
    gun.parent, gun.parent_type, gun.parent_bone = rig, 'BONE', "weapon_socket"
    bone_len = rig.data.bones["weapon_socket"].length
    gun.location = (0, -bone_len - (length / 2 - back), 0.04)  # parent_bone space starts at the tail


UPPER = ("ik_hand_r", "ik_hand_l", "spine_02", "spine_03", "neck_01", "head")


def preview(kind="rifle", base="idle"):
    """Make clip 'preview' = the base clip's legs/hips + the weapon type's hold (as in game)."""
    rig = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
    clips = bd.mannequin_clips()
    keys = [k for k in clips[base] if k[1] not in UPPER] + [k for k in clips["hold_" + kind] if k[1] in UPPER]
    for track in list(rig.animation_data.nla_tracks):
        if track.name == "preview":
            rig.animation_data.nla_tracks.remove(track)
    if "preview" in bpy.data.actions:
        bpy.data.actions.remove(bpy.data.actions["preview"])
    bd.animate_character(rig, {"preview": keys})
    return play("preview")
