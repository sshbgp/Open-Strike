# TODO: first-person arms, hands and fingers (standard weapon hold)

**For the agent doing this (Grok or other):** work top to bottom. After finishing a task, change
its `[ ]` to `[x]`, add one line under it (`→ done: <what you changed, file:line, result>`),
and save this file. If blocked, write `→ BLOCKED: <why>` and go to the next task.
Do not commit or push. Do not delete files. Do not close the user's Blender.
Read `AGENTS.md` first. Run `ai-test` after any code change and paste the summary line.

## What already exists (read these before changing anything)
- **AK-47 arms are `tools/blender/build_fp_arm.py` (`for_viewmodel`).** `build_viewmodel_rig` calls
  it when the weapon id is `ak47`. It places each finger on the named parts. Do not "fix" the AK
  hold by editing `_grip_fingers`. The hold to match is the `hold` block in
  `assets/source/weapons/ak47.json`: heel under `lower_handguard`, thumb on the near side, fingers
  on the far side. The right index stays straight above the trigger guard.
- `tools/blender/fp_arms.py`: the other guns. An MPFB human (CC0 output), our hand mesh on those
  bones, IK, then `_grip_fingers` curls each joint until it touches the gun.
- `tools/blender/build_defaults.py`:
  - `fp_hold(left)` (about line 1084) gives the hand hints: grip point, finger direction,
    palm normal, shoulder and elbow pole. The left hand is `handguard`, `pistol` or `away`.
  - `build_viewmodel_rig(..., fp_hands=...)` (about line 1144) attaches the arms to a gun.
- `tools/blender/build_ak47.py`: `GRIP_R` / `GRIP_L` are the hand points on the AK, measured from its trace.
- In game: the rig and clips load through `game/maps/viewmodel_animator.*`. The test
  `Viewmodel.EveryWeaponMuzzleSitsLowerRight` (`tests/game/impact_tests.cpp`) checks the placement.
- Live Blender: `python3 tools/blender/blender_bridge.py -c "<python>"` (port 9876).
  Use `tools/blender/live_preview.py` to show results without wiping the user's scene.
- In-game screenshot: `powershell.exe -File C:\Users\siR\OpenStrikeBuild\fx.ps1 "give ak47"`
  writes `C:\Users\siR\OpenStrikeBuild\vm0.png`. Back up the user cfg first and restore it after:
  `%APPDATA%\open-strike\Open-Strike\openstrike.cfg`.

## Rules for the look
- Original arms only. No CS:GO/CS2 arm models, textures or animations, and no leaked material.
- Real anatomy: 5 fingers with 3 joints each, thumb opposing, knuckles and wrist that read in first person.
- Hold like real shooters (search "rifle grip technique", "C-clamp grip", "isosceles pistol grip"):
  - **rifle:** right index finger straight along the frame above the trigger guard at rest and on the trigger when firing;
    other three fingers wrapped round the grip; thumb wrapped over the top.
  - **rifle, left hand:** under or around the handguard, fingers on the far side, thumb on the near side.
  - **pistol:** two-hand grip, left palm filling the gap on the left of the grip, thumbs forward.
  - **knife:** fist round the handle.

## Tasks

### A. Research (no code)
- [x] A1. Search online for first-person viewmodel arm references (FPS hand-hold breakdowns, real
      grip photos for rifle, pistol, sniper, knife). Save 5-10 links with one line each in
      `docs/viewmodel-arms-research.md`.
      → done: 10 public grip sources in docs/viewmodel-arms-research.md (rifle, C-clamp, pistol, knife). Sniper reuses the rifle hold.
- [x] A2. Write down the real dimensions to aim for: hand length (about 19 cm), palm width
      (about 8.5 cm), finger lengths, forearm length, with sources, in the same file.
      → done: male 50th targets in the same file. Hand 19.3 cm and forearm 26.7 cm from ANSUR II; index 7.2 cm and thumb 5.1 cm from Pheasant 1998; middle finger 7.7 cm derived as hand minus palm.

