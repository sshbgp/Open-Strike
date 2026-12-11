# Weapon gold standard

Template: AK-47 (`assets_src/weapons/ak47.json`).

A weapon is done only when every gate below passes.

## Current gaps (even on the AK-47)

- Geometry still has square-ish extruded profiles in some areas.
- Missing micro-detail (rivets, pins, checkering, gas-block ports, etc.).
- Not yet fully realistic.

## How to gather detail without only photos

Use:
- Manufacturer technical manuals
- Military TMs
- Patent drawings and exploded diagrams
- Dimensional tables

Target: real dimensions within ~1%, controlled edge rounding, finished external detail.

## Pipeline

1. Reference (manufacturer/military dimensional source and a side photo or drawing when available)
2. Trace into `assets_src/weapons/<id>.json`
3. Verify the assembled model length within 1%; use `overall_length_m` when the trace adds a
   separately dimensioned attachment beyond the reference image span. Use the pixel overlay when
   a local reference image exists. If it does not, retain the cited source and inspect the
   silhouette in Blender.
4. Export world + viewmodel, set sockets, run `ai-test`

Fast path: `tools/dev/weapon_pipeline.sh <id>`. It requires Blender 5.3.0 or newer
and stops on Blender/export errors rather than copying stale outputs.

Blender authoring, axis conventions, GLB export, and validation are standardized in
[blender-5.3.md](blender-5.3.md).

## Materials

`metal`, `steel`, `wood`, `bakelite`, `polymer`, `green`  
PBR: base / normal / ORM.

## Budgets

- World model: ~17k triangles
- Viewmodel: ~25k with arms

## Arms

AK uses dedicated path. Other guns use contact solve.  
All clips must print `worst 0`.
