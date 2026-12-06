# Asset pipeline: Blender → Wrench → Open-Strike

This guide covers how art and maps get into the game: the tools, the rules, the step-by-step workflows, and an honest status. The detailed format rules live in [content-pipeline.md](content-pipeline.md) (assets) and [map-format.md](map-format.md) (maps).

## 1. Audit: what the repository already has

| Area | What exists | Where |
|---|---|---|
| Renderer | Direct3D 11, forward PBR-style shading, ACES tone mapping, sun shadows, sky with aerial haze, a 2D texture array of up to 256 named materials (colour + optional normal map) | `engine/renderer/`, `engine/shaders/d3d11_mesh.hlsl` |
| Model format | **glTF 2.0 / GLB** (via cgltf): positions, normals, UVs, node transforms, base-colour factor, material names | `game/maps/gltf_loader.cpp` |
| Skinned models | GLB skins (64 joints max), named animation clips, socket lookup (`find_joint`) | `game/maps/skinned_gltf.cpp` |
| Animation | Gameplay-driven state machine with cross-fades. It reads the movement state (speed, crouch, airborne, fire, reload) and never moves the player. | `game/maps/animation_state_machine.cpp` |
| Maps | `.wmap` JSON source (brushes, spawns, zones, lights, props, practice bots) → `.bsp` (OSBSP1) package | `game/maps/wmap_loader.cpp`, `bsp.cpp` |
| Collision | Boxes, convex brushes and a ground plane, swept-hull moves (`CollisionWorld`). Graphics settings never touch it. | `engine/collision/` |
| Weapons | Built-in knife/pistol/rifle plus `assets/weapons/*.osweapon` (JSON) | `engine/weapons/weapon_catalog.cpp`, `weapon_file.cpp` |
| Editor | **Wrench**: Open-Strike's own editor. It is part of this repository, not the unrelated "Wrench" projects that share the name. Features: 2D/3D/first-person views, brushes, vertex edit, clip, hollow/subtract CSG, per-face materials, entities, prefabs, layers, undo, validation, compile and playtest, Weapon Maker. | `editor/wrench/` |
| Validators | `openstrike_asset_validator` (all of `assets/`), `wrench --validate` (maps) | `game/maps/asset_validation.cpp` |
| Compilers | `openstrike_bsp_compiler`, `wrench --compile` | `tools/bsp_compiler/` |
| Blender tooling | `build_defaults.py` (starter content), `openstrike_addon.py` (validate + export), `blender_bridge.py` (live control) | `tools/blender/` |

**Decisions:**
- **Wrench owns maps; Blender owns meshes.** We do not add a second map format or an importer from Hammer or Source 2. Models made in Blender reach maps as Wrench props, which keeps one format and one compiler.
- **One model format: GLB.** Blender exports it natively, it holds meshes, skins and animations, and the engine already loads it, so no custom binary format is needed.
- **The file path is the asset's identity.** Folders give the role (`characters/`, `weapons/`, `viewmodels/`, `props/`), and `assets/weapons/<id>.osweapon` ties a weapon's id to `assets/models/weapons/<id>.glb`. With no separate registry there is nothing to fall out of sync. A real registry (tags, thumbnails, dependencies) is on the roadmap for when the library gets large.

## 2. Conventions

| Rule | Value |
|---|---|
| Units | Blender metres (unit scale 1.0). The engine converts to game units (1 m = 39.37 units). |
| Ids / file names | lowercase `a-z 0-9 _` (`smg`, `crate_wood_large`) |
| World weapon | Barrel to **−X**, top **+Z**, origin at the grip. Rifle about 0.9 m, pistol about 0.2 m. |
| Viewmodel | Eye at the origin looking **+Y**; right **+X**, up **+Z**. The weapon sits about (0.1, 0.4, −0.15) m. |
| Character | Faces **+X**, feet at Z = 0, 1.0–2.5 m tall, one armature, at most 64 bones, bone `weapon_socket` under the right hand |
| Character clips | Required: `idle`, `run`. Optional: `walk crouch_idle crouch_walk jump fall land death fire reload hit` (a missing clip falls back to idle). |
| Materials | `os_<name>` binds to the game material `<name>` (texture in `assets/materials/`); any other material uses its Base Color. |
| Triangle budgets | Weapon 15k, viewmodel 30k, character 40k, prop 100k (warnings) |

## 3. Workflows

### Set up Blender (once)
1. Blender 5.3 (portable) is at `C:\Users\siR\OpenStrikeBuild\blender\blender-5.3.0-windows-x64\blender.exe`.
2. *Edit > Preferences > Add-ons > Install from Disk*, pick `tools/blender/openstrike_addon.py`, then tick **Open-Strike**.
3. In the 3D view press **N** and open the **Open-Strike** tab.

