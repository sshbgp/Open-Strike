# Blender 5.3 Asset Authoring

Blender 5.3.0 is the minimum authoring and export baseline for Open-Strike. The
Open-Strike add-on rejects older versions so a different exporter cannot silently
change transforms, skinning, animation tracks, or materials.

## Shared scene rules

- Work in metres: Metric units, Unit Scale `1.0`.
- Keep asset identifiers and exported node/material names lowercase and stable.
- Apply scale before export. Keep the model origin and axes defined by its asset type.
- Use one armature per character or animated viewmodel; parent deforming meshes to it
  and bind them with normalized vertex groups named after deform bones.
- Keep each vertex to at most four meaningful bone influences for the runtime skin
  format. Do not leave mesh vertices unweighted on a skinned model.
- Use Principled BSDF materials and packed or repository-relative source textures.
  Runtime material maps are exported separately to `assets/materials/`.
- Preserve editable Blender sources and reference data in `assets_src/`; commit only
  final runtime exports under `assets/`.

## Weapons

- Use the dimensions and trace in `assets_src/weapons/<id>.json` as the source of truth.
- Model in metres, with the barrel along `-X`, `+Z` up, and the origin at the grip.
- Keep cuts, bevels, and panel lines intentional. Inspect evaluated Boolean/bevel results
  in Blender 5.3 before export; do not retain a modifier stack that produces broken
  geometry in the target version.
- Export the world model and its matching viewmodel from the same source dimensions.
  Verify silhouette, scale, grip, muzzle socket, and materials in-game.

## Viewmodels

- The eye is at the origin; forward is `+Y`, screen-right is `+X`, and up is `+Z`.
- Use one armature with `upperarm_l/r -> lowerarm_l/r -> hand_l/r`.
- Each hand has `thumb`, `index`, `middle`, `ring`, and `pinky` chains, each with
  segments `01 -> 02 -> 03`. Skin the hand and arms to these bones; do not substitute
  the character mesh for missing first-person geometry.
- Author the grip for the specific weapon. Check both hands, finger contact, sleeve
  cuffs, muzzle placement, and draw/fire/reload/inspect animation in the runtime view.
- Put animation actions on NLA tracks with stable clip names used by the game.

## Characters

- Use metres, feet at `Z=0`, and face the engine's `+X` forward direction.
- Keep the humanoid hierarchy stable: pelvis and spine through head, clavicles and
  arms, legs, and the same five three-segment finger chains as the viewmodel.
- Parent `weapon_socket` to `hand_r`. Keep non-deforming IK targets and pole controls
  out of the deforming mesh weights.
- Include at least `idle` and `run` NLA tracks. Check the bind pose and locomotion clips
  after glTF import; the renderer consumes exported animation, not Blender constraints.
- `assets/models/characters/default.glb` is a development mannequin, not final character
  art. A valid skeleton/export does not count as visual sign-off.

## Export and verification

Use `tools/blender/openstrike_addon.py` for authored-scene preflight and export. It
checks the Blender version, scene units, naming, bounds, rig chains, weights, clips,
materials, and triangle budget. Animated models export as GLB with skins and NLA
tracks; static weapons export without animation. Texture maps remain external to the
GLB in the engine's material library.

For example, validate an exported viewmodel from the repository root:

```powershell
blender.exe -b --python tools\blender\openstrike_addon.py -- --type viewmodel --id ak47 --import assets\models\viewmodels\ak47.glb
```

For a traced weapon, run `tools/dev/check_weapon_spec.py <id>` followed by
`tools/dev/weapon_pipeline.sh <id>`. Run `ai-test` after changing generated assets or
asset tooling. A passing export check is structural validation; visual inspection in
Blender and in-game is still required for silhouette, topology, grip, clipping, and
animation quality.

## Blender manual references

- [glTF 2.0 export](https://docs.blender.org/manual/en/5.3/addons/scene_gltf2.html):
  export triangulates quads and n-gons; validate the resulting triangle budget and
  tangent-space normal maps in the target renderer.
- [Retopology and remeshing](https://docs.blender.org/manual/en/5.3/modeling/meshes/retopology.html):
  automatic voxel/quad remeshing is not final deformation topology; animated hands and
  characters need edge flow built for their joints.
- [Armature skinning](https://docs.blender.org/manual/en/5.3/animation/armatures/skinning/introduction.html):
  use an Armature modifier and vertex weights for deforming meshes; rigid object parenting
  does not deform vertices.
