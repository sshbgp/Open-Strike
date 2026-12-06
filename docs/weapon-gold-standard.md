# Weapon gold standard (template: AK-47)

Every roster weapon is built to the same standard as the AK-47
(`assets/source/weapons/ak47.json`). A weapon is done only when every gate below passes.

## 1. Reference
- Find a clean **studio side photo of the real gun**: plain background, both sides if possible, no perspective.
  Museum collections are best; the AK used the Swedish Army Museum photo on Wikimedia Commons.
  Search with `tools/dev/commons_refs.py` or a normal web search.
- Save it under `assets/source/references/<id>/`. This folder is git-ignored: references are for modelling only and are never shipped.
- Crop the side you trace. Muzzle-left photos show the left side.
- Record the source and licence in the spec's `reference` field, and the cropped file in `ref_image`.
- Look up the real dimensions: overall length, barrel length, and width of receiver, stock, grip and magazine.
  When no official width exists, use measured furniture sizes and say so in `notes`.

## 2. Trace (assets/source/weapons/<id>.json)
- `python3 tools/dev/ref_grid.py <photo> <out>` draws a grid labelled in the photo's native pixels; read coordinates off it.
- Trace every outside part as its own entry, in the photo's pixel space:
  - **Body:** receiver, dust cover or slide, barrel, gas parts, muzzle device, both sights.
  - **Furniture:** handguards, stock, butt plate, grip.
  - **Lower parts:** magazine, trigger, trigger guard, magazine catch.
  - **Controls and fittings:** selector, charging handle, sling loops.
- Detail tools:
  - `studs` for rivets and pins (both sides);
  - `cuts` for slots, vents, windows and recesses;
  - narrow `profile` strips with `mirror` for stamped ribs;
  - `picatinny` for rails;
  - `taper` where the width changes along the gun (stocks, grips, handguards).
- Use real widths. Use `round` on wood and polymer (8 to 12 mm) and keep metal edges crisp (1.5 to 3 mm).
- Use the materials as they really are: `metal` (blued steel), `steel` (grey stamped), `wood`, `bakelite` (checkered), `polymer`, `green`.

## 3. Silhouette gate
- Build with `trace_weapon.build` (bridge), then run `python3 tools/dev/overlay_check.py <id> <out>`.
  This draws the model's outline in cyan over the photo, aligned pixel for pixel.
- Fix the JSON until the outline sits on the photo everywhere, within about 5 px on a 2000 px photo.
- The built length must match the real overall length within 1%.

## 4. Export and game
- `build_defaults.py -- weapon <id>` (or `build_ak47.py` for the AK) exports the world model and the viewmodel.
  Finishes come from `finish_materials()`.
- Copy the new `assets/materials/*` files from the build mirror back to the repo, along with the glbs.
- Set the animation pivots and sockets (magazine, bolt or charging handle, trigger, muzzle, eject) from the trace's pixel coordinates.
- Run `ai-test`. `Viewmodel.EveryWeaponMuzzleSitsLowerRight` must print the muzzle at screen (0.22, -0.30);
  otherwise adjust `viewmodel_origin`.
- Check in game with `fx.ps1 "give <id>"`. Back up and restore the user cfg around game runs.

## Budgets
- World model: about 17k triangles (AK: 16.9k).
- Viewmodel: about 25k with the arms.
