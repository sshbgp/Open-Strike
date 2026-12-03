#!/ usr / bin / env python3
""
    "Generate the original os_foundry competitive blockout.

    The map is deliberately engine -
    format native(Wrench.wmap) and uses only Open -
    Strike primitives.Run from the repository root : python3 tools / content /
        generate_foundry_map.py ""
                                "

        from __future__ import annotations

        import json from pathlib import Path

        OUT = Path("assets/maps/os_foundry.wmap")

    objects : list[dict] = [] next_id = 0

                                        def ident(prefix : str) -> str : global next_id value = f
              "foundry_{prefix}_{next_id:04d}" next_id
              += 1 return value

                 def add_box(name : str, x : float, y : float, z : float, w : float, d : float,
                             h : float, material : str = "dev_grey", slope_height : float = 0.0, )
                     ->None
    : objects.append({
                 "id" : ident("brush"),
                 "kind" : "brush",
                 "name" : name,
                 "layer" : "default",
                 "group" : "",
                 "hidden" : False,
                 "locked" : False,
                 "x" : x,
                 "y" : y,
                 "z" : z,
                 "w" : w,
                 "d" : d,
                 "h" : h,
                 "slope_height" : slope_height,
                 "angle" : 0.0,
                 "material" : material,
                 "property" : "",
                 "properties" : [],
                 "model" : "",
                 "scale" : 1.0,
             })

          def add_spawn(kind : str, name : str, x : float, y : float, z : float, angle : float)
                     ->None
    : objects.append({
                 "id" : ident(kind),
                 "kind" : kind,
                 "name" : name,
                 "layer" : "default",
                 "group" : "",
                 "hidden" : False,
                 "locked" : False,
                 "x" : x,
                 "y" : y,
                 "z" : z,
                 "w" : 0.0,
                 "d" : 0.0,
                 "h" : 0.0,
                 "angle" : angle,
                 "material" : "dev_grey",
                 "property" : "",
                 "properties" : [],
                 "model" : "",
                 "scale" : 1.0,
             })

          def add_zone(kind : str, name : str, x : float, y : float, z : float, w : float,
                       d : float, h : float, property_value : str)
                     ->None
    : objects.append({
                 "id" : ident(kind),
                 "kind" : kind,
                 "name" : name,
                 "layer" : "default",
                 "group" : "",
                 "hidden" : False,
                 "locked" : False,
                 "x" : x,
                 "y" : y,
                 "z" : z,
                 "w" : w,
                 "d" : d,
                 "h" : h,
                 "angle" : 0.0,
                 "material" : "dev_grey",
                 "property" : property_value,
                 "properties" : [],
                 "model" : "",
                 "scale" : 1.0,
             })

          def add_prop(name : str, model : str, x : float, y : float, z : float,
                       angle : float = 0.0, scale : float = 1.0)
                     ->None
    : objects.append({
                 "id" : ident("prop"),
                 "kind" : "prop_static",
                 "name" : name,
                 "layer" : "default",
                 "group" : "",
                 "hidden" : False,
                 "locked" : False,
                 "x" : x,
                 "y" : y,
                 "z" : z,
                 "w" : 0.0,
                 "d" : 0.0,
                 "h" : 0.0,
                 "angle" : angle,
                 "material" : "dev_grey",
                 "property" : "",
                 "properties" : [],
                 "model" : model,
                 "scale" : scale,
             })

          def add_light(name : str, x : float, y : float, z : float, radius : float)
                     ->None
    : objects.append({
                 "id" : ident("light"),
                 "kind" : "light",
                 "name" : name,
                 "layer" : "default",
                 "group" : "",
                 "hidden" : False,
                 "locked" : False,
                 "x" : x,
                 "y" : y,
                 "z" : z,
                 "w" : 0.0,
                 "d" : 0.0,
                 "h" : 0.0,
                 "angle" : 0.0,
                 "material" : "dev_grey",
                 "property" : str(radius),
                 "properties" : [],
                 "model" : "",
                 "scale" : 1.0,
             })

          def build()
                     ->None :
#Floor and outer shell.
    add_box("floor", -1024, -1024, -16, 2048, 2048, 16,
            "dev_grey") add_box("wall_south", -1024, -1024, 0, 2048, 32, 256, "dev_orange")
        add_box("wall_north", -1024, 992, 0, 2048, 32,
                256, "dev_orange") add_box("wall_west", -1024, -992, 0, 32, 1984, 256,
                                           "dev_orange") add_box("wall_east", 992, -992,
                                                                 0, 32, 1984, 256, "dev_orange")

#Mid divide with two routes.
            add_box("mid_west_wall", -700, -32, 0, 520, 64, 160,
                    "dev_grey") add_box("mid_east_wall", 180, -32, 0, 520, 64, 160,
                                        "dev_grey") add_box("mid_gate_lintel", -180, -32, 160, 360,
                                                            64, 32, "dev_grey")

