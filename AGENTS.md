# Open-Strike: agent guide

Open-Strike is an original competitive FPS on our own C++26 engine, **Briscard**. Its editor is
**Wrench**. The client is Windows-only (Direct3D 11). The dedicated server also builds for Linux.
Match the feel of our reference game as closely as possible, values included. Private research notes live outside this repository; keep names of other games and companies out of public files.

This file is the only documentation. Keep it current: when behaviour, layout or a command changes,
update it in the same change.

## Layout

| Path | Contents |
|---|---|
| `engine/` | Renderer, input, networking, weapons, console, platform |
| `game/` | Client (`client/`), maps (`maps/`), match rules, HUD (`ui/`), viewmodel |
| `server/` | Authoritative 128 Hz simulation and dedicated server |
| `editor/wrench/` | Wrench: map and weapon editor and compiler |
| `tools/` | Blender scripts (`blender/`), dev scripts (`dev/`), labs, the Briscard control client (`briscard/`) |
| `tests/` | GoogleTest suite, built as `os_tests` |
| `assets/` | Runtime assets the game loads (maps, models, materials, audio, fonts) |
| `assets_src/` | Editable sources: weapon specs, hold specs, Blender reference material |
| `cfg/` | Shipped configs (`gamemode_competitive.cfg`, `server.cfg`) |
| `deploy/` | Linux server install and VPS deploy scripts |
| `scripts/` | Windows build, run and setup scripts |

## Build and test

Build on Windows, not in WSL. WSL is only for editing.

- `ai-build [preset]`: syncs this repo to `C:\Users\siR\OpenStrikeBuild\src` and builds
  `build/windows-gcc-release` with MSYS2 GCC through CMake.
- `ai-test [preset]`: builds, then runs `build\<preset>\tests\os_tests.exe`.
- `scripts/build_windows_from_wsl.sh`: the same mirror-and-build flow, with the stale-file cleanup.
- Presets are in `CMakePresets.json`: `windows-gcc-debug`, `windows-gcc-release`,
  `linux-server-release`, `linux-server-sanitize`, `linux-server-fuzz`.

Rules:
- Run `ai-test` after every code change and quote its result. Report failures with their output.
- Add or update a test in `tests/` for every new non-trivial logic.
- The server is authoritative. Never trust client input. Validate packet sizes and values.
- Never commit, push, reset or delete files unless the user asks.

## Blender (viewmodels, weapons, props)

The user's Blender is **5.3.0** at `C:\Program Files\Blender Foundation\Blender 5.3\blender.exe`.

