# Weapon gold standard (template: AK-47)

Every roster weapon is built to the same standard as the AK-47
(`assets/source/weapons/ak47.json`). A weapon is done only when every gate below passes.

## Fast path (one command)
`tools/dev/weapon_pipeline.sh <id>` does steps 3 and 4 headless: traces the .blend, exports the
glbs while the outline check renders in parallel, copies only changed files back, runs `ai-test`.
No live Blender needed; about 25 s for the AK (was several minutes of manual steps).
Edit the JSON, rerun, read `/tmp/claude-1000/overlay_<id>/overlay_*.png`.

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

## Camera feel (all weapons, `game/client/camera_feel.h`)
Render-only; the aim still comes from the player's own yaw and pitch plus the weapon's recoil.
- **Aim punch:** the view follows `view_recoil_tracking` (default 0.45) of the spray recoil, so the
  player sees the climb they must pull against.
- **Shot kick:** a short upward snap on each shot, scaled by weapon class
  (sniper > shotgun > heavy > rifle > pistol).
- **Shell casings:** a brass case flies out to the right on every shot (render only).
- **Explosion shake:** HE blasts shake the view, fading with distance (none past 600 units) and over 0.7 s.
  A weaker bang never overrides a stronger one that is still running.

## Arms and hold
- **AK-47** arms are `tools/blender/build_fp_arm.py` (`for_viewmodel`). The hand is the traced
  19.3 cm hand in `assets/source/arms/hand.json`. This path does not use MPFB. Do not re-pose the AK
  with `fp_arms.py`.
- The AK hold is the `hold` block in `assets/source/weapons/ak47.json`: right hand on `pistol_grip`
  (index straight along the frame, three fingers around the grip, thumb over the top); left hand on
  `lower_handguard` (heel under the wood, thumb along the near side, fingers on the far side).
- **Other viewmodels** still use `tools/blender/fp_arms.py`: an MPFB arm with our hand mesh, posed by
  `fp_hold` in `build_defaults.py`. Generic fingers are curled against the nearby weapon surface
  before non-stretching fingertip IK; if IK misses by more than 3 mm, the curled pose is retained
  rather than stretching the finger. When a fingertip penetrates the nearest surface, up to three
  additional non-stretching fits retry that contact. Build output reports approximate fingertip skin
  gaps; a full 36-model generic audit passed 326/350 contacts, with 24 still outside tolerance (16
  penetrating and 8 floating). This is a geometry diagnostic, not proof of a visually correct hold.
  Knives keep a firing-hand
  fist; the one-handed off-hand is lowered out of first-person view.
  The butterfly's pinky uses a wider target clearance for its paired handle surfaces.
  For two-hand pistols, the support fingers fit against the firing hand rather than the slide, and
  the support thumb wraps over the firing-hand thumb.
  A weapon without a traced support part still uses its family fallback and needs a sourced hold
  point before its support-hand contact can be considered verified.
- Gate: `blender -b --python tools/blender/check_viewmodel_clips.py -- assets/models/viewmodels`
  prints `worst 0` for every clip. Preview in the open Blender with `live_glb.py` / `live_preview.py`.
  Do not reset that scene.
