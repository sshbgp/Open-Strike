#!/usr/bin/env python3
"""Silhouette gate for a traced weapon: renders the model orthographically so it lines up pixel
for pixel with its reference photo, and draws the model's outline (cyan) over the photo.

  overlay_check.py <weapon_id> [out_dir]
Needs the live Blender bridge (tools/blender/blender_bridge.py, port 9876) with the weapon's
.blend open or buildable, and 'ref_image' in assets/source/weapons/<id>.json.
Writes overlay_<n>.png tiles; read them and fix the JSON until the outline sits on the photo.
"""
import json
import os
import subprocess
import sys

from PIL import Image, ImageFilter

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
MIRROR = r"C:\Users\siR\OpenStrikeBuild"
BLENDER = "/mnt/c/Users/siR/OpenStrikeBuild/blender/blender-5.3.0-windows-x64/blender.exe"


def main():
    wid = sys.argv[1]
    out_dir = sys.argv[2] if len(sys.argv) > 2 else f"/tmp/overlay_{wid}"
    spec = json.load(open(os.path.join(ROOT, "assets", "source", "weapons", wid + ".json")))
    photo = Image.open(os.path.join(ROOT, spec["ref_image"])).convert("RGB")
    sc = spec["scale"]
    s = sc["length_m"] / abs(sc["px_to"] - sc["px_from"])
    ox, oy = spec["origin_px"]
    sign = -1.0 if spec.get("muzzle", "right") == "right" else 1.0
    cx, cz = (photo.width / 2 - ox) * s * sign, (oy - photo.height / 2) * s
    # Camera on the side that shows the photographed face: muzzle-left photos show the left (-Y) side.
    cam_y, rot_z = (-2.0, 0) if sign > 0 else (2.0, 180)
    render = MIRROR + rf"\review\overlay_{wid}.png"
    code = f"""
import bpy, math
bpy.ops.wm.open_mainfile(filepath=r'{MIRROR}\\src\\assets\\source\\weapons\\{wid}.blend')
sc = bpy.context.scene
cd = bpy.data.cameras.new('ov'); cd.type = 'ORTHO'; cd.ortho_scale = {photo.width * s}
cam = bpy.data.objects.new('ov', cd); sc.collection.objects.link(cam)
cam.location = ({cx}, {cam_y}, {cz}); cam.rotation_euler = (math.radians(90), 0, math.radians({rot_z}))
sc.camera = cam; sc.render.resolution_x = {photo.width}; sc.render.resolution_y = {photo.height}
sc.render.resolution_percentage = 100; sc.render.engine = 'BLENDER_WORKBENCH'; sc.render.film_transparent = True
for o in bpy.data.objects:
    o.hide_render = o.type == 'MESH' and o.get('os_material') is None and not o.name.endswith(('_l', '_r'))
sc.render.filepath = r'{render}'; bpy.ops.render.render(write_still=True)
result = {{'ok': 1}}
"""
    if os.environ.get("OS_HEADLESS"):  # background Blender: no live session needed, runs in parallel
        subprocess.run([BLENDER, "-b", "--python-expr", code.replace("result = {'ok': 1}", "")],
                       check=True, capture_output=True, stdin=subprocess.DEVNULL)
    else:
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "blender", "blender_bridge.py"), "-c", code],
                       check=True, capture_output=True)
    mask = Image.open("/mnt/c/Users/siR/OpenStrikeBuild/review/" + f"overlay_{wid}.png").split()[-1]
    edge = mask.point(lambda a: 255 if a > 128 else 0).filter(ImageFilter.FIND_EDGES).filter(ImageFilter.MaxFilter(3))
    out = photo.copy()
    out.paste(Image.new("RGB", photo.size, (0, 255, 255)), mask=edge)
    os.makedirs(out_dir, exist_ok=True)
    for i, x0 in enumerate(range(0, photo.width, 1000)):
        p = os.path.join(out_dir, f"overlay_{i}.png")
        out.crop((x0, 0, min(x0 + 1050, photo.width), photo.height)).save(p)
        print(p)


if __name__ == "__main__":
    main()
