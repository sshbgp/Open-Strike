# Weapon gold standard

Template: AK-47 (`assets/source/weapons/ak47.json`).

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

1. Reference (studio side photo or technical drawing)
2. Trace into `assets/source/weapons/<id>.json`
3. Silhouette gate (outline matches reference, length within 1%)
4. Export world + viewmodel, set sockets, run `ai-test`

Fast path: `tools/dev/weapon_pipeline.sh <id>`

## Materials

`metal`, `steel`, `wood`, `bakelite`, `polymer`, `green`  
PBR: base / normal / ORM.

## Budgets

- World model: ~17k triangles
- Viewmodel: ~25k with arms

## Arms

AK uses dedicated path. Other guns use contact solve.  
All clips must print `worst 0`.