- **Preferred: headless.** Use `tools/dev/weapon_pipeline.sh <id>`, which runs
  `tools/blender/build_defaults.py -- weapon <id>` under the pipeline's Blender
  (`C:\Users\siR\OpenStrikeBuild\blender\`). Headless is the route that completes weapon builds.
- **Live session (fragile).** `tools/blender/blender_bridge.py` sends code to Blender's MCP
  extension on `localhost:9876`. Start the server from Blender's MCP panel first. The sandbox:
  - blocks `bpy.ops.wm.read_factory_settings`; use `read_homefile(use_empty=True, use_factory_startup=True)`;
  - rejects `bpy.ops.object.join` with "poll() failed". Headless builds don't have this problem;
  - keeps modules cached between calls. Clear `build_*` and `openstrike_addon` from `sys.modules`
    before re-importing, or you run old code.
- Never export GLB through the MCP server (it times out). Export from headless or the add-on.
- Keep viewmodel materials to Principled BSDF. The exporter maps only that (and unlit).
- Pin the Blender version; re-test rigs after any Blender upgrade.

### glTF skinning limit (the arm and hand problem)

glTF stores **at most four bone influences per vertex**. Vertices at the elbows, wrists and fingers
that are weighted to more bones lose data on export. Cap every vertex at four and normalise before
export, then validate the GLB. This is the most likely cause of broken arms and hands.

Other export checks: apply or remove non-armature modifiers; keep the skinned mesh at the root
(its own transform is ignored by the spec).

## Weapons

Each weapon is a set of files that must agree:
- `assets_src/weapons/<id>.json`: spec (hold points, dimensions, reference).
- `assets/models/weapons/<id>.glb` and `<id>_dropped.glb`: third-person and dropped models.
- `assets/models/viewmodels/<id>.glb`: first-person arms, hands and weapon rig with clips named `<id>_<action>`.
- `assets/materials/<id>_*.png`: PBR layers (base colour, `_normal`, `_orm`).
- `engine/weapons/weapon_catalog.cpp`: stats and roster.

Pipeline: `tools/dev/weapon_pipeline.sh <id>` (builds, checks, exports, tests).

### Galil visual check (2026-12-11)

- Captured on Windows with `tools/briscard/briscard_ctl.py launch game --map de_small --windowed
  --width W --height H`, then `game "give galil"`, `game "viewmodel_play fire|reload|reload_empty"`,
  and `game "screenshot <path>"` (the new console command saves the next frame; relative paths
  resolve from the mirror root). Frames were checked at 1024x768 and 1920x1080.
- Result: the weapon renders, the ammo and weapon-select HUD are correct, fire and reload clips
  show the expected tilt and motion, and the 16:9 and 4:3 framings are both usable.
- Defect found and fixed: the arms and hands were below the bottom edge of the frame. Projected
  bone positions (view space, bottom_ndc_y: +1 top edge, -1 bottom edge; `viewmodel_origin` z
  -3.6, FOV 53.7, idle clip) were: upperarm_r -9.0, lowerarm_r -2.8, hand_r -1.3, upperarm_l -2.0,
  lowerarm_l -1.3, hand_l -0.65, weapon -1.1. The skin, weights and axis mapping were correct; the
  rig was simply too low.
- Fix: `viewmodel_origin` z in `assets/weapons/galil.osweapon` changed from -3.6 to 0.5. The other
  AR-class rifles sit at -0.5 to -0.9 (AUG, FAMAS, M4A1-S), so this is in line with them. After
  the change: hand_r -0.82, hand_l -0.38, weapon -0.65, muzzle -0.17. The forearms still leave the
  bottom edge, which is expected for first-person arms.
- Visual status (2026-12-11, after the fix): arms and both hands are visible in idle, fire and
  reload at 1920x1080 and 1024x768. The rifle is larger in frame and covers part of the HUD money
  readout at 16:9. Viewmodel FOV does not change this; the origin does.
- Still open: the rig's rest-pose arms are only checked on the Galil. The other rifles and the
  pistols need the same bone check before their origins are trusted.

### Viewmodel bone check, rifles and pistols (2026-12-11)

Method: the bone-position probe (temporary, not kept) projected each arm bone in the idle pose
with the client's FOV and `viewmodel_origin`, then reported `bottom_ndc_y` (+1 top, -1 bottom).
A hand is on screen when it is above -1; the target was about -0.85 so the hand is clearly in frame.

| Weapon | Origin z before | hand_r / hand_l before | Origin z after | hand_r / hand_l after |
|---|---|---|---|---|
| aug | -0.5 | -0.89 / -0.69 | unchanged | same |
| famas | -0.6 | -0.95 / -0.54 | unchanged | same |
| galil | -3.6 | -1.28 / -0.65 | 0.5 | -0.82 / -0.39 |
| m4a1s | -0.9 | -0.95 / -0.49 | unchanged | same |
| sg553 | -3.9 | -1.15 / -0.54 | -0.9 | -0.86 / -0.37 |
| cz75 | 1.5 | -0.98 / -1.12 | 2.8 | visually checked (both hands on the grip) |
| deagle | -0.2 | -0.95 / -1.06 | 1.5 | estimated in frame |
| dual_berettas | 0.2 | -0.88 / -1.07 | 1.6 | estimated in frame |
| fiveseven | 1.3 | -0.92 / -1.05 | 2.6 | estimated in frame |
| p2000 | 1.7 | -0.83 / -0.96 | 2.9 | estimated in frame |
| p250 | 0.5 | -0.84 / -0.96 | 1.9 | estimated in frame |
| r8 | -1.2 | -0.96 / -1.08 | 0.5 | estimated in frame |
| tec9 | -0.5 | -0.96 / -1.07 | 1.2 | estimated in frame |

- Pistol origins were raised, but not as far as the hands alone needed: the muzzle band in
  `EveryWeaponMuzzleSitsLowerRight` (muzzle y between -0.15 and -0.45) fails if a pistol is
  raised by the full +1.8. The final heights put each muzzle near -0.17 and still keep the
  hands in frame. The hand values for the pistols are estimated from the +1.8 measurements, and
  only cz75 was checked visually; the rest are not yet confirmed by a fresh probe.
- Not checked: sniper (`g3sg1`, `scar20`, `ssg08`), heavy (`negev`), SMG, shotgun and the
  knife/grenade viewmodels.
- Test: `ai-test windows-gcc-release` -> 557 passed, 0 failed (after the final origins).

### Viewmodel arms and grips (`tools/blender/fp_arms.py`, 2026-12-11)

- Arms are the MPFB human's own arms and hands, posed onto each weapon, then baked so the hold is
  the rest pose. Sleeves are rebuilt per team by `viewmodel_sleeves.py`.
- Hand frames are measured from the weapon mesh: trigger hand on the pistol grip, support hand
  wrapped over it (`fp_hold("pistol")`) or cupped under the fore-end (`"handguard"`), and a
  hammer grip for knives (`"away"`).
- Fingers close joint by joint until the skin meets the gun. Thumb and trigger finger are solved
  to targets within human joint limits.
- Stance (`STANCE` in `fp_arms.py`): each arm is a shoulder, an elbow and a wrist, not a pose copied
  from the hand. The shoulder sits at the rig's own shoulder x/z; only its depth is solved so the
  arm bends by the stance angle. The elbow is the two-bone solution, kept below the shoulder-wrist
  line, with the swivel (within 30 degrees) that gives the straightest wrist.
  | Stance | Used for | Elbow bend | Elbow points |
  |---|---|---|---|
  | `pistol` | both hands, pistols and the Zeus | 20 deg (arms nearly straight, isosceles) | down, a little outward |
  | `trigger` | right hand, rifles, SMGs, snipers, shotguns, LMGs | 75 deg, elbow low (not a chicken wing) | down and out |
  | `support` | left hand under the fore-end | 60 deg, shoulder dipped 0.15 m | straight down |
  | `knife` | right hand, fist | 70 deg | down and out |
  Sources for the real stances (no exact angles are published; the numbers are tuned by eye):
  americanrifleman.org "choosing a handgun shooting stance", shootingillustrated.com "top five
  shooting stances", primaryarms.com "C-clamp grip" and "basic pistol shooting stances",
  gunmagwarehouse.com "tactical chicken wing". The knife stance is our own judgement.
- Distance: the pistol and Zeus rigs hold the gun 0.40 m (Zeus 0.38 m) from the eye, arm's length.
  The knife is tilted 40 degrees, blade up (`VIEW_TILT` in `build_defaults.py`). Because the
  pistols moved out, their `viewmodel_origin` z in `assets/weapons/<id>.osweapon` is 0.6 lower
  than before (CZ75 2.2, Deagle 0.9, Dual Berettas 1.0, Five-SeveN 2.0, P2000 2.3, P250 1.3, R8 -0.1,
  Tec-9 0.6) so the muzzles stay inside the band that `Viewmodel.EveryWeaponMuzzleSitsLowerRight` enforces.
- Each build prints, per posed hand, the skin inside the gun (`_depth`, confirmed with three
  rays so a thin gap is not read as inside), the wrist bend (25 to 61 degrees on the 36 weapons) and
  `elbow N cm under the shoulder-wrist line`. It stops if the elbow is not below that line (the arm
  would bend backwards), unless the hold file sets a `shoulder` offset.
- Per-weapon adjustments: `assets_src/viewmodel_holds/<id>.json` (`grip`, `shoulder`, written by
  Wrench; `fingers`, `palm` by hand). Not tested since the rewrite.
- Check a build from all sides with the sleeves both hidden and shown. Hidden sleeves once hid
  110-degree wrists.
- Checked in game (2026-12-11, de_small, 1600x900, right-handed, game restarted so it loaded the new
  files): USP-S and CZ75 show both forearms rising on each side of the gun with both hands on the
  grip; Galil, AWP and LMG show the right hand on the grip and the support forearm entering from the
  bottom-left with no elbow in frame; the M9 shows a closed fist, blade up. A Blender camera that
  copies the game's FOV and offsets (viewmodel FOV 68, offsets 2.0/2.0/-2.0 and 2.5/0/-1.5) shows
  no elbow in frame on any of the 36 weapons.
- Handedness: the game defaults to the right hand (`cl_prefer_lefthanded 0`, `cl_righthand 1`). A
  saved user config can override it: the dev machine's had `cl_prefer_lefthanded "1"` (left-handed
  mirror) until 2026-12-11, when it was reset. Settings > Left-Handed Viewmodel toggles it.
- Known: skin inside the gun is still worst on the LMG right hand (22 mm, 187 vertices), then
  the generic `rifle` support hand (13 mm), Galil right hand (6 mm), Five-SeveN (12 mm), Dual Berettas and Glock-17 (8 to 10 mm); the
  CZ75 and USP-S trigger finger can pass under the guard from some angles; the knife wrist bends
  about 50 degrees; the AUG right hand is hidden under the gun; many rifle and knife hands sit near
  the bottom edge. Clips were spot-checked in game on 2026-12-11 (4 frames each, right-handed, 1600x900):
USP-S reload and inspect, Galil reload and inspect, M9 inspect and draw. The arms follow the gun, the
hands stay on it and no elbow flips; the Galil reload shows the support hand very close to the
camera for a moment. The other 33 weapons' clips are not checked.
- The hand positions in the origin tables below were measured on the old arms and need a new probe.

### Origin status, all weapons (2026-12-11)

Probe: arm bones projected in the idle pose, right and left hand `bottom_ndc_y` (+1 top,
-1 bottom). Target after the change is about -0.85 for the right hand. Muzzle band enforced by
`Viewmodel.EveryWeaponMuzzleSitsLowerRight` (-0.15 to -0.45).

- Changed and re-probed (file origins in `assets/weapons/<id>.osweapon`): G3SG1 -2.2 to 1.3,
  SCAR-20 -2.0 to 1.0, SSG 08 -3.0 to 0.4, Negev -3.7 to -0.1, MAG-7 -1.5 to 0.2, XM1014 -3.6
  to -0.2, PP-Bizon -1.5 to -0.8, MP5-SD -2.0 to -0.9, UMP-45 -2.4 to -1.8. Right hand -0.85
  to -0.86 after the change; Negev muzzle was limited by the test and needed -0.1 (hand -0.89 at
  its last check). Spot-checked: G3SG1 idle shows the right hand and sleeve.
- In frame already, no change: AUG, FAMAS, M4A1-S, MAC-10, MP7, P90, Sawed-Off, SMG (hand_r
  -0.96, close to the edge), plus the Galil and the pistols (earlier steps).
- Catalog-only overrides (`engine/weapons/weapon_catalog.cpp`, `build()`), added 2026-12-11:
  LMG z -2.0 to 0.7, Zeus z -1.4 to 0.7, both knives z -1.4 to 1.1, shotgun z -2.0 to -0.6.
  `ai-test` -> 557 passed after the final values.
- Shotgun gap: its muzzle and right hand conflict. Raising it enough to bring the right hand to
  -0.85 puts the muzzle above the muzzle band (-0.15 limit), so the origin is -0.6 and the right
  grip hand sits at the bottom edge (about -1.0). Fixing this needs a grip or rig change, not a height.
- LMG and M9 Bayonet confirmed on screen (close-ups, 2026-12-11): the LMG's right hand is on the
  grip with its sleeve in view; the knife's hand is wrapped around the blade grip. The knife's left
  hand is out of view by design ("away" pose).
- Shotgun edge case, documented as a known limit: the right grip hand sits at about -1.0, at the
  bottom edge. The muzzle band (-0.15) and the hand conflict for this rig at any height.
  Fixing it needs a grip or rig change (a shorter stock pose or a moved right-hand grip point in
  `fp_hold`), not a height change. Left as a known limit.
- Not probed: grenades (no viewmodel files found for them).

### AK-47 status (2026-12-11)

- The AK-47 is removed: art, source, traces, references, and its builder scripts. The
  Terrorist rifle is the Galil (`assets/weapons/galil.osweapon`). A from-scratch AK-47 is future work.

## Characters (Phase 5, team models)

- Remote players load `assets/models/characters/attacker.glb` (slot 0, Terrorists) and
  `defender.glb` (slot 1, Counter-Terrorists) in `game/client/main.cpp`. A missing file falls back
  to `default.glb` (the grey mannequin), then to the blockout.
- Both come from `tools/blender/build_defaults.py -- character attacker|defender` (no argument
  builds all of them). They share the mannequin rig from `mannequin_rig()`: 60 joints, 41 clips
  (including idle, walk, run, crouch, jump, fall, land, death, fire, reload), `weapon_socket` on
  `hand_r`, 14,036 triangles each.
- Look: torso and arms use the viewmodel sleeve material of the same team (`viewmodel_sleeve_ct/t`),
  so first and third person match. The gear (helmet, plate carrier, belt, boots) is a textured
  material per team (`<id>_gear` albedo, normal and ORM in `assets/materials/`). Head is a plain skin
  colour, joints plain dark grey.
- Checked (2026-12-11): `TeamCharactersLoadWithClipsAndLayers` (tests/maps/map_pipeline_tests.cpp)
  loads both GLBs with every clip, the socket and the gear layers. In a local de_small deathmatch
  (`bot_quota 4`, `map de_small`, one T and one CT bot) the bots render as figures and move and
  fire. The frames were too small to confirm the team colours or a clip by eye; no close-up yet.
- Team mapping: remote players use `attacker.glb` when their team is 1 (T) and `defender.glb`
  otherwise (`game/client/main.cpp`, `character_slot`). Bots in a free-for-all deathmatch are team 0,
  so they all draw as CT. T shows only in team deathmatch (`start_mode tdm`), so the QA below was
  run there.
- Close-up QA (2026-12-11, de_small, `start_mode tdm`, `sv_cheats 1`, `r_drawhitboxes 1`,
  bots frozen where needed). Frames live in the Windows mirror `shots/qa_*.png`:
  - T idle and walk: `qa_tdm_t5.png` shows three T bots at rest and one mid-stride. Olive
    sleeves, dark gear and the skin tone read as the T kit. No clipping at the shoulder or hip.
  - T jump: `qa_move_2.png`, the right-hand bot is airborne, legs bent, pistol raised. Landing
    was not captured.
  - T fire: `qa_move_1.png`, a rifle is raised with a tracer leaving it.
  - T death: `qa_move_2.png`, a ragdoll (`bot_kill`) lies on the floor with the team sleeves.
  - CT (distance): `qa_move_2.png` and `qa_tdm_t5.png`, dark blue figures with navy gear. Both
    teams render in the same frame.
  - Reload and landing were not captured: bots cannot be forced into them.
  - Seams: the rigid parts show a dark ring at the waist (the belt and joint pieces) and at the
    knees. The torso and legs read as separate pieces when bent. These are the known limits.
- Collision vs mesh (measured, not visual only):
  - Standing hull from `movement.h`: half-width 16, height 72 units (crouched 54), feet at the origin.
  - Mesh (`attacker.glb`, metres, scale 39.37): height 1.848 m = 72.7 units, feet at -0.005 m,
    width (Y) 0.51 m = 20.1 units, depth (X) 0.34 m = 13.5 units, centre offset about +0.5 unit.
  - Hitbox overlay (`r_drawhitboxes 1`) matches the standing figure in the frames: the top of
    the box sits on the head and the feet on the floor. The mesh is 0.7 unit taller than the hull
    (negligible), and narrower than the 32-unit hull.
  - Crouched: the hull is 54 units but the crouch clip was not measured. Not checked.
- No model changes were needed from this pass. No code changed, so ai-test was not re-run.
- Not done: the two teams share one silhouette (same geometry, different materials); no distinct
  mask or face; the body is rigid parts joined at the joints (no skinned soft tissue); reload and
  landing frames; crouched hull versus crouch clip.

## Reference material

- `assets_src/references/`: git-ignored photos and drawings used to trace weapons. Keep the
  licence file next to each image. Only CC0, CC-BY and public-domain sources are allowed, and
  the credit goes in `NOTICE`.
- `assets/textures/library/`: git-ignored CC0 texture sets from Poly Haven and AmbientCG, fetched
  by `tools/dev/fetch_textures.py` (`--res 1k|2k|4k`, `--source`, `--limit`). Partly downloaded:
  about 625 Poly Haven sets, and AmbientCG only 2 sets (its paging stops early). Re-run to resume.

## Wrench layout (Phase 1, Hammer-style)

Wrench is a fixed-layout editor, not a docking one. `editor/wrench/layout.cpp` computes every
pane rectangle from the window size (menu, toolbar, tools, four viewports Top/Front/Side/3D,
properties, textures, status). Each pane is placed with `SetNextWindowPos/Size` and uses
`NoMove | NoResize | NoCollapse | NoDocking`. Saved `wrench_layout.ini` files from the old docking
layout are ignored. Floating dialogs (Movement Lab, Model Inspector, Weapon Maker) stay floating.
Layout maths is tested in `tests/editor/layout_tests.cpp`.

## Maps and the compiled format (.omap, Phases 2-4)

- `.wmap` (JSON, `format: openstrike-wmap`) is the editable source. Wrench saves it.
- `.omap` (binary, `OSOMAP01`) is the only runtime format. The client and the dedicated server
  load it with `maps::load_compiled_map`. Shipped maps are `assets/maps/<name>.omap`, built from
  their `.wmap` sources.
- Layout: a 32-byte header `{ "OSOMAP01", u32 version=3, u32 sections=9, u64 file size,
  u64 FNV-1a checksum of everything after the header }`, a table of `{ u32 type, u32 flags,
  u64 offset, u64 size }`, then the section bodies. Little-endian; floats must be finite.
- Sections: 1 META (name, author), 2 MATERIALS (name table), 3 BRUSHES (box, slope, planes, face
  UVs; material indices), 4 GEOMETRY (render chunks built at compile time; each vertex carries its
  lightmap UV), 5 ENTITIES (spawns, bot spawns, bombsite and buy zones, timer zones, lights, props),
  6 BVH, 7 PVS (cell visibility), 8 LIGHTMAPS (baked RGB8 atlas; empty = no lightmap), 9 NAVMESH
  (bot graph; empty = none baked). Version 1 and 2 files are refused: recompile.
- Code: `game/maps/omap.{h,cpp}` (codec: encode, decode, load). Compile: `editor/wrench/compiler.cpp`
  (`compile_document` validates, calls `maps::bake_map`, encodes; `write_compiled_document` writes
  atomically). `game/maps/map_bake.{h,cpp}` runs all three bakes into `BakedData`.
- Shared occluders: `add_visual_occluders` (wmap_loader.h) is every brush except clip, nodraw and
  playerclip. Lighting, PVS and the sight tests all use it.

### Masilia

- Open `assets_src/maps/Masilia.blend` in Blender 5.3. The three PNGs beside it are Workbench
  previews. Launch the compiled level with `map masilia`. Five starts per team share two
  buy zones. A is in Le Panier and B is beside the fort. The port and basilica are scenery.
- Edit footprints in `masilia()` in `tools/dev/make_small_maps.py`. Regenerate only this map with
  `python3 -c 'from tools.dev.make_small_maps import *; print(json.dumps(masilia(), indent=2))' > assets/maps/masilia.wmap`.
  Sync the source to the Windows mirror. From its root run
  `blender.exe -b --factory-startup --python-exit-code 1 --python tools/blender/build_masilia.py`
  with the pipeline Blender. This regenerates `assets/models/map/masilia.glb` and writes the
  blend and previews one directory above the mirror. Preserve manual edits before regenerating.
  Run `wrench.exe --compile assets/maps/masilia.wmap assets/maps/masilia.omap` and copy the
  GLB, compiled map and previews with the blend back to their source paths.
- Decisions. The map uses a single decorative prop and matching nodraw collision brushes.
  Wrench supplies streets, stair treads and tunnel structure. The preview copies stay in Blender.
  Street height is 144 and the tunnel floor is at 24, above the engine ground plane. Access is via two stairwells with fixed open doors. Five lamps light the passage.
  `Movement.MasiliaTunnelWalksBothWaysWithoutJumping` exercises both directions.
  Buildings have closed interiors. The dressing has no separate collision or baked occlusion.
  Test `Navmesh.MasiliaBothTeamsCanReachBothSites` checks buy zones and paths from each start.

Headless Wrench compilation bakes once, reports render chunk and triangle counts, and writes the compiled bytes atomically.
Map and prefab asset validation checks each distinct static prop model path once per file.

### Client GPU workload

- Defaults and video reset use `fps_max 400`, `fps_max_ui 60`, `r_anti_aliasing 1` (2x MSAA)
  and `r_shadow_quality 2` (2048). A zero menu cap falls back to 60. Menus respect a lower
  gameplay limit. The background window limit is 30. The main lobby renders its blurred
  background at most at two-thirds linear resolution without MSAA, parallax or ambient
  occlusion. UI stays at native resolution. Gameplay restores the selected quality.
- Decisions. Wrench compiles static glTF props into one chunk per mesh node. Recompile large
  scenes to pick up finer culling. The renderer keeps bounds and GPU buffers after upload.
  The static directional shadow map is reused until geometry, sun direction, shadow resolution,
  material sampling or hero layers change. Camera motion does not invalidate it. If dynamic
  casters are added, they need a separate pass or explicit invalidation. Shadow filtering uses
  nine hardware comparison taps above low quality and one on low.
- Benchmark runs skip the normal shutdown config write so pinned benchmark overrides stay
  temporary. Keep using isolated `--config-dir` paths for repeatable comparisons.

### Visibility (Phase 4, PVS)

- Grid: the map's bounds cut into cubes of 256 units (grown until at most 4096 cells). Cell pairs
  are visible when any open sample point of one has an unblocked segment to any open sample of the
  other, or when the cells touch. Samples are 9 x 9 x 2 per cell (5 x 5 x 2 above 150 cells), and
  samples inside a solid are dropped. A cell with no open sample sees and is seen by everything.
- Choice: sampled, not portal-based. Portals are exact but large and fragile on open maps. The known
  gap is a view through a gap narrower than a sample spacing (about 28 units at 9 samples). The
  test below and the one-cell margin below cover the shipped maps.
- Runtime: `pvs_chunk_visibility` keeps a render chunk when any cell it touches, plus a one-cell
  margin, is visible from the camera's cell. A camera outside the grid sees everything. The client
  updates `Renderer::set_world_visibility` on map load and camera cell changes. Frustum
  tests still run every frame. Shadow rebuilds include all chunks. Wrench omits PVS filtering.
- Shipped maps: `default` culls about 21% of cell pairs, `de_small` 14%; `render_bench` and
  `aim_trainer` are open arenas and cull nothing.
- Tests: `tests/maps/visibility_navmesh_tests.cpp`. Presence on every shipped map, no false
  negatives (800 random camera/vertex segments per map), and a synthetic culling case.

### Navigation (Phase 4, NAVMESH)

- The bot graph (`bots::NavGraph`, 96-unit grid) is baked at compile time with
  `make_movement_rules()`, the same rules the client uses, and stored in NAVMESH as positions and
  links. The client's `BotManager` loads it with `use_baked_navigation`; if the map has none, it
  falls back to the runtime build. Links are validated on load (`NavGraph::assign`).
- Layering: `os_mapdoc` links `os_game_bots` so the compiler can build the graph.
- Tests: each shipped map's baked graph paths from its first Terrorist spawn to its first
  Counter-Terrorist spawn.

### Lighting (Phase 3)

- Lights (`MapLight`, both `.wmap` and `.omap`): colour, intensity, radius, `spot` (cone around
  `direction`, `cone` = outer half-angle in degrees), `dynamic`. Wrench's inspector edits all of
  these; the `.wmap` keys are `color`, `intensity`, `radius`, `spot`, `yaw`, `pitch`, `cone`, `dynamic`.
- Baking (`game/maps/lightmap_bake.{h,cpp}`, run by `compile_document`, also by the Wrench 3D
  preview): every face (`GeometryMesh::patches`) becomes a rectangle of texels at 16 units per
  texel, shelf-packed into a 1024-wide atlas. Each non-dynamic light is baked with Lambert, distance
  falloff, the spot cone and shadows from brushes (`CollisionWorld::segment_blocked`). Sun and
  sky are not baked; the shader adds them. Stored value v means `v / 255 * 4` (`kLightmapRange`).
- Runtime (`engine/shaders/d3d11_mesh.hlsl`): lightmapped surfaces (vertex lightmap UV >= 0) sample
  the atlas and evaluate only `dynamic` lights per pixel. Props, players and effects (UV < 0)
  evaluate every light per pixel. Up to 32 lights (`set_world_lights`) and one atlas
  (`set_world_lightmap`) per map.
- Not done: no shadows from dynamic lights, no shadows from slopes in the bake, no shadow-casting
  props, no specular from baked lights, and the vertex colour no longer carries fake light.
- Tests: `tests/maps/lightmap_tests.cpp` (shadowed texel stays dark, dynamic lights are not baked,
  spot cone, empty map), `omap_tests.cpp` (light and atlas round trips, shipped maps with baked light
  store an atlas), `collision/static_bvh_tests.cpp` (`segment_blocked`).
- Compile from Wrench: the Compile Map menu item, the toolbar Compile button (save, validate, compile) and
  Playtest all write `<map>.omap` beside the source. Headless: `wrench.exe --compile in.wmap out.omap`
  (exit 2 if validation fails).
- Collision uses the compiled BVH: section 6 holds three `AabbBvh` trees (boxes, slopes, convex
  brushes) built from the brushes at compile time. The client and the server call
  `build_compiled_collision`, which adopts the stored trees (rejected if they do not match the brushes).
  The brush lists stay in `CollisionWorld` for editor and validation. Slope queries are open in z.
  `CollisionWorld::set_bvh_enabled(false)` falls back to brute force for tests.
- Decisions: PVS and navmesh are reserved (sections 7 and 9) for Phase 4.
- Tests: `tests/maps/omap_tests.cpp` (round trip, bad magic/version/checksum, truncation, corrupted
  bodies re-signed so the parsers run, reserved sections, and that each shipped `.omap` matches a
  fresh encode of its source; a stale map fails that test and must be recompiled).

## Traps

- The Windows mirror is not the source. Edit in WSL, then sync. Stale files in the mirror
  can hide a deletion; `scripts/build_windows_from_wsl.sh` removes them.
- `deploy/vps.env` holds the VPS details. It is git-ignored and has never been committed. Never add it.
- Never produce or ship `.bsp`. The BSP format, its compiler and its tests were removed on
  2026-12-11. Maps ship as `.omap` only; `.wmap` is source.
- Edit a `.wmap` and the shipped `.omap` goes stale: recompile it (the omap test will fail).
- Adding or removing a texture in `assets/materials/` renumbers the extra material layers (they
  are sorted by name), so every shipped `.omap` that uses a later layer goes stale. Recompile all
  five shipped maps with `wrench.exe --compile assets/maps/<m>.wmap assets/maps/<m>.omap`. Compile
  from a mirror that has no leftover files: the sync does not delete them, and a stale
  `ak47*` set in the mirror shifted the indices (2026-12-11). Remove mirror leftovers first.
- Console changes made by `--exec` persist to the user config. Restore test cvars afterwards.

## Conventions

- Naming: snake_case functions, PascalCase types, `k` constants, trailing `_` members,
  namespace `ose`.
- Keep the smallest change that works. Reuse existing helpers before adding new ones.
- Record architecture or protocol decisions in this file, in a short "Decisions" note.

## Open work

- AK-47: rebuild from scratch later (the Galil fills the Terrorist rifle slot until then).
- Arms and hands: the four-influence cap is verified on all 36 viewmodel GLBs (every vertex has
  four weight slots, weights sum to 1, no joint index out of range). Still open: visual QA of
  grips, equip, bolt and magazine motion and 4:3 and 16:9 framing on all weapons with the new arms.
- Phase 2 follow-ups: a loader path that uses the stored geometry chunks in the server.
- Phase 3 follow-ups: shadows for dynamic lights and slopes in the bake; lightmap for props;
  baked specular; the bake runs on every Wrench preview upload (slow on big maps).
- Phase 4 follow-ups: a portal PVS for large maps; PVS-based culling for entities and bots on the
  server; the navmesh uses default movement rules, so a cvar that changes the hull or step height
  would need a re-bake; the sampled PVS can still miss a view through a gap narrower than a sample.
- Remaining weapons: visual QA and the reference pass per weapon.
- Phase 5 characters: distinct team silhouettes and kit (helmet, mask, boots); a skinned
  torso so joints bend without seams; close-up QA of idle, walk, jump, land, fire, reload and
  death on the remote figure; a collision-box comparison for the same pose.
- Phase 5 match acceptance (not started): MR12 with bomb objectives and side switch, spectating,
  reconnects, bots on the baked navmesh in a live match, and a short networked soak.

## Modernization Stage A (2026-12-11)

Audit baseline: `8b9e88f0539cb3cbffffa71f2926a823149804b2`. The pre-existing
`tools/blender/build_defaults.py` working-tree edit is excluded from modernization commits.
This is an initial source/dependency and CI audit, not a completed production acceptance audit.
Repository layout, build targets, public module interfaces, relevant implementation paths,
existing tests, README and contributor/security guidance were inspected. Full line-by-line
review, all-weapon visual acceptance and realistic networked performance baselines remain open.
Keep the modernization record here to avoid duplicating the system documentation above.

### Architecture and system classification

Arrows indicate build/runtime dependencies; tools are Windows-only except the headless tools
selected by `tools/CMakeLists.txt`. `os_mapdoc` currently combines runtime loading, animation,
geometry and offline baking; separating these is a candidate, not an approved rewrite.

```mermaid
flowchart TD
  Blender[Blender original source assets] --> Assets[GLB / textures / weapon specs]
  Assets --> MapDoc[os_mapdoc: loaders / animation / geometry / bakes]
  Wrench[Wrench: fixed panes / document / inspector / compiler] --> MapDoc
  Wrench --> Omap[version 3 .omap: geometry / BVH / PVS / lightmap / nav]
  Omap --> MapDoc
  Client[Windows client: main loop / UI / effects / audio] --> MapDoc
  Client --> Renderer[D3D11 renderer: shadow / world / characters / viewmodel / post / UI]
  Renderer --> Platform[SDL3 platform / input]
  Client --> Net[os_net: protocol / prediction / interpolation / lag compensation]
  Client --> Listen[ListenServer: background thread / game mutex]
  Listen --> Server[os_server: GameServer / match / snapshots / security]
  Dedicated[Windows / Linux dedicated loop] --> Server
  Dedicated --> MapDoc
  Server --> Net
  Server --> Rules[MR12 / bomb / economy]
  Server --> Weapons[os_weapons: combat / grenades / catalog]
  MapDoc --> Bots[os_game_bots: movement-based navigation]
  Bots --> Weapons
  Weapons --> Sim[os_sim: movement / collision / BVH]
  Net --> Sim
  Sim --> Core[os_core: math / clock / logging / console]
  Tests[GoogleTest / labs / protocol fuzzer] --> Server
  Tests --> MapDoc
```

No subsystem is classified production-ready on source inspection alone.

| System | Classification | Existing evidence and next verification |
|---|---|---|
| Core / memory | Partially implemented | Value types, fixed statistics buffers and reserved server scratch storage exist; no general job scheduler, arena or allocation census found. Measure before adding them. |
| Mathematics / collision / movement | Implemented, optimization requires measurement | Scalar Vec3, AABB BVH, custom swept movement, validation and regression suites. Preserve movement ordering and rules. |
| D3D11 rendering | Implemented, optimization requires measurement | 2,935-line renderer, texture arrays, BC5/BC7 support, dynamic buffers, shadow pass, CPU submission timing and nonblocking timestamp queries. Profile pass costs before splitting ownership. |
| Client orchestration | Implemented, optimization requires measurement | 4,562-line main loop owns integration and presentation. Size is a maintenance concern, not proof of a performance bottleneck. |
| Visibility | Partially implemented | Sampled PVS and frustum/chunk filtering; outside-grid fallback. Narrow-opening correctness is not proven by random shipped-map tests. Do not reuse this PVS as a server secrecy guarantee. |
| Lighting / materials | Partially implemented | Direct lightmap bake, runtime lights, PBR layers, HDR controls. Missing indirect bake/probes; sorted extra material indices can invalidate unrelated maps. |
| Animation / viewmodels | Partially implemented | Skeletal clips, directional blending, upper-body layer, aim/turn state, ragdolls, dedicated first-person controller. Remote actions inferred from ammo/weapon changes. Complete pose/clip QA remains open. |
| Effects / smoke | Partially implemented | CPU particle/effect mesh builders and server smoke sight blocking; no production density-field volume system verified. |
| Audio | Partially implemented | SDL3 stereo mixer, 32 pooled voices, positional pan/gain and per-voice low-pass. HRTF/portal propagation absent from inspected interface. |
| Networking / server | Implemented, optimization requires measurement | Prediction, reconciliation, interpolation, lag compensation, per-recipient filtering, reusable snapshot buffers and adversarial tests. Live ten-player soak still required. |
| Impairment testing | Partially implemented | Seeded latency, jitter, loss; jitter can reorder. Explicit duplication and interruption scenarios need expansion. |
| Input / presentation | Partially implemented | Flip-discard swapchain, queue-depth and GPU-priority controls already exist. These are not NVIDIA Reflex; no end-to-end latency baseline. |
| Assets / compiler | Partially implemented | glTF validation, headless Blender pipeline, versioned checksummed .omap and sequential light/PVS/nav bake. No general stable asset GUID/dependency cache verified. |
| Wrench | Partially implemented | Fixed layout, brush/document editing, inspectors, weapon/model tools, compile/playtest, Blender interop. Preview rebakes are a candidate cost, not yet timed. |
| Demo recording | Missing | Packet replay protection and prediction replay exist; neither is a match recording/playback format. |
| D3D12 / Vulkan | Missing, deferred | No measured reason to replace D3D11; Linux client is outside current scope. |
| General ECS rewrite / open-world streaming / sub-tick | Unnecessary for current scope | Explicitly excluded by modernization requirements. |

### Verified CI findings and stabilization

[Baseline CI run 48839514932](https://github.com/sshbgp/Open-Strike/actions/runs/48839514932):
Linux release, ASan/UBSan, protocol fuzz smoke and cppcheck passed. Windows failed compilation:
`set_world_lightmap(uint32_t width, uint32_t height, ...)` shadowed renderer members under
`-Werror=shadow`. Formatting failed in 24 files. These are code/style failures, not runner outages.
Repair: rename the parameters to `atlas_width` / `atlas_height`; apply the workflow's exact
clang-format 19.1.7 to the flagged files. No gameplay logic or test expectations changed.

Baseline Windows release fallback: 558 tests passed, 0 failed (37.696 s test execution).
`ai-test windows-gcc-release` was attempted: first the sandbox denied writes to the Windows mirror;
with mirror access it twice exited 1 with `tar: .: file changed as we read it` before building.
The already-synced mirror was built and tested directly with Windows CMake/MSYS2. This is a
wrapper failure, not a passing `ai-test` invocation. Avoid concurrent source/mirror mutations.

The baseline tests printed synthetic server timings (512 measured ticks): idle simulation 4.5 us,
snapshots 6.1 us, total p99 22.7 us; occluded scene 4.8 / 38.9 / 64.5 us; active 5v5 fixture
14.0 / 5.1 / 223.9 us. These are diagnostic microbenchmarks, not networked map acceptance or
proof of meeting the 7.8125 ms budget in production. Hardware/driver metadata was not captured
for that test run, so do not use these numbers as a controlled optimization baseline.

### Measurement gaps and prioritized dependencies

1. Repair and verify CI, preserving the existing user edit. Build Windows with warnings as errors.
2. Correct benchmark timing retention: `BenchmarkRun` uses a 600-sample rolling `FrameStats`,
   while its default capture records 1,200 post-warmup frames and draw totals cover all frames.
   Add a regression exceeding 600 frames before collecting trusted baselines.
3. Audit GPU sample freshness: `last_gpu_ms` / pass timings can persist when queries are not ready.
   Require a sample generation or explicit delivery contract before calling these distributions
   independent GPU-frame measurements. Do not block on GPU queries to fix reporting.
4. Capture versioned benchmark reports with commit, CPU, OS, driver, compiler, config, resolution,
   workload, warmup and repeated-run variability. Existing fixed `render_bench` is a renderer
   microbenchmark; add a separate ten-player combat/network workload. Use isolated `--config-dir`
   so benchmark cvars do not overwrite the user's saved settings.
5. Measure tick execution separately from scheduler lateness (`TickHistogram` currently measures
   accumulator delay). Add simulation, collision, visibility and snapshot stage timing, overruns,
   allocations, byte counts and percentiles. Add compiler-stage wall times before parallel baking.
6. Only after 4-5, select an observed hot path: animation scratch reuse, PVS reuse, draw submission,
   shadow caster filtering or bake caching. Each needs a behavior regression and matched A/B run.
7. Stable material identifiers precede asset caching; narrow-aperture correctness precedes stronger
   visibility culling; authoritative action events precede reliable remote animation/replay.
8. Job system, SIMD dispatch, renderer decomposition and D3D12 remain dependent on measured need.

Existing dependencies are pinned in CMake: SDL3 3.4.22, ImGui 1.93.1 docking, GLM 1.0.1,
nlohmann/json 3.11.3, cgltf 1.14, GoogleTest 1.14 and stb commit
`6b5799bae8a1fe3792691ef4b72ae26434c3e799`. No new dependencies added. A complete license,
maintenance and candidate-library audit remains pending; do not infer approval to integrate the
roadmap's libraries from this inventory.

Profiler decision: retain existing D3D11 timestamps for the first pass. Microsoft documents
[PIX D3D11 capture through D3D11On12](https://learn.microsoft.com/en-us/windows/pix/gpu-captures/capture-d3d11-apps);
that translated capture is not a native D3D11 performance baseline. No PIX/Tracy/Reflex integration
or overhead benefit is claimed. Adoption requires a separate measured decision. Rollback of the
CI repair is a scoped revert; it has no asset, protocol or save-format migration.

### Stage A benchmark capture correction

`BenchmarkRun` now uses complete-capture `BenchmarkStats`; the live overlay keeps its bounded
600-frame ring. The client reserves nine double arrays before capture (86,400 sample bytes for
1,200 frames); eager reserve is capped at 100,000 samples per array, with growth for longer runs.
Report-only percentile selection copies the samples, so it does not sort in the measured loop.
The existing floor(p*(n-1)) percentile and inverse-p99 "1% low" definitions remain unchanged;
this is not the average FPS of the slowest 1% of frames. Nonfinite/negative timing samples are
excluded. No runtime/gameplay optimization or FPS gain is claimed.

Schema 1 gains `timing_window: "full_run"`; old reports remain readable but lack this marker.
`python3 tools/dev/render_bench_compare.py before.json after.json --fail-on-warning` rejects
mismatched timing windows, maps, warmup/capture lengths and existing workload settings. Frame
count is workload metadata, not a higher-is-better performance metric. Regenerate old baselines.
Two C++ regressions cover retention beyond 600 frames, warmup, all timing streams and invalid
samples. Three Python CLI tests cover equal captures and strict workload rejection; run with
`python3 -m unittest discover -s tests/tools -v` (also in CI's format job).

CI repair verification: Windows release with `OS_WARNINGS_AS_ERRORS=ON`, 558 tests passed,
0 failed (36.922 s). Repository-wide clang-format 19.1.7 check passed. Complete-capture verification
and fresh CI results are recorded below when available. GPU query freshness, full percentile
coverage, allocation/latency instrumentation and realistic baselines remain separate open work.

Stage A capture verification: `ai-test windows-gcc-release` completed successfully with 560 tests,
0 failed (37.407 s); three Python CLI tests and full formatting checks passed. Another invocation
hit the same tar warning, so the wrapper remains intermittently unreliable. No failing test was
disabled. The new benchmark logic is compiled and unit-tested; the live renderer smoke capture
also completed. This does not constitute visual verification of the weapons or a live-match soak.

Three short renderer captures on the development machine: Ryzen 7 9800X3D, RTX 5070, Windows 11
Pro 10.0.26300, NVIDIA driver 32.0.16.2147, approximately 32 GiB RAM, MSYS2 GCC 16.2.0, release
with warnings as errors. Command (from Windows mirror root):

```text
build/windows-gcc-release/game/client/openstrike.exe --benchmark --windowed --width 1920 --height 1080 --frames 1320 --benchmark-warmup 120 --config-dir bench_stage_a/config --benchmark-out bench_stage_a/run1.json
```

Repeat with run2/run3 output paths. Fixed `render_bench.omap`, 4x MSAA, 4096 shadow setting,
native render scale, benchmark-pinned settings, no extra `--exec` overrides. Raw JSON reports
remain in the mirror's `bench_stage_a/`; no user config was changed.

| Capture | Frames after warmup | Frame average ms | Frame p99 ms | CPU average ms | CPU p99 ms |
|---|---:|---:|---:|---:|---:|
| 1 | 1200 | 0.626 | 0.964 | 0.117 | 0.169 |
| 2 | 1200 | 0.599 | 0.879 | 0.110 | 0.168 |
| 3 | 1200 | 0.614 | 0.964 | 0.110 | 0.188 |

These subsecond measured windows are smoke checks of report generation, not a statistically
stable acceptance baseline. They exclude a realistic ten-player network match, and GPU timing
is withheld from acceptance pending freshness validation. There is no matched before/after
optimization comparison and no claim that any competitive FPS objective has been achieved.
Next: longer controlled captures with complete metadata and percentiles, GPU sample delivery,
server execution timings and real networked combat. Full candidate technology research and the
remaining modernization stages are not complete.

Longer renderer baseline for implementation commit `c3570b6`: same machine/settings, now
`--frames 66000 --benchmark-warmup 6000`, output `bench_stage_a/long1.json` through `long3.json`.
Each run measured 60,000 frames after warmup. No local builds/tests ran during these captures.

| Capture | Frame average ms | Frame p99 ms | CPU average ms | CPU p99 ms |
|---|---:|---:|---:|---:|
| 1 | 0.632 | 1.038 | 0.115 | 0.170 |
| 2 | 0.691 | 1.394 | 0.120 | 0.255 |
| 3 | 0.625 | 0.961 | 0.116 | 0.166 |

This is a fixed renderer workload baseline, not a ten-player competitive workload. Average frame
cost varied by about 10.6% between the smallest and largest observations, and p99 varied more;
control background activity and collect repeated matched runs before accepting small gains.
No optimization speedup, GPU distribution accuracy or end-to-end latency claim follows.

Additional audit evidence: `GameServer.WarmTickActionsAndSnapshotViewsDoNotAllocate` already
intercepts allocations around warmed ticks, shot/throw/drop handling and snapshot views and
asserts zero allocations. Extend that existing probe rather than inventing a parallel one.
`tests/networking/shot_security_tests.cpp` contains the three server performance fixtures.
A whole-client/whole-server runtime allocation census is still missing.

External profiler candidates inspected, none installed or linked: [RenderDoc](https://github.com/baldurk/renderdoc)
is an MIT-licensed standalone graphics debugger with D3D11 support; it fills frame/resource
inspection needs beyond existing timestamp counters. [PresentMon](https://github.com/GameTechDev/PresentMon)
is an MIT-licensed Windows graphics performance capture/analysis tool and is a candidate for
presentation measurements. Exact capture overhead, memory cost, release pin, production usage
review and compatibility with this executable are unmeasured; these are investigation choices,
not adopted runtime dependencies or verified latency instrumentation.

Baseline reproducibility caveat from report comparison: long run 2 accounts for 494.8 MiB of
textures versus 485.9 MiB in run 1 and slightly different draw totals, despite matching report
workload metadata. The comparison correctly exits 1 on timing differences at 5%, but cannot
attribute them to an implementation regression (both runs use the same binary). Do not use this
set for an optimization acceptance decision. The cause of the allocation difference is unproven.
Source-level gap, input isolation, is fixed below. Still to do before a new baseline series: capture
actual render-target dimensions and UI state in the report.

### Stage A follow-up: GPU sample freshness and benchmark input (2026-12-11)

- `Renderer::gpu_sample_serial()` counts completed GPU timestamp samples; `last_gpu_ms()` and
  `last_gpu_passes()` keep their last value between samples. `BenchmarkRun::add` now takes the serial
  and records GPU total and per-pass timings only on frames where it changed (warm-up frames still
  advance it). Reports carry `gpu_sample_policy: "fresh_only"` and `gpu_fresh_frames` (measured
  frames that delivered a new sample); `render_bench_compare.py` treats the policy as workload
  metadata, so old reports no longer compare silently. At most one sample is kept per frame.
- The benchmark now clears input right after `platform.poll`, before console and Esc handling, so a
  keypress cannot open an overlay during a capture. The control channel (`briscard_ctl`) can still
  change state on purpose. Compiled and live-smoked only: no automated key-injection test exists.
- Live check, 1920x1080, `--frames 3120 --benchmark-warmup 120 --config-dir bench_stage_b/config`:
  3000 measured frames, 3000 fresh GPU samples (every frame delivered one), frame avg 0.624 ms,
  p99 0.948 ms, GPU avg 0.455 ms, p99 0.727 ms. One run on a fixed renderer scene; no optimization
  claim, and the earlier run-to-run spread caveat above still applies.
- Test: `Benchmark.RepeatedGpuSamplesAreNotCountedAsNewMeasurements`; `ai-test` -> 561 passed.

### Stage A follow-up: dedicated-server tick timing (2026-12-11)

- The server stats line (once a second) now reports, besides `tick late` (scheduler delay, as
  before): `tick cost` (wall time inside `game.tick`, p99 and max, against the 7.812 ms budget),
  `overruns` (ticks whose cost alone exceeded the budget) and `snapshot cost` (build plus send of one
  round). They use `TickHistogram` and are cleared each second. Whole-loop stage timings (receive,
  collision, visibility) and a ten-player networked workload are still missing.
- Finding: on Windows the idle server's `tick late` p99 was 12.5 to 13 ms (max 13 ms), more than a
  whole tick, because `std::this_thread::sleep_for(1 ms)` returned only every ~15 ms even after
  `timeBeginPeriod(1)`, so ticks ran in bursts. Run redirected without a console window it was
  worse (p99 17 to 113 ms). A probe in PowerShell on the dev machine measured `Sleep(1)` at 15.7 ms
  without `timeBeginPeriod(1)` and 1.8 ms with it, a 1 ms high-resolution waitable timer at 1.5 ms
  either way.
- Fix (`pause_one_millisecond` in `server/dedicated/main.cpp`): the loop pause is a
  `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` timer on Windows (falls back to `sleep_for`). The
  process also opts out of Windows 11 execution-speed and timer-resolution throttling; that opt-out
  made no measurable difference alone and is kept as a guard.
- Result, idle server in a normal console window, 8 s: `tick late` p99 1.47 to 1.58 ms, max 1.65 ms
  (before: 12.7 to 13.3 ms). Tick cost p99 0.001 to 0.002 ms with no clients, so this is a scheduling
  measurement, not a load measurement. Linux was not measured; it still uses `sleep_for`.
- Not covered by a unit test: the loop lives in `main.cpp`. `ai-test` -> 561 passed.

### Match loop status (2026-12-11, acceptance run)

Method: (a) listen server, `start_mode competitive de_small` with 7 bots plus the player, 12 HUD
captures over ~4 min; (b) Windows dedicated server (`--freeze-time 2 --round-time 8 --round-end-delay 1
--bomb-timer 5 +mp_maxrounds 4`) with one connected idle client, ~100 s soak and 14 HUD captures.
Evidence is HUD scoreboard crops and server stats lines; the game and server log no round events.

- Works (seen on the HUD): freeze time, round timer, round counter, score changes, round restart,
  C4 icon for the T player, side switch after the regulation half (scores swap sides at round 3 of a
  4-round match), CT win by time expiry in the bot match, round-over banner.
- Soak: server 100 s with a client, no crash, no disconnect, tick cost p99 0.002 ms, snapshot cost
  p99 0.03 ms, tick late p99 1.4 to 1.6 ms. One idle client only; not a ten-player load.
- Not working or not verified:
  - Bots have no bomb logic (`game/bots` has no plant, defuse or site code). T bots never planted in
    two timed rounds, so plant, defuse and explosion were not exercised in play (`Match.*` unit tests
    cover those rules). Bot navigation to the sites could not be judged from HUD captures.
  - The listen server ignores `mp_roundtime`, `mp_freezetime` and `mp_maxrounds` set in the client
    console (rounds stayed ~2 min, freeze ~10 s); only the dedicated server's flags and cfg apply.
  - Match end: a 4-round dedicated match was still running at round 6 (score 3-2), so match end,
    overtime and the winner screen were not reached or understood. Open question.
  - The dedicated server logs no round, plant or round-end reason; the end reason is only on the HUD.
  - Spectating and reconnect were not tested. The server's `rej` counter climbs about 3 per ack with
    an idle client (probably redundant command batches counted as duplicates; unconfirmed).
  - The client defaults to `de_switchyard`; connecting to a server on another map fails with "server
    has a different map" unless `--map` matches.
- Test cvars set during the run (`mp_*` and `sv_cheats`) were restored in the user config.

### Match loop update (2026-12-11, second pass)

- Correction: bots do have bomb logic, in `GameServer::drive_bot` (`bot_objective`: carrier walks to the
  bombsite and holds use, CT bots walk to the planted bomb), not in `game/bots`. Listen-mode bots are
  added with objective and combat on.
- Done: listen games now apply `mp_freezetime`, `mp_roundtime`, `mp_buytime`, `mp_maxrounds` from the
  client console (`match_config_from_cvars` in `host_competitive`; verified: 3 s freeze, 45 s rounds).
  The dedicated server logs `Round N: freeze time / live / halftime / match end`, `Round N over: <reason>
  (T a - CT b)` and `bomb planted`.
- Match end: not a bug. With 4 rounds and a 2-2 tie the rules start overtime (`overtime_enabled`), so
  play continues past round 4. Match end was not reached in a test.
- Bot objective fix: a bot with an objective used to stand still while it saw an enemy ("counter-
  strafe"), so on de_small (spawns see each other) the bomb carrier never left spawn. It now keeps
  walking to its goal while engaging and holds use on the site. Not confirmed: in two later short bot
  matches (45 s rounds) no bomb was planted yet (round 2 ended on time); cause not found. Defuse and
  explosion remain unobserved in play. Spectating and reconnect untested.
- Rifles, SMGs and AWP origins were raised 0.8 to 2.0 units (osweapon z; catalog for rifle, smg, awp) so the right hand is back in frame with the default offsets; AUG right hand is still under the gun. Viewmodel: pistols are now held 6 cm right of centre (was 9) and 0.28 m from the eye (was 0.40, closer like reference). The reference stock look is the Desktop preset (viewmodel_fov 60, offsets 1/1/-1, `viewmodel_presetpos 1`); it is now the code default; Classic (preset 3: 68, 2.5/0/-1.5) and Couch (2) stay selectable in Settings so the two arms read symmetric; the test needs the muzzle more than 0.10 NDC off centre. Right hand is the default; the dev config's offsets (2.0/2.0/-2.0, tuned while mirrored)
  were reset to the defaults 2.5/0/-1.5. Animations are authored right-handed and mirrored only for
  `cl_prefer_lefthanded 1`, so no animation change was needed.

### Weapon remodel plan: blocky boxes to real 3D (work split, 2026-12-11)

Goal: replace the box-built weapon meshes (`*_parts` in `tools/blender/build_defaults.py`, made of `rbox`
bevelled cubes) with sculpted-looking models: rounded barrels from cylinders, curved grips and stocks,
subdivision or bevel with weighted normals, no visible flat slabs. Keep every viewmodel's roles
(slide, magazine, bolt), sockets, hold points and clip names unchanged so rigs, hands and tests still work.

- Rules for both agents: one weapon per commit; build with `tools/dev/weapon_pipeline.sh <id>`; export
  only headless; Principled BSDF only; at most four skin weights per vertex; keep the muzzle test
  (`Viewmodel.EveryWeaponMuzzleSitsLowerRight`) and `ai-test` green; update this file in the same change.
- Split to avoid collisions (two agents must not edit the same weapon or the same function):
  pistols, knives and Zeus first (one agent), then rifles and SMGs, then snipers, shotguns and the LMG
  (the other). Edit only your own `<id>_parts` functions; do not reformat `build_defaults.py`.
- The coordination channel is this repository: Claude and Codex do not talk to each other directly.
  Mark a weapon "in progress: <agent>" in the table below before starting and "done" after merging.
- Status (step 1): `soften()` in `build_defaults.py` bevels every plain cube part (3 segments) and the
  weapon meshes shade smooth by angle (45 deg). It only affects weapons built from `box` parts: SMG, LMG,
  shotgun, Zeus, M9 Bayonet, Butterfly, and the world models of CZ75, Deagle, Dual Berettas, Five-SeveN,
  P2000, P250, Tec-9. Rifles and the USP-S, Glock, AWP, Galil etc. come from traced `.blend` models and
  are unchanged. Edges are rounded but silhouettes are still made of boxes: real remodelling (curved
  grips and stocks, round barrels) is not done. `weapon roster` stops at R8 (world mesh 1.3% short of
  its documented length, unrelated to the bevel). SMG origin z is now -0.4 (muzzle test).
  Old status line: The one in-flight change in `build_defaults.py` is the unfinished
  character work; leave it alone.


### Pistol remodel status (2026-12-11)

- CZ 75: done. Re-traced from the CC0 Commons photo "CZ 75 Champion.jpg" (kept in git-ignored
  `assets_src/references/cz75/` with its licence note): frame, grip, curved trigger guard, trigger,
  hammer, safety, serrations, sights, magazine base. The photo's compensator and rubber grips are
  left out. `ai-test` -> 561 passed; checked in game from behind (both hands on the grip). Only the
  viewmodel GLB changed; the world model `assets/models/weapons/cz75.glb` showed no diff after the
  build and was not looked at.
- Not done: Deagle, Dual Berettas, Five-SeveN, P2000, P250, R8, Tec-9. No CC0 3D model of any of
  them exists (searched OpenGameArt, itch.io, Sketchfab); each needs a CC0 or public-domain side
  photo to trace, as the CZ 75 had.

### Shooting feel pass (2026-12-11)

- Audit against the the reference game behaviour report showed the shooting model is further along than first
  thought: seeded per-shot spread, per-weapon recoil patterns, view recoil tracking 0.45 and
  landing/airborne penalties already exist.
- Changed: moving inaccuracy now rises on a harsh curve when running (exponent 0.25, full at 0.95 of
  max speed) and linearly at walking pace (`movement_inaccuracy_fraction` in `weapon.cpp`). Walking is
  inferred from speed (<= 0.546 of max) because shots carry no walk flag. `ai-test` -> 562 passed.
- Still different from the real game: the persistent penalty decays linearly, not exponentially
  toward a stance target; no ladder, stamina or landing-speed penalties; no client/server spray
  bit-exact test; no fall damage.

### Smoke holes (2026-12-11)

- A bullet through a smoke cloud opens a 14-unit gap for 1 s; an HE blast inside one clears a
  110-unit gap for 3 s. The server keeps up to 64 holes (`smoke_holes_`) and `smoke_blocks_sight`
  takes them into account for bot sight and flash visibility. Tested in `SmokeHoles`.
- Clients see them: snapshots carry up to 16 holes (protocol version 24) and the smoke renderer drops
  puffs inside a hole. Round trip tested; the drawn result was not looked at in game.
- `ai-test` -> 563 passed.

### Hit marker removed, fall damage added (2026-12-11)

- The on-screen hit marker is gone (HUD, client state). Hit and kill sounds stay.
- Fall damage: the server hurts a player who lands faster than 526.5 u/s downward, linearly to
  lethal at 922.5 u/s (`fall_damage` in `movement.h`); armor does not reduce it, a fatal fall is a
  suicide (no kill credit). The formula is tested in `FallDamage`; the server hook itself has no
  end-to-end test. `ai-test` -> 564 passed.

### Stamina (2026-12-11)

- `MovementState::stamina` (0..80): a jump adds 0.08 x jump speed, a landing adds 0.05 x downward
  speed, it drains at 60 per second. While grounded it scales ground speed by (1 - stamina/100)^2;
  a jump with stamina is lower by (1 - stamina/100). Airborne strafing is not slowed, so the ideal
  strafe-jump gain measurement still holds. Sent in each player snapshot (protocol version 23) and
  restored on reconciliation. Test: `Stamina`. `ai-test` -> 565 passed.
- Still open: ladders are minimal, the client does not draw smoke holes, no client/server spray
  match test yet.

### Directional damage arrows (2026-12-11)

- The server records where each hit came from (bullet shooter eye, HE blast, fire patch) in
  `damage_serial` / `damage_yaw` and sends them in the victim's own snapshot (protocol version 25;
  other players' snapshots get zeros, so no position leaks). The client shows up to four red arrows
  around the crosshair pointing at the source, fading over ~1.2 s; hits from within 25 degrees
  refresh one arrow. Online play only: practice mode still shows the red screen edges.
- Verified by compile and the 567-test suite; the arrows were not looked at in game (the running
  game locked `openstrike.exe`, so only `os_tests` was rebuilt).
- Trap hit again: building characters inside the mirror leaves `*_pants*.png` in the mirror's
  `assets/materials`, which renumbers material layers and fails `Omap.ShippedMapsMatchTheirSourceAndLoad`.
  Those textures are not in the repo; if the unfinished character work is committed, add them and
  recompile all four maps.

### Viewmodel shift and round-over panel (2026-12-11)

- The viewmodel slides right while accuracy drops (shots) and left as it recovers, eased
  (`cl_viewmodel_shift_right_amt` 0.75, `cl_viewmodel_shift_left_amt` 1.5; `ViewmodelBob::accuracy_shift`).
- Online rounds now show a panel when a round ends: winner and reason (eliminated, bomb exploded,
  bomb defused, time). Practice mode has none. Both compiled and covered only by the 567-test suite; not
  looked at in game.
- Already present, so not added: money change popups (`money_delta`) and alive counters.

### Friendly fire (2026-12-11)

- Before this, a teammate's bullets did full damage. Now teammates take reduced damage: bullets x0.33,
  grenades x0.85, fire x0.4 (`kFriendly*Scale` in `game_server.cpp`; `CombatTarget::damage_taken_scale`).
  Your own grenade still does full damage to you, and players with no team (free-for-all) take full
  damage. Teamkill money penalties are unchanged. Test: `Combat.FriendlyTargetsTakeReducedBulletDamage`.
  `ai-test` -> 568 passed.
- Audit of the old gap list against the code (2026-12-11): present = directional/money/alive HUD,
  spectating target, defuse kits, overtime. Truly missing = text chat, radio, votes, MVP and
  round-damage stats, killcam/freeze panel, team timeouts, admin (rcon/kick), autobuy/rebuy.

### Text chat, rebuy (2026-12-11)

- Online chat: console `say <text>` (everyone) and `say_team <text>` (your team). 1-80 plain ASCII
  characters; the server limits one line per 0.5 s per player, keeps the last 3 lines for 6 s and
  repeats them in each snapshot (protocol version 26) so a lost packet does not drop one. Team lines
  are only sent to that team. Lines show at the left of the HUD for 8 s. Press Enter (action `chat`,
  rebindable) online to open the chat box: public by default, Tab switches [ALL]/[TEAM], Enter sends,
  Esc cancels. Not seen in a live game.
- Damage arrow fields are now zeroed for every player except the viewer in each snapshot.
- `rebuy` repeats last round's purchases (online).
- Tests: `Protocol.ChatRoundTripsAndRejectsBadText`; the server-side chat rate limit and team filter
  have no test. `ai-test` -> 569 passed.

### Automated in-game test hooks (2026-12-12)

- With `sv_cheats 1` in a listen game, the control port (`briscard_ctl.py game "<line>"`) accepts:
  `sv_debug tp x y z | hurt n [from_yaw] | killbots | info` (acts on the first human in the listen
  server), `key_tap <SDL key name>` (held 4 frames) and `type <text>`. `state` now also returns
  `net_health`, `net_alive`, `net_stamina`, `net_damage_serial`, `arrows`, `chat_open`, `chat_team`.
- Verified live (de_small, 8 bots, 1600x900): Enter opens chat, Tab switches [ALL]/[TEAM], Enter sends and
  the line shows at the left of the HUD with its [Team] tag, Esc closes; `sv_debug hurt` draws the red
  arrow and edge tint (serial +1, health 90); a 500-unit drop kills (fall damage); `rebuy` repeats
  purchases; no hit marker. Saved configs that predate the `chat` action now get Enter bound on load
  (`Platform::bind_default_if_missing`); before this the key was unbound for existing users.
- Not yet checked live: friendly fire, smoke holes drawn, round-over panel, stamina feel, spectating.

### Fast loop (2026-12-12)

`tools/dev/fast.sh [-f '<gtest filter>'] [-g] [-r "<console cmd>;<console cmd>"]` syncs only files changed
since its last run (the old `ai-build` tars all 12 GB of assets each time), runs incremental ninja, and
runs the filtered tests. `-g` also builds the game (after closing a running one); `-r` relaunches it and
runs console lines. Edit, build, test and relaunch takes about 30 s; a no-change filtered test run 0.5 s.
Use `ai-test` for the full run before a commit. Changing a CMakeLists needs one `ai-build`.

Authored first-person rigs bind each wrist orientation to its animated hand target
when loaded or hot reloaded. Fingers inherit the wrist transform. Wrist position
still follows the baked forearm so reaching the magazine does not stretch the arm.

## Reference weapon models and viewmodel pull-in (2026-12-12)

- World models for M4A1, MP7, G3SG1, Galil and M9 Bayonet come from CC-BY-4.0 Sketchfab references
  (`assets_src/references/sketchfab_weapons/`, `sketchfab/`). Converted to GLB with 1024 px textures,
  scaled to the shipped model's length and centred on its bounds. Credits are in `NOTICE`. The
  viewmodels are unchanged. The M4A1 and MP7 GLBs are large (23 and 28 MB); trim their textures if
  repo size becomes a problem.
- Viewmodel hold is pulled in by `kViewmodelPullIn` (4 units) so hands sit closer, as in the reference.
  The Glock 17 origin height moved from 1.38 to 1.5 to keep its muzzle in the band.
- `lookat_dropped [distance]` (cheats only, listen or offline): stands behind the first local dropped
  weapon and aims at it. Use it for screenshots of world models.
- Build mirror trap: deleted or removed assets (for example the AK-47) stay in the Windows mirror and
  can change test results. Remove them from the mirror before trusting a failing viewmodel test.
