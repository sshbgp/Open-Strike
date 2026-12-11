# Content pipeline

## Runtime and source files

- Ship final runtime content from `assets/` only: models, maps, materials, audio and configs.
- Keep editable source art, weapon traces and hand specifications in `assets_src/`.
- Keep local reference images and documents in `assets_src/references/`. That directory is
  ignored because reference material may be private or large; preserve original source filenames
  there for attribution.
- Exported runtime assets use lowercase names without spaces. Use `_base`, `_normal` and `_orm`
  suffixes for material textures.

## Weapon assets

Weapon traces live at `assets_src/weapons/<id>.json`; optional Blender authoring files use the
same stem. A local `ref_image` enables the pixel overlay check; dimensioned or externally sourced
traces may omit it, in which case the pipeline reports that the overlay was skipped. Keep the
source identified in `reference` and verify the model's dimensions and silhouette in Blender.
Run `tools/dev/check_weapon_spec.py <id>` before building, then use
`tools/dev/weapon_pipeline.sh <id>` to build and validate the runtime weapon and viewmodel.
Exported models go under `assets/models/`.

The original hand proportions are specified in `assets_src/arms/hand.json` and consumed by the
Blender hand and first-person arm builders.

Use Blender 5.3.0 or newer for authoring and GLB export. The Open-Strike add-on validates
scene units, asset orientation, skeletons, weights, and animation tracks before export; see
[blender-5.3.md](blender-5.3.md) for per-asset conventions and validation commands.

## Map and editor content

Editable maps use `.wmap` in `assets/maps/`; compiled maps currently use `.bsp`. Wrench edits
maps and weapon assets in place. See [map-format.md](map-format.md) for map data and
[wrench.md](wrench.md) for editor workflow.
