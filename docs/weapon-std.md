# Weapon gold standard (template: AK-47)

Every roster weapon is built to the same standard as the AK-47
(`assets/source/weapons/ak47.json`). A weapon is done only when every gate below passes.

## Fast path (one command)
`tools/dev/weapon_pipeline.sh <id>` does steps 3 and 4 headless: traces the .blend, exports the
glbs while the outline check renders in parallel, copies only changed files back, runs `ai-test`.
No live Blender needed; about 25 s for the AK.

## 1. Reference
- Clean studio side photo of the real gun. Save under `assets/source/references/<id>/` (git-ignored).
- Record source and licence in the spec.

## 2. Trace (assets/source/weapons/<id>.json)
- Trace every outside part. Use real widths. Round wood/polymer, crisp metal edges.
- Materials: metal, steel, wood, bakelite, polymer, green.

## 3. Silhouette gate
- Outline must sit on the photo (within ~5 px on 2000 px photo).
- Length match within 1%.

## 4. Export and game
- Export world + viewmodel. Set sockets from trace.
- `ai-test` must pass. Check in game.

## Budgets
- World model: ~17k triangles.
- Viewmodel: ~25k with arms.

## Arms and hold
- AK uses dedicated path in `build_fp_arm.py`.
- Other guns use `fp_arms.py` with contact solve.
- Gate: all clips print `worst 0`.

Full details match the previous `weapon-gold-standard.md`.
