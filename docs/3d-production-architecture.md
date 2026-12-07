# 3D production architecture: Blender → Wrench → Open-Strike

This document covers how 3D art (weapons, arms, characters, props) is made, checked and loaded. Related docs:
- [asset-pipeline.md](asset-pipeline.md): conventions and workflows;
- [content-pipeline.md](content-pipeline.md): folders and material files;
- [core-game-roadmap.md](core-game-roadmap.md): priorities.

## Design policy

Open-Strike's weapons, arms and characters are **original designs**.
- Weapons follow real-world firearm *categories* and mechanics: an AK-class 7.62 rifle, a polymer service pistol, a bolt-action sniper, a pump shotgun, and so on. They get Open-Strike names and their own geometry.
- We do **not** recreate another game's specific weapon models, knife families, character designs, skins or animations. That rules out a model-for-model CS2 inventory or animations copied from showcase videos.
- Gameplay *feel* (CS:GO) and visual *quality* (CS2) are the benchmarks; the art itself is ours.
- Reference material is limited to real-world firearm documentation and our own design sheets.

## The pieces and how they connect

```
Blender (author)                      Wrench (inspect, place)           Open-Strike (runtime)
  tools/blender/openstrike_addon.py     editor/wrench/                     game/client, engine/renderer
  - validate + one-click export   ──►   asset browser: thumbnails,   ──►   GLB loaders (static / skinned)
  - PBR maps -> assets/materials        Weapon Maker (.osweapon)           material layer arrays (PBR)
  tools/blender/build_defaults.py       map props, playtest                viewmodel animator + GPU skinning
  (reference assets, rebuilt from code)                                    asset validator (CI)
```

The **single source of truth** is the file system plus the weapon definition:
- `assets/weapons/<id>.osweapon` (or a built-in definition) holds the id, stats and category.
- `assets/models/weapons/<id>.glb` is the world/third-person model.
- `assets/models/viewmodels/<id>.glb` is the first-person model: static, or **animated** when it contains a skeleton.
- `assets/materials/<id>_<material>{,_normal,_orm}.png` are the PBR maps written by the add-on.

No second manifest is kept in sync by hand. A generated registry is on the roadmap.

## Formats

| What | Format | Why |
|---|---|---|
| Meshes, skeletons, animations | glTF 2.0 binary (`.glb`) | Native Blender export, loaded by cgltf, no custom format |
| Textures | PNG/JPG per map, loaded into texture arrays with mipmaps | Already the renderer's material system |
| Weapon data | `.osweapon` JSON | Existing Weapon Maker format |
| Maps | `.wmap` → `.bsp` | Existing Wrench format |

## Animated first-person viewmodels

**Rig contract** (checked by both validators):
- At most 64 bones.
- Recommended bones: `root > weapon > magazine, bolt, ik_hand_r, ik_hand_l` and `upperarm/forearm/hand_{r,l}`. Arm IK is solved in Blender and baked on export; the engine only sees the sampled bones.
- Space: eye at the origin, looking +Y, right +X, up +Z, in metres. The engine converts to view space and inches.
- Clips are NLA tracks named `idle` (required), `draw`, `fire`, `reload`, `reload_empty`, `inspect`. A missing clip is skipped; `reload_empty` falls back to `reload`.

**Runtime** (`game/maps/viewmodel_animator.*`, `game/client/main.cpp`, renderer):
- Gameplay events start the clips. Draw plays on weapon switch, fire on every shot, and reload / reload_empty when a reload begins.
- The reload clip is **stretched to the weapon's gameplay reload time**. The server's timing is the truth, and the animation never changes gameplay.
- Inspect is on **F** (`+lookatweapon`). It is ignored while reloading and cancelled by any action.
- Clips cross-fade over 60 ms.
- The pose is sampled on the CPU (14 bones for the rifle) and skinned on the GPU in the viewmodel pass. That pass reuses the character skinning shader and the last bone-palette slot.
- A static viewmodel or a bare weapon model still works: the procedural draw/kick/reload motion is used for those.
- **Preview** from the console: `viewmodel_play <clip>` plays a clip, and `viewmodel_anim_rate 0.1` slows it down to inspect it.

