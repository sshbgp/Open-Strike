# Weapon playbook for AI agents (strict, step by step)

Follow these steps in order. Do not skip a step, do not invent tools, do not edit C++ for a model job.
Template to copy: `assets/source/weapons/ak47.json` (rifle) or `awp.json` (sniper).
Background: `docs/weapon-gold-standard.md`.

## Rules
- Units: pixel coordinates are in the reference photo's own pixels; `width`, `round`, `diameter`,
  `y` of studs and cut depths are METRES (0.03 = 30 mm). Tube `y` is a PIXEL row.
- Never use Valve/CS assets or the leaked 2019 report. Photos are modelling references only.
- Do not commit or push. Do not delete files. Report what you changed and what you guessed.

## Steps
1. **Real name.** Find the real gun the game weapon is based on (search the web). Example: the
   AWP is the Accuracy International AWM (German Army G22). For `ak47`, follow
   `assets/source/weapons/ak47.json` — its trace and its `hold` block. Do not swap the variant.
2. **Photo.** Find a straight SIDE view (not angled) with the whole gun visible. Try Wikimedia
   Commons with every name the gun has (military codes too):
   `python3 tools/dev/commons_refs.py <id> "<name>" 6` then look at the images.
   If you hit "HTTP 429", wait 30 s and retry. Save the chosen photo in
   `assets/source/references/<id>/` and crop/resize it to about 2000 px wide.
2b. **How it is held.** Search the manufacturer manual, an army field manual or a training video for
   how a shooter holds THIS gun (where the support hand goes: handguard, vertical foregrip, magazine
   well, pump; pistols: two-hand wrap). Write it in the JSON:
   `"hold": {"support": "handguard", "part": "lower_handguard", "source": "<URL or manual name>",
   "notes": "heel under the handguard, thumb along the near side, fingers on the far side"}`.
   Copy the researched hold. The AK's notes are the line above; a thumb-on-top C-clamp is a different gun.
   `support` is one of handguard, foregrip, magwell, pump, two_hand_pistol, one_hand; `part` is the
   traced part the left hand holds (it is placed on it automatically). Never invent it: no source, ask.
3. **Grid.** `python3 tools/dev/ref_grid.py <photo> /tmp/grid_<id>` and look at every tile.
4. **Write the JSON.** Fill `id`, `reference` (file name + licence), `ref_image`, `notes`
   (real length + source), `scale` (`length_m`, `px_from` = butt end x, `px_to` = muzzle end x),
   `origin_px` (pistol-grip point), `muzzle` ("left" or "right"), then one entry per outside part.
5. **Check.** `python3 tools/dev/check_weapon_spec.py <id>` must print OK. Fix every FAIL line.
6. **Build.** `tools/dev/weapon_pipeline.sh <id>` (about 25 s). Needs the Windows build machine.
7. **Outline.** Open `/tmp/claude-1000/overlay_<id>/overlay_*.png`. The cyan line must sit on the
   gun's edge everywhere (within about 5 px). Move the JSON points that are off, go back to step 5.
8. **Placement.** In the `ai-test` output, the line `<id> muzzle screen X Y` must read `0.22 -0.30`.
   If not, change `viewmodel_origin` in `assets/weapons/<id>.osweapon` (or the per-id block in
   `engine/weapons/weapon_catalog.cpp` for awp/usp_s/glock17/rifle):
   x += (0.22 - X) * depth * 0.899 ; z += (-0.30 - Y) * depth * 0.506 ; rerun.
9. **Report** the overlay image, the test summary line, and the list of guessed values.

## Part names the hands need (they are placed automatically from these)
- Right hand: a part named `pistol_grip` or `grip`.
- Left hand: `foregrip`, `lower_handguard`, `handguard`, `forend`, `pump`, `fore_stock` or `chassis`.
Use these exact names, or the hands fall back to fixed family positions (build log line `hold <id>: ...`).

## Common mistakes
- Width in millimetres (30) instead of metres (0.03): the checker catches it.
- Angled photo: the outline never fits. Find a side view instead.
- Forgetting `ref_image`: the outline check cannot run.
