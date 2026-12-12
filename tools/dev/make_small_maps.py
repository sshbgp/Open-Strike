#!/usr/bin/env python3
"""Write the small maps as openstrike-wmap JSON into assets/maps/.

  de_small.wmap     defuse: two bombsites, buy zones, cover, mid divider
  masilia.wmap      defuse: harbour street, two sites, cover (old Massalia)
  aim_trainer.wmap  practice (name starts with aim_): open room, bot_spawn targets

Units are the wmap units used by default.wmap (a box is x, y, z = its min corner, w, d, h = size).
Run: python3 tools/dev/make_small_maps.py   (then Wrench --validate the files)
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


def prop_block(name, x, y):
    o = obj("prop_static", name, x, y, 0.0, 0.0, 0.0, 0.0, layer="default")
    o["model"] = "assets/models/map/panier_block.glb"
    return o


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


def masilia():
    """The Blender builder dresses these collision footprints in map units."""
    objects = [
        # Leave two stairwells open in the street deck.
        brush("street_south", -1200, -900, -144, 2400, 550, 144, "asphalt"),
        brush("street_north", -1200, -190, -144, 2400, 1090, 144, "asphalt"),
        brush("street_west", -1200, -350, -144, 420, 160, 144, "asphalt"),
        brush("street_east", 780, -350, -144, 420, 160, 144, "asphalt"),
        brush("street_deck", -516, -350, -20, 1032, 160, 20, "asphalt"),
        brush("tunnel_floor", -780, -350, -144, 1560, 160, 24),

        brush("sea_clip", -1200, -922, 0, 2400, 16, 420, "playerclip"),
        dict(prop_block("marseille", 0, 0), model="assets/models/map/masilia.glb"),
        zone("bombsite_a", "site_a", 620, 550, 380, 300, "A"),
        zone("bombsite_b", "site_b", -1080, -820, 380, 300, "B"),
        zone("buyzone", "t_buy", 690, -880, 480, 260, "t"),
        zone("buyzone", "ct_buy", -1100, 380, 510, 220, "ct"),
    ]
    for name, x, y, w, d, h in [
        ("quai", -1200, -906, 2400, 12, 38),
        ("west", -1230, -900, 30, 1800, 380),
        ("east", 1200, -900, 30, 1800, 360),
        ("north", -1200, 900, 2400, 30, 380),
        ("panier", 80, 310, 320, 220, 390),
        ("olive", -570, 310, 230, 220, 350),
        ("figuier", -340, 310, 260, 220, 300),
        ("verrerie", -400, 680, 240, 220, 290),
        ("postes", -590, 620, 190, 280, 365),
        ("arches", -820, -60, 220, 240, 360),
        ("marche", -130, -60, 210, 210, 325),
        ("calanque", 470, -100, 210, 250, 325),
        ("bleu", 790, 320, 220, 150, 360),
        ("ruelle", 1010, 320, 190, 150, 305),
        ("savon", 550, 320, 240, 150, 280),
        ("moulins", -160, 680, 520, 220, 340),
        ("mairie", -1050, 620, 460, 280, 420),
        ("halles", -600, -60, 470, 240, 295),
        ("cafe", 240, -100, 230, 250, 260),
        ("fort", -1030, -480, 310, 76, 158),
        ("bastion", -620, -730, 92, 250, 180),
        ("docks", 320, -800, 320, 230, 230),
        ("kiosque", -160, -580, 280, 170, 134),
        ("cargo", 870, -500, 260, 100, 105),
        ("cargo_mid", 815, -60, 108, 230, 105),
        ("crate_a", 780, 650, 96, 90, 68),
        ("crate_b", -940, -700, 100, 84, 66),
        ("crate_mid", 110, -48, 73, 80, 60),
        ("crate_fish", -440, -300, 120, 84, 66),
        ("crate_west", -990, 50, 124, 112, 90),
    ]:
        objects.append(brush(name, x, y, 0, w, d, h, "nodraw"))
    for side in (-1, 1):
        for i in range(9):
            x = 756 - 24*i if side == 1 else -780 + 24*i
            objects.append(brush(f"stair_{side}_{i}", x, -350, -120, 24, 160, 108-12*i))
        for y in (-353, -192):
            objects.append(brush(f"rail_{side}_{y}", -780 if side < 0 else 516, y, 0, 264, 5, 41, "nodraw"))
        x = 490 if side == 1 else -506
        for y in (-350, -222):
            objects.append(brush(f"door_{side}_{y}", x, y, -120, 16, 32, 100))
        objects.append(brush(f"lintel_{side}", x, -318, -32, 16, 96, 12))
    for x in range(-400,401,200):
        objects.append(dict(obj("light", f"lamp_{x}", x, -270, -40, 0, 0, 0),
                            color=[1.0, .8, .52], intensity=2.5, radius=240))
    for team, angle, starts in [
        ("terrorist", 90, [(780,-790), (940,-700), (1020,-800), (760,-660), (1100,-680)]),
        ("counter_terrorist", 270, [(-940,540), (-800,520), (-700,470), (-880,450), (-1040,460)]),
    ]:
        for i, (x, y) in enumerate(starts, 1):
            objects.append(point(team + "_spawn", f"{team}_{i}", x, y, angle=angle))
    # Keep the entire tunnel above the simulation ground plane.
    for item in objects:
        item["z"] += 144
    return wmap("masilia", objects)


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
    for name, data in (("de_small", de_small()), ("masilia", masilia()), ("aim_trainer", aim_trainer())):
        path = os.path.join(MAPS, f"{name}.wmap")
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            json.dump(data, f, indent=2)
            f.write("\n")
        print("wrote", os.path.relpath(path, ROOT))


if __name__ == "__main__":
    main()