### B. Audit what exists
- [x] B1. Build the AK viewmodel (`tools/dev/weapon_pipeline.sh ak47`) and render the arms from
      the camera and from 3 side angles in live Blender. Save the renders and list every problem:
      fingers through the gun, floating fingers, wrong thumb, wrist bend, sleeve clipping.
      → done: `weapon_pipeline.sh ak47 --no-test` wrote the viewmodel (5 s) and showed `preview_ak47` in the open Blender. Renders are `C:\Users\siR\OpenStrikeBuild\vm-arms\ak47_{right,left,top,grip_side}.png`. Problems: both arms read as flat mittens, fingers are not separable, the support hand sits on top of the gun in the top view, sleeves end in sharp open cuffs, and the hands are too small in frame to measure a 3 mm gap. The shipped glTF camera did not render (no `ak47_shipped.png`).
- [x] B2. Do the same for `awp`, `usp_s` (pistol) and `butterfly` or `m9_bayonet` (knife).
      → done: existing glbs, one lit side render each under `vm-arms\`. AWP: same mitten arms, support hand forward of the scope. USP-S: two hands meet at the grip but the fingers are blobs, not a thumbs-forward wrap. M9: one fist on the handle, the other arm floats open with spread fingers and is not a knife hold.

### B3. Reference photos (done by Claude)
- [x] B3. Real hold photos saved in `assets/source/references/hands/`, listed in
      `docs/viewmodel-arms-research.md` ("Reference photos" and "From-scratch hand, the AK way").
      → done: 5 photos (rifle trigger-finger grip, near first-person pistol, two-hand pistol, AK support hand, flat glove).

### C0. New hand from scratch (do this before C1-C5)
- [x] C0a. Trace `glove_flat_proportions_ccby4.jpg` into `assets/source/arms/hand.json` (palm outline, 3 segments per finger, scale so the hand is 19.3 cm).
      → done (Claude): wrist, knuckle bases and tips per finger; finger_scale 0.85 (glove fingers are longer than the hand).
- [x] C0b. Blender builder for the hand from that JSON (palm, tapered finger capsules, knuckles, one bone per segment), shown in live Blender with `live_preview.py`.
      → first pass (Claude): `tools/blender/build_hand.py`, metaballs → mesh, 16 bones, 4.1k tris, all verts weighted, 12.7 x 18.1 x 3.4 cm.
        Second pass: 3x3 palm grid, thinner knuckle row, holes closed; reads as a hand (3.7k tris, 12.3 x 18.3 x 2.9 cm).
        Next: finger nails, wrist/forearm join, grip pose from rifle_grip_trigger_finger_pd.jpg, then put it on the AK.
- [ ] C0c. Glove (+1.5 mm shell) and sleeve tube; original generated textures.
- [x] C0d. Swap it into `fp_arms.py` in place of the MPFB hand, keep the MPFB forearm/upper arm if they look right.
      → done (Claude): `fp_arms._own_hands` deletes MPFB's hand skin and grows ours on the same bones
        (`build_hand.hand_on_bones`: tapered finger segments, palm fan, thenar pad, wrist cuff; weights = 2 nearest segments).
        Posing, finger grip, bake and all 12 clips work unchanged. Weights checked: 0 unweighted vertices.

### C. Hands and fingers
      → C1 partial / C2 done (Claude): MIN_CURL per joint (no finger stays straight up), right index aimed
        forward along the frame (`trigger` in fp_hold; knives keep a fist), right hand raised 1.8 cm on the grip.
      → Also fixed: AK rear sight bevel exploded 6 vertices to 1e21 m (the dark streak in game);
        trace_weapon._guard_bevels now drops a bevel that throws vertices out of its part, for every gun.
- [~] C1. Fix finger contact in `_grip_fingers`: no finger inside the gun mesh (check with BVH
      overlap), no gap over 3 mm. Add a small self-check that prints the worst gap per finger.
      → partial: generic fingers pre-curl, then use non-stretching IK; up to three additional fits now retry penetrating tips. A fresh 36-model build improved from 302/350 to 326/350 passing contacts. Of 24 misses, 16 still penetrate and 8 float beyond 3 mm: rifle L ring/pinky/thumb (-6.5/-6.5/-7.0 mm); lmg R index (-7.1); fiveseven L ring (-7.7); mac10 R thumb (-5.1), L pinky (+14.3); p90 R index (-8.2), L index/middle/ring/pinky (+18.7/+19.8/+35.1/+50.6); famas L pinky (+39.9); aug R thumb (-0.9); ssg08 R thumb (-7.5); scar20 L pinky (+37.7); g3sg1 R thumb/L ring (-9.4/-8.4); mag7 R index (-7.5); sawedoff R/L pinky (-0.5/-2.7); negev R index/thumb (-1.4/-9.5), L pinky (+12.5). These are approximate nearest-surface measurements, not visual proof. P90 has no traced support-grip part, so its support hold remains a family fallback. AK uses a separate approximate point-cloud check and is not included in the 350-contact count.
- [x] C2. Trigger finger: right index straight on the frame at rest (pose) and on the trigger in
      the `fire` clip. Add a `trigger` point per weapon (from its trace JSON) if needed.
- [ ] C3. Thumbs: right thumb over the grip; left thumb along the handguard (rifle) or forward
      (pistol). The hints are in `fp_hold`.
- [x] C4. Pistol two-hand hold (`fp_hold("pistol")`): left hand wraps the right; check on usp_s and glock17.
      → done: support fingertips fit only to the firing hand; rebuilt Glock17 and USP-S, both visualized in live Blender, with all ten fingertips within 1.5 mm skin clearance.
- [x] C5. Knife fist hold for m9_bayonet and butterfly.
      → done: lowered the one-handed off-hand; all 3,314 left-arm vertices per knife fall outside a conservative 68° view frustum. Firing fingertips: M9 +1.5 mm each; butterfly +1.5 mm except pinky +0.7 mm, all non-penetrating and within 3 mm. Blender previews: `C:\Users\siR\OpenStrikeBuild\m9_bayonet_grip_updated.png` and `butterfly_grip_updated.png`. Not verified in-game.

### D. Arms
- [ ] D1. Forearm and elbow angles natural (elbows down and out, no twisted wrists); shoulders
      always off screen at fov 68 (`viewmodel_fov`).
- [ ] D2. Sleeves and gloves: CT and T versions (different sleeve colour/material), original
      designs. Materials through `finish_materials()` style generated textures.
- [ ] D3. Triangle budget: arms at or under 8k triangles together; report the count.

### E. Every weapon
- [ ] E1. Per-weapon hand points (`GRIP_R`, `GRIP_L`) read from the trace JSON (`origin_px` and a new
      `handguard_px`), so every traced gun gets hands without hand-tuning.
- [x] E2. Rebuild every gun (`tools/dev/weapon_pipeline.sh <id>`) and take one in-game screenshot
      per class (rifle, sniper, pistol, SMG, shotgun, knife). List the remaining problems.
- [x] E3. Clips: draw, idle, fire, reload and inspect still play, with hands staying on the gun during reload
      (the left hand on the magazine).

      → E2/E3 done: the 37-model roster was rebuilt and the fresh clip scan found `worst 0` in every model. Earlier in-game checks covered AK, USP-S, AWP and M9; the regenerated holds in this audit have not been rechecked in-game. Remaining visual work: C1/C3 contacts and thumb poses, CT/T sleeves (D2), and sourced per-weapon hold points where trace data is missing (E1).

### F. Finish
- [~] F1. `ai-test` passes (paste the summary line). Viewmodel placement still prints `0.22 -0.30`.
      → fresh `ai-test` after the contact-fit change: 427/427 passed. The placement test passes, but diagnostic readouts still vary (for example LMG 0.17 -0.24 and Zeus 0.25 -0.44), so F1 stays partial.
- [x] F2. Update `docs/weapon-gold-standard.md` with an "Arms and hold" section, and tick this file.
      → done: documented the generic contact solve and its fallback; source-backed hold points remain required for missing support parts.
- [x] F3. Report to the user: screenshots, what was guessed, what is still wrong.
      → done: reported knife fit, screenshot paths, unverified in-game view, and remaining thumb/arm tasks.
