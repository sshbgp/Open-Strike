#!/usr/bin/env python3
"""Write the two small test maps as openstrike-wmap JSON into assets/maps/.

  de_small.wmap     defuse: two bombsites, buy zones, cover, mid divider
  aim_trainer.wmap  practice (name starts with aim_): open room, bot_spawn targets

Units are the wmap units used by default.wmap (a box is x, y, z = its min corner, w, d, h = size).
Run: python3 tools/dev/make_small_maps.py   (then Wrench --validate both files)
"""
import json
import os

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
MAPS = os.path.join(ROOT, "assets", "maps")

LAYERS = [
    {"id": "default", "locked": False, "name": "Shell", "visible": True},
    {"id": "lanes", "locked": False, "name": "Routes and cover", "visible": True},
    {"id": "objectives", "locked": False, "name": "Spawns and objectives", "visible": True},
]


def obj(kind, name, x, y, z, w, d, h, *, layer="default", material="concrete", angle=0.0, prop=""):
    return {
        "angle": angle, "d": d, "group": "", "h": h, "hidden": False, "id": name, "kind": kind,
        "layer": layer, "locked": False, "material": material, "model": "assets/props/crate.gltf",
        "name": name, "planes": [], "properties": [], "property": prop, "scale": 1.0,
        "slope_height": 0.0, "w": w, "x": x, "y": y, "z": z,
    }


def brush(name, x, y, z, w, d, h, material="concrete"):
    return obj("brush", name, x, y, z, w, d, h, material=material)


def point(kind, name, x, y, angle=0.0):
    return obj(kind, name, x, y, 1.0, 0.0, 0.0, 0.0, layer="objectives", angle=angle)


def zone(kind, name, x, y, w, d, prop=""):
    return obj(kind, name, x, y, 0.0, w, d, 80.0, layer="objectives", material="default", prop=prop)


def wmap(name, objects):
    return {"author": "Open-Strike", "format": "openstrike-wmap", "layers": LAYERS, "name": name,
            "objects": objects, "version": 1}


def de_small():
    objects = [
        brush("floor", -1000, -800, -16, 2000, 1600, 16, "asphalt"),
        brush("wall_west", -1016, -800, 0, 16, 1600, 192),
        brush("wall_east", 1000, -800, 0, 16, 1600, 192),
        brush("wall_south", -1000, -816, 0, 2000, 16, 192),
        brush("wall_north", -1000, 800, 0, 2000, 16, 192),
        # Mid divider with a centre gap (y -200..200).
        brush("divider_south", -60, -800, 0, 20, 600, 192),
        brush("divider_north", -60, 200, 0, 20, 600, 192),
        # Cover.
        brush("crate_a", -600, 300, 0, 120, 120, 60),
        brush("crate_b", 500, -400, 0, 120, 120, 60),
        brush("crate_c", -300, -500, 0, 100, 100, 60),
        zone("bombsite_a", "site_a", -950, 400, 500, 380, "A"),
        zone("bombsite_b", "site_b", 450, -780, 500, 380, "B"),
        zone("buyzone", "t_buy", -980, -790, 300, 300, "t"),
        zone("buyzone", "ct_buy", 680, 490, 300, 300, "ct"),
        point("terrorist_spawn", "terrorist_1", -800, -600, angle=0.0),
        point("terrorist_spawn", "terrorist_2", -800, -450, angle=0.0),
        point("terrorist_spawn", "terrorist_3", -700, -700, angle=0.0),
        point("terrorist_spawn", "terrorist_4", -700, -350, angle=0.0),
        point("counter_terrorist_spawn", "counter_terrorist_1", 800, 600, angle=180.0),
        point("counter_terrorist_spawn", "counter_terrorist_2", 800, 450, angle=180.0),
        point("counter_terrorist_spawn", "counter_terrorist_3", 700, 700, angle=180.0),
        point("counter_terrorist_spawn", "counter_terrorist_4", 700, 350, angle=180.0),
    ]
    return wmap("de_small", objects)


def aim_trainer():
    objects = [
        brush("floor", -1200, -600, -16, 2400, 1200, 16, "concrete"),
        brush("wall_west", -1216, -600, 0, 16, 1200, 256),
        brush("wall_east", 1200, -600, 0, 16, 1200, 256),
        brush("wall_south", -1200, -616, 0, 2400, 16, 256),
        brush("wall_north", -1200, 600, 0, 2400, 16, 256),
        point("terrorist_spawn", "terrorist_1", -900, 0, angle=0.0),
        point("counter_terrorist_spawn", "counter_terrorist_1", 900, 0, angle=180.0),
        zone("buyzone", "t_buy", -1180, -580, 300, 300, "t"),  # validator wants a buy zone on every map
    ]
    # Six targets across the room at three distances, on both sides.
    targets = [(200, -400), (200, 0), (200, 400), (700, -300), (700, 300), (1000, 0)]
    for i, (x, y) in enumerate(targets, start=1):
        objects.append(point("bot_spawn", f"target_{i}", x, y, angle=180.0))
    return wmap("aim_trainer", objects)


def main():
    for name, data in (("de_small", de_small()), ("aim_trainer", aim_trainer())):
        path = os.path.join(MAPS, f"{name}.wmap")
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            json.dump(data, f, indent=2)
            f.write("\n")
        print("wrote", os.path.relpath(path, ROOT))


if __name__ == "__main__":
    main()