#A site(west) and B site(east) cover and platforms.
                add_zone("bombsite_a", "bombsite_a", -760, -260, 0, 360, 360, 96,
                         "A") add_box("a_platform", -820, -320, 0, 180, 180, 32,
                                      "dev_grey") add_box("a_cover_left", -900, -120, 0, 64,
                                                          220, 96, "dev_orange")
                    add_box("a_cover_mid", -620, -340, 0, 180, 48, 72, "dev_grey") add_prop(
                        "a_crate", "assets/props/crate.gltf",
                        -700, -180,
                        0,
                        25) add_prop("a_barrel", "assets/models/blockout/barrel.glb", -600, -220, 0, 0)

                        add_zone("bombsite_b", "bombsite_b", 400, -260, 0, 360, 360, 96, "B") add_box(
                            "b_platform", 700,
                            -320, 0, 180, 180, 32,
                            "dev_grey") add_box("b_cover_right", 840, -120, 0, 64, 220, 96, "dev_orange")
                            add_box("b_cover_mid", 440, -340, 0, 180, 48, 72, "dev_grey") add_prop(
                                "b_crate", "assets/props/crate.gltf", 620, -180, 0,
                                -25) add_prop("b_pillar", "assets/models/blockout/cylinder_pillar.glb",
                                              520, -240,
                                              0,
                                              0)

#Spawn courts and buy zones.
                                add_box("t_spawn_wall", -350, -980, 0, 700, 24, 160, "dev_grey") add_box(
                                    "ct_spawn_wall",
                                    -350, 956, 0, 700, 24, 160,
                                    "dev_grey") add_zone("buyzone", "buyzone_t", -300, -940, 0, 600, 220, 96, "T")
                                    add_zone("buyzone", "buyzone_ct", -300, 720, 0, 600, 220, 96, "CT") add_spawn(
                                        "terrorist_spawn", "t_spawn_1",
                                        -220, -860,
                                        0,
                                        90) add_spawn("terrorist_spawn", "t_spawn_2", 0, -860, 0, 90)
                                        add_spawn("terrorist_spawn", "t_spawn_3", 220, -860, 0, 90) add_spawn(
                                            "counter_terrorist_spawn", "ct_spawn_1",
                                            -220, 840, 0,
                                            -90)
                                            add_spawn("counter_terrorist_spawn", "ct_spawn_2", 0,
                                                      840, 0,
                                                      -90)
                                                add_spawn("counter_terrorist_spawn", "ct_spawn_3",
                                                          220, 840,
                                                          0, -90)

#Central cover, ramps and connector props.
                                                    add_box("mid_crate_a", -48, 160, 0, 96, 96, 64, "dev_grey") add_box(
                                                        "mid_crate_b", 48, 160,
                                                        0, 96, 96, 96,
                                                        "dev_orange") add_box("west_ramp", -860, 240,
                                                                              0, 220, 260, 8,
                                                                              "dev_grey",
                                                                              48.0)
                                                        add_box(
                                                            "east_ramp", 640,
                                                            240, 0,
                                                            220, 260, 8, "dev_grey",
                                                            48.0) add_box("west_connector_wall", -520, 360,
                                                                          0, 32, 420,
                                                                          128, "dev_grey")
                                                            add_box(
                                                                "east_connector_wall",
                                                                488, 360, 0, 32, 420, 128,
                                                                "dev_grey")
                                                                add_prop("mid_barrel",
                                                                         "assets/models/blockout/"
                                                                         "barrel.glb",
                                                                         0,
                                                                         0,
                                                                         0,
                                                                         0)
                                                                    add_prop(
                                                                        "west_pipe",
                                                                        "assets/models/blockout/"
                                                                        "pipe.glb",
                                                                        -500, 120, 0, 0)
                                                                        add_prop("east_pipe",
                                                                                 "assets/models/"
                                                                                 "blockout/"
                                                                                 "pipe.glb",
                                                                                 500, 120, 0, 180)

                                                                            add_light("light_a",
                                                                                      -620,
                                                                                      -220,
                                                                                      220, 700)
                                                                                add_light(
                                                                                    "light_b", 620,
                                                                                    -220, 220, 700)
                                                                                    add_light("ligh"
                                                                                              "t_"
                                                                                              "mid",
                                                                                              0, 0,
                                                                                              260,
                                                                                              900)
                                                                                        add_light(
                                                                                            "light_"
                                                                                            "t",
                                                                                            0, -840,
                                                                                            200,
                                                                                            500)
                                                                                            add_light(
                                                                                                "li"
                                                                                                "gh"
                                                                                                "t_"
                                                                                                "c"
                                                                                                "t",
                                                                                                0,
                                                                                                840,
                                                                                                200,
                                                                                                500)

                                                                                                document =
                  {
                      "format" : "openstrike-wmap",
                      "version" : 2,
                      "name" : "os_foundry",
                      "author" : "Open-Strike original content",
                      "layers" : [
                          {"id" : "default", "name" : "Default", "visible" : True, "locked" : False}
                      ],
                      "objects" : objects,
                  } OUT.parent.mkdir(parents = True, exist_ok = True) OUT
                      .write_text(json.dumps(document, indent = 2) + "\n", encoding = "utf-8")
                          print(f "Wrote {OUT} ({len(objects)} objects)")

                              if __name__
                  == "__main__" : build()
