# Content pipeline

All content is original or permissively licensed (CC0 / CC-BY / OFL). Every bundled
third-party file is listed with source and licence in
[third-party-assets.md](third-party-assets.md) — add an entry for anything you add.

## Asset layout

```
assets/
  maps/          .wmap sources, compiled .bsp packages, openstrike.fgd (TrenchBroom)
  materials/     surface textures (one image per material)
  models/
    characters/  player models + animations (default.glb = mannequin)
    viewmodels/  first-person arms + weapon, posed in view space
    weapons/     world/third-person weapon models
    blockout/    simple blockout shapes (pillar, barrel, pipe, rounded cover)
  props/         small props (crate.gltf)
  prefabs/       Wrench .wprefab building blocks
  weapons/       .osweapon weapons made in Weapon Maker (loaded at startup)
  fonts/         UI fonts + OFL licence
  audio/         optional WAV overrides for the generated sounds
```

## Materials

A material is a name that maps to a layer of the renderer's texture array
(`engine/renderer/material_layers.h`). Layers are built at startup: the 29 built-in names
first (fixed indices, so existing maps never change), then every other image in
`assets/materials/` sorted by file name (up to 256 layers).

| Layers | Names | Colour |
|---|---|---|
| 0–9 | `default`, `concrete`, `brick`, `metal`, `wood`, `floor`, `trim`, `glass`, `dev_grey`, `dev_orange` | Texture detail tinted by a built-in colour |
| 10+ | built-in photo materials (`gravel` … `grass_blades`) and every extra file | Photo texture used directly |