**Reference asset:** `tools/blender/build_defaults.py` builds the default rifle rig. It is an original AK-class design: ribbed dust cover, gas tube, slant brake, curved steel magazine, wood furniture.
- Its 6 clips include a magazine drop, a fresh magazine insert and, on empty, a bolt rack with the left hand.
- Its PBR textures are steel, wood and polymer.

**More weapons:** the pistol (slide and magazine bones; the empty reload starts with the slide locked back) and the bolt sniper (bolt bone; every shot is followed by a right-hand bolt cycle) use the same builder, with an optional per-weapon `offset` for where the grip sits on screen. The knife is one-handed (the left hand rests out of view) and has no reload clip: viewmodels named `knife*` are exempt from that check. The pump shotgun (`shotgun_parts`, `shotgun_viewmodel_clips`). Its fore-end has a `pump` bone; fire racks it and reload loads shells one at a time. Both rigs come from one builder, `build_viewmodel_rig(id, parts, roles, grips, bones, clips)`: parts whose names start with a role prefix are skinned to that bone. New weapons reuse it.

## Third-person weapon actions

Characters play weapon actions on an **upper-body layer** (`AnimationStateMachine::upper_state/upper_time/upper_weight`, 0.12–0.15 s fades). The legs keep the movement clip (idle/walk/run/crouch/jump) while the arms play `fire`, `reload` or `switching`.
- Mixing is per bone in local space (`ClipLayer`, `sample_skin_palette_layered`). The hierarchy stays intact, and the weapon socket follows the layered hand.
- The bone mask (`upper_body_mask`) is spine_02 and up, neck and head, clavicles, arms, hands and fingers. Fingers are included for characters that have them.
- Online players: snapshots carry no fire events, so a drop in magazine count on the same weapon counts as a shot, and a new active weapon counts as a switch (`RemoteWeaponActivity`). Reload comes from the snapshot's reload flag.
- Bots now fire and reload while moving (previously only when nearly still).

**Original mannequin** (`build_mannequin` in `tools/blender/build_defaults.py`). Everything is authored in code; no third-party clips.
- **Skeleton:** about 30 bones with the UE-style names the engine uses (`pelvis`, `spine_01..03`, `neck_01`, `head`, `clavicle/upperarm/lowerarm/hand/thigh/calf/foot_{l,r}`, `weapon_socket`).
- **Rig controls:** arm and leg IK (hands parented to the chest, feet to the root, elbow/knee poles), baked on export.
- **Body:** segmented mannequin shell, rigidly skinned per bone.
- **Clips:** idle, crouch_idle; `walk`, `run`, `crouch_walk` each in four directions (`""`, `_left`, `_back`, `_right`) from one parametric `gait()`; jump, fall, land, death, hit; fire, reload, switching (upper body).
- **Stance:** standing idle is an athletic stance: left (support) foot forward, right foot back and turned out, knees bent, hips back and bladed 25°. Each weapon hold leans the chest forward into the gun (spine_02/03 pitch) and turns the head back onto the sights. The hand IK targets hang off `spine_01`, so the lean and the blading move the shoulders while the gun stays aimed. Preview the combined pose live with `preview('rifle')` in `tools/blender/live_build.py`.
- **Ragdoll deaths:** `game/maps/ragdoll.*`, a Verlet ragdoll (joints as particles, bones and torso braces as distance constraints, real floor via `CollisionWorld::floor_height`). It starts from the last living pose with the body's momentum plus a backward push; the client renders it through `skin_palette_from_world`.
- **Kit and fingers:** the mannequin wears a helmet, plate carrier, belt, gloves, knee pads and boots (material `os_mannequin_gear`). Each hand has four two-segment fingers and a thumb (`index_01_r` …) built curled into a grip; they are part of the upper-body mask.
- **Turn in place:** standing still, the feet stay planted and the spine twists toward the aim (`AnimationStateMachine::aim_twist`, split 30/30/40 over spine_01–03). Past 55° the body shuffles round at 360°/s with side-step legs; moving, the body follows the aim. Characters render at `body_yaw()`.
- **Strafe lean and hit flinch:** the upper body leans up to 7° into strafes. A health drop knocks the chest back and sideways for ~0.25 s on top of whatever is playing.
- **Foot planting:** `BodyPose::ground` probes the floor under each foot (`CollisionWorld::floor_height`). The hips drop up to 0.3 m for the lower foot and two-bone IK lifts each foot onto its own step or slope.
- **Per-weapon upper body:** `hold_`, `fire_`, `reload_` and `switching_` clips for each hold type (`rifle`, `shotgun`, `sniper`, `pistol`, `knife`; e.g. `fire_shotgun` racks the pump, `fire_sniper` cycles the bolt, `fire_knife` slashes). The client picks the type from the weapon's catalog data (melee, pistol category, pellets > 1, zoom). The hold always drives the upper body; an action clip replaces it while it plays. Missing clips fall back to the generic `fire`/`reload`/`switching` layer.
- **Directional blending:** the client blends the two direction clips around the smoothed movement angle (`AnimationStateMachine::move_angle`). All directions of a gait share a cycle length, so the phases line up.
- **Stride matching:** locomotion plays at `speed / reference` (walk 80, run 162, crouch 59 units/s forward; side steps 0.55× and back steps 0.8× of that), so the feet don't slide at normal speeds.
- **Weapon in hand:** world weapons keep their authored grip origin. The client applies one fixed rotation from the socket frame (pinned by the `MannequinGaitsAndWeaponSocket` test).
- **Aim pitch:** spine_01–03 bend 70% of the look pitch; clavicles (arms and gun) and neck add the rest. Online, pitch travels in input commands and snapshots as a signed byte (±89; the server rejects anything outside that, and non-finite yaw), then is interpolated.