### Artist: a new weapon
1. In Wrench: *Tools > Weapon Maker*, set the stats, and save as `assets/weapons/smg.osweapon`.
2. In Blender, model the gun following the conventions above. Name its materials `os_metal`, `os_polymer` and so on, or give them Base Colors.
3. In the Open-Strike panel: Type **Weapon**, Id `smg`, then **Validate**, fix whatever it lists, then **Export**. This writes `assets/models/weapons/smg.glb`.
4. Optionally, pose arms holding the gun from the camera's point of view, then use Type **Viewmodel**, Id `smg`, and **Export**.
5. Start the game and type `give smg` in the console.

### Artist: a new character
1. Import `assets/models/characters/default.glb` into Blender. It is the reference skeleton and has every clip.
2. Model or skin your character onto that armature. Keep `weapon_socket` and the NLA tracks named after the clips.
3. Type **Character**, Id `attacker` or `defender`, then **Validate** and **Export**.

### Level designer: a map
1. Open Wrench (`scripts\run_wrench.cmd`). Use *File > New* or open `assets/maps/default.wmap`.
2. Block it out with brushes. Assign materials per face. Place attacker and defender spawns, bombsites A/B, buy zones and lights.
3. Place Blender props with the **Prop** tool (model path `assets/models/props/<id>.glb`). Their collision comes from brushes (`clip` brushes for invisible walls).
4. Use **Validate Map**, then **Playtest**. Playtest saves the map, compiles the `.bsp`, starts a local server and connects to it.
5. Every map in `assets/maps/` shows up in the game's map list.

### Batch / CI checks
```powershell
openstrike_asset_validator.exe assets                       # whole tree: models, maps, weapons, audio
wrench.exe --validate assets\maps\my_map.wmap
blender.exe -b --python tools\blender\openstrike_addon.py -- --type weapon --import assets\models\weapons\smg.glb
blender.exe -b --python tools\blender\build_defaults.py      # rebuild the starter content
```

## 4. Status

| Item | Status |
|---|---|
| GLB weapons, viewmodels and props load and render | Implemented and tested (`DefaultContent` test, screenshots) |
| Default mannequin (original: skeleton, body, 22 clips incl. 4-way walk/run/crouch, weapon_socket), default weapons, animated arms, default map | Implemented and tested |
| Engine validator: character socket and clips, unskinned character, triangle budgets | Implemented and tested (`ValidatorRejectsUnskinnedCharacter`) |
| Blender add-on: validate (units, ids, scale, orientation, origin, UVs, missing textures, skeleton, clips, budgets) + one-click export | Implemented and tested headless: passes on the starter content, rejects broken input |
| Add-on panel inside the Blender UI | Installs and runs; the panel itself has not been looked at on screen |
| Wrench → BSP → game: geometry, per-face materials, spawns, zones, lights, props | Implemented and tested (already existed) |
| Gameplay-driven third-person animation | Implemented (already existed) |
| PBR textures from Blender: base colour, normal, roughness, metallic and AO written by the add-on as engine layers, then lit by a GGX shader | Implemented and tested (textured default rifle, checked in game) |
| Emissive and opacity maps, BC texture compression | Not implemented |
| LODs, model collision meshes, viewmodel skeletal animation (equip/inspect/reload clips) | Not implemented |
| Asset registry with tags, thumbnails and dependency tracking | Not implemented (Wrench's asset browser has thumbnails and search) |
| Navigation mesh, occlusion/PVS, spectator cameras, sound propagation | Not implemented |
| Texture compression (BC7) and streaming | Not implemented |

## 5. Roadmap (in priority order)

1. **Texture quality:** BC7/BC5 compression, correct sRGB handling, emissive maps (PBR maps are done; see `core-game-roadmap.md`, M4.2).
2. **Animated viewmodels.** Skinned arms with `idle / draw / fire / reload / reload_empty / inspect` clips, driven by the weapon state on the client. The server stays authoritative; animations never change gameplay timing.
3. **Collision for props:** `UCX_`-prefixed convex hulls in the GLB, turned into convex brushes by the BSP compiler.
4. **LODs:** `_LOD1` / `_LOD2` meshes in the GLB, chosen by screen size.
5. **Asset metadata:** an `assets/registry.json` generated by the validator (id, type, tags, dependencies, triangle counts), shown in Wrench's asset browser.
6. **Maps:** nav-mesh baking for bots, PVS/occlusion, spectator camera entities.