**Adding a material:** drop `<name>.jpg` or `.png` into `assets/materials/` and record its
source in `docs/third-party-assets.md`. It appears in Wrench and the game on next launch. An optional
`<name>_normal.jpg` (DirectX convention, as ambientCG's `NormalDX`) adds surface relief, and an
optional `<name>_orm.png` (glTF packing: R = ambient occlusion, G = roughness, B = metallic)
drives the PBR shading. Without them the surface is flat, non-metal and fairly rough.
512 px keeps memory low. Base colour is stored as sRGB and sampled in linear; normal
and ORM maps stay linear. `tools/compress_materials` writes `<name>.osbc` (BC7) and
`<name>_normal.osbc` (BC5) next to the images. The game uses that file when it is
present and otherwise compresses the PNG or JPG at load. ORM stays uncompressed.

**Textured models from Blender:** give a material image textures (Base Color, and optionally
Roughness, Metallic, Normal Map, glTF Occlusion) and export with the Open-Strike add-on. It writes
`assets/materials/<id>_<material>{,_normal,_orm}.png` and names the material `os_<id>_<material>`,
so the textures become engine layers automatically. Untextured materials keep their Base Color.

Blender materials bind to a layer by name: a material called `os_gravel` (or `gravel`,
`Gravel.001`) uses the `gravel` layer.

## Default content (starter kit)

Like an engine's starter content, the game ships with neutral defaults that everything falls
back to. Replace any of them by saving a file with the same name.

| What | File | Used for |
|---|---|---|
| Mannequin | `assets/models/characters/default.glb` | every player and bot (add `attacker.glb` / `defender.glb` to give a team its own model) |
| Weapons | `assets/models/weapons/{knife,pistol,rifle}.glb` | weapons in other players' hands |
| First-person arms + weapon | `assets/models/viewmodels/{knife,pistol,rifle}.glb` | what you see in your own hands |
| Map | `assets/maps/default.wmap` (+ compiled `default.bsp`) | default map in the game and Wrench |

Rebuild all of them (Blender does not need to be open):

```powershell
C:\Users\siR\OpenStrikeBuild\blender\blender-5.3.0-windows-x64\blender.exe -b --python tools\blender\build_defaults.py
# only part of it:  ... build_defaults.py -- weapons     or   -- mannequin
# watch it being built in an open Blender (MCP server running, see tools/blender/live_build.py):
#   python3 tools/blender/blender_bridge.py -c "exec(open(r'<repo>/tools/blender/live_build.py').read()); live('mannequin')"
#   then e.g. play('fire_sniper') to loop one clip
```

## Making your own content in Blender

All 3D files are **glTF binary (`.glb`)**: in Blender use *File > Export > glTF 2.0*, format
*glTF Binary*, and keep *+Y Up* ticked. Work in **metres** (Blender's default).

**A new weapon**
1. In Wrench, open **Tools > Weapon Maker**, set the stats and the name, and save it to
   `assets/weapons/<id>.osweapon` (for example `assets/weapons/smg.osweapon`). The game adds it
   to the weapon list and buy menu next time it starts; the file name is its id.
2. Model the gun in Blender lying on its side: **barrel pointing to −X, top of the gun up (+Z)**,
   origin at the grip. Export to `assets/models/weapons/<id>.glb`.
3. For first-person, put the camera's eye at the origin looking along **+Y**: the gun sits about
   0.1 m right (+X), 0.4 m forward (+Y) and 0.15 m down (−Z), with arms reaching it. Export
   arms + gun together to `assets/models/viewmodels/<id>.glb`. Without this file the game frames
   the world model in front of the camera automatically.

**A new character**
- Start from `assets/models/characters/default.glb` (import it into Blender), or from
  `build_mannequin` in `tools/blender/build_defaults.py`: the original skeleton and every clip
  are authored there. Keep its bone names (the aim and upper-body code use them).
- Keep the bone named `weapon_socket` (on the right hand), at most 64 bones, and these
  animation names (Blender *Actions* / NLA tracks): `idle walk run crouch_idle crouch_walk jump
  fall land death fire reload hit switching`, plus optional `_left`, `_back`, `_right`
  variants of `walk`, `run` and `crouch_walk` for directional movement (missing ones fall back
  to forward). Character faces **+X**, feet at the origin.
- Export with *Animation > NLA Tracks*, and save as `attacker.glb` or `defender.glb`.

**Materials:** a Blender material called `os_<name>` (for example `os_concrete`) uses the game
material with that name; any other material uses its *Base Color*.

**Maps** are made in Wrench (see [wrench.md](wrench.md)). Saving into `assets/maps/` makes the map
appear in the game's map list.

The loader reads positions, normals, UVs, node transforms, skins, animations, base colours and
material names. Run `openstrike_asset_validator.exe assets` to check files before committing.

## Prefabs

`.wprefab` files are groups of Wrench objects saved with **Map > Create Prefab from Selection**.
The bundled library covers stairs (8 and 12 steps), a ramp, doorway, window frame,
catwalk, crate stack, round pillar, barrel, pipe run, rounded cover and a light rig.

## Fonts

`assets/fonts/` holds Inter (Regular, SemiBold; Wrench UI, `Inter-OFL.txt`) and Barlow Semi
Condensed (Medium, Bold; game HUD) under the SIL Open Font
Licence (`OFL.txt`).

## Audio

Every game sound is generated in code at startup (`engine/audio/sound_synth.cpp`), so the
game has full original audio with no files. To replace one, drop a WAV named after it into
`assets/audio/` (any rate/format; it is converted to 48 kHz mono):

| Name | Played when |
|---|---|
| `shot_pistol`, `shot_rifle`, `shot_sniper`, `shot_shotgun` | anyone fires (by weapon category; SMGs/heavies use rifle) |
| `footstep_1` … `footstep_4`, `land` | a character runs (walking and crouching are silent) or lands from a fall |
| `reload_out` | you start a reload |
| `hit_body`, `hit_head`, `kill` | your shot hits / kills; `hit_body` also when you are hit |
| `bomb_beep` | planted bomb, faster as the timer runs out |
| `round_start`, `dry_fire`, `reload_in`, `ui_click`, `ui_hover` | loaded, not yet triggered |

Sounds are positional: stereo pan from the listener's facing, inverse-distance falloff.
Enemy footsteps carry about 1100 units and gunshots about 4500.
Online, other players' shots are detected from their magazine count in snapshots.

## Validation

```powershell
openstrike_asset_validator.exe assets
```

Checks maps and packages, models, skins, animation clips, materials and audio, and is
worth running before every commit that touches `assets/`.