**Unweighted vertices:** the exporter puts them on a static `neutral_bone`, where they stay at the T-pose and stretch long triangles out of the model. The engine validator now rejects any skinned model with vertices on `neutral_bone`.

## Wrench model inspector

In Wrench's asset browser, right-click a model and choose **Inspect Model** (`editor/wrench/model_inspector.*`). The inspector shows:
- static or skinned, triangle and vertex counts, size in metres;
- each material with whether its normal and ORM maps exist;
- the skeleton as a tree;
- the clips with play/pause, loop, a time scrubber and speed;
- orbit, pitch and auto-spin controls.

The model is drawn in the 3D viewport with the game's own loader and GPU skinning. Static models go through the same path with one bone. The math lives in `model_preview.*` and is covered by the `ModelPreview` test.

## Validation

| Check | Engine validator (`openstrike_asset_validator`) | Blender add-on |
|---|---|---|
| Parse / buffers / missing images | ✓ | missing texture files |
| Scale, units | ✓ | ✓ metric, unit scale, size per type |
| Orientation / pivot | — | ✓ weapon along −X, origin at grip, character faces +X with feet at 0 |
| Skeleton: ≤ 64 bones, valid parents and weights | ✓ | ✓ |
| Character: `weapon_socket`, clips | ✓ | ✓ |
| Viewmodel rig: `idle` required, other clips reported (`reload_empty` optional) | ✓ | ✓ |
| Triangle budgets per type | ✓ | ✓ |
| UVs present when textured | — | ✓ |

Regression tests:
- `DefaultContent.*`: default assets load; the rifle rig has all clips and its reload moves the pose.
- `ViewmodelAnimator.*`: one-shot clips, fallback, stretched reload.

## Not built yet (in priority order)

1. **Hand-modelled weapon art.** Current weapons are built from code primitives. Next is sculpted or modelled meshes with bevels and baked normal maps. The pipeline above carries them unchanged.
2. **Grip polish on the remaining guns.** Viewmodels already have skinned arms, five fingers and the six clips. The AK grip is placed by `tools/blender/build_fp_arm.py` from the gun's named parts. The other guns are still posed by `tools/blender/fp_arms.py`.
3. **More weapons.** Compact SMG, Squad Gun and Zeus are built (world mesh and viewmodel rig). Still open: clips that match mechanics the templates do not have yet (revolver, dual pistols).
4. **Third-person weapon actions:** upper-body fire, reload and throw layers on the character skeleton.
5. **LODs** (`_LOD1` / `_LOD2`), `UCX_` collision meshes, and a generated asset registry with completeness flags shown in Wrench.
6. **Cosmetics:** material-override files per weapon (finish, wear mask), kept separate from geometry.
