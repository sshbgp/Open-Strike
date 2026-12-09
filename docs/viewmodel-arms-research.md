# Viewmodel arms: hold references and sizes

Research for [TODO-viewmodel-arms.md](TODO-viewmodel-arms.md). Public shooting instruction and anthropometry only. No game-asset references.

Target body for the first-person arms: a right-handed adult near the male median below. The same skeleton is scaled; CT and T differ by sleeve colour, not by hand size.

## Holds

Rifle, firing hand. High on the grip. Middle, ring and little fingers wrap the grip. The index stays straight along the frame, outside the guard, until the shot, then presses with the pad. Thumb wraps over the grip.

- https://crateclub.com/blogs/loadout/how-to-hold-an-assault-rifle-mastering-the-fundamentals — index straight and outside the guard until the decision to fire; pad of the finger, not a wrap through the guard.
- https://riflescopejudge.com/how-to-grip-a-rifle/ — index works on its own; the other three fingers wrap with moderate pressure.

Rifle, support hand. C-clamp on an AK-style handguard: fingers under or on the far side, thumb on the near top, palm against the side, elbow down. A traditional palm-under cup is the prone alternative and lets the muzzle rise when standing. For the AK the hand sits on the wood handguard, not out at an AR rail end.

- https://blog.primaryarms.com/guide/what-is-the-c-clamp-grip-on-an-ar15/ — thumb over the top, fingers underneath, palm on the side.
- https://www.swatmag.com/article/c-clamp-grip-successful-c-clamping/ — elbow down, thumb at 12 o'clock, pull the gun back into the shoulder.
- https://www.gunsandammo.com/editorial/drive-the-gun-how-to-use-the-support-hand-with-ar-type-rifles/247887 — the forward hand is there to point the muzzle, not only to fight recoil.

Sniper. Same two-hand rifle hold. The support hand sits further back, where a longer forend still lets the elbow stay down. No separate grip family.

Pistol. High two-hand hold. Strong-hand web under the tang. Support palm fills the gap on the left of the grip and the support fingers wrap the strong-hand fingers. Both thumbs point forward, on the same side of the gun so a thumb never crosses behind the slide. Elbows slightly bent, not locked. Isosceles: chest square to the target, both arms out.

- https://www.ssusa.org/content/our-guide-to-finding-your-best-pistol-grip-stance/ — thumbs-forward variants and the square isosceles stance.
- https://heloderm.com/grip-hold-and-stance — support hand wraps the front of the strong hand; both thumbs stay on the slide side.
- https://en.wikipedia.org/wiki/Isosceles_Stance — support fingers around the strong-hand fingers; arms straight but not locked.

Knife. Hammer grip: a fist on the handle, blade out of the thumb side, thumb curled down onto the hand. The off hand stays off the blade.

- https://www.swatmag.com/article/get-grip-complete-guide-knife-grips/ — fist, blade from the thumb side, thumb curled and squeezed (Janich, citing Applegate).
- https://www.jayfisher.com/Knife_Grip_Styles_Hand_Sizing.htm — fingers under the handle, thumb against the forefinger, wrist square.

## Sizes to build toward

Male 50th percentile unless noted. ANSUR II figures are from the 2012 U.S. Army survey as republished by the ANSUR II explorer (Gordon et al. 2014; soldiers aged 17–58, so a bit larger than a civilian mix).

| Measure | Target | Source |
|---|---|---|
| Hand length, wrist to middle fingertip | 19.3 cm | ANSUR II hand length, male 50th. https://ergoassessment.cam/ansur-2-data-explorer/ |
| Palm breadth across the knuckles | 8.8 cm | ANSUR II hand breadth, male 50th. Same page. The todo's 8.5 cm is inside the male 5th–95th band (8.1–9.6 cm). |
| Palm length, wrist to middle-finger crease | 11.6 cm | ANSUR II palm length, male 50th. |
| Middle finger, crease to tip | 7.7 cm | Derived: hand length minus palm length (19.3 − 11.6). Not a separately published ANSUR row. |
| Index finger length | 7.2 cm | Pheasant, Bodyspace (1998), British men 19–65, 50th, via https://www.ergonomics4schools.com/lzone/tools.htm |
| Thumb length | 5.1 cm | Same Pheasant table, male 50th. |
| Hand circumference over the knuckles | 21.2 cm | ANSUR II, male 50th. |
| Forearm, radiale to stylion | 26.7 cm | ANSUR II, male 50th. Elbow bone to the thumb-side wrist, arm hanging. |
| Elbow to middle fingertip | 48.0 cm | ANSUR II forearm-hand length, male 50th. Elbow bent 90°, hand straight. |

Female medians on the same ANSUR page, if a smaller hand is ever needed: hand length 18.0 cm, breadth 7.8 cm, palm length 10.8 cm, forearm 24.0 cm.

German working-age men in the ISO/TR 7250-2:2010 preview sit close to this: hand length 50th about 19.1 cm is not in the sample extract; the extract's male hand-length row was not fully readable. Do not use that PDF for a number that was not in the visible cells. Pheasant's British male hand length 50th is 18.9 cm, so 19.3 cm is the upper of the two published medians and matches the todo's "about 19 cm".

## Reference photos (saved in `assets/source/references/hands/`, git-ignored, modelling only)
All from Wikimedia Commons; US military photos are public domain.

| File | Commons source | Licence | Use it for |
|---|---|---|---|
| `rifle_grip_trigger_finger_pd.jpg` | File:M4 carbine qualification (6269769).jpg | Public domain | **Main rifle hold**: right hand high on the grip, index straight along the frame above the guard, thumb wrapped over; support hand C-clamp on the handguard (left edge) |
| `pistol_grip_firstperson_pd.jpg` | File:190509-A-BD610-2280 - SACEUR Security Detachment qualification at the TSC range (22 of 23).jpg | Public domain | **Pistol hold from almost the player's eye**: closest real photo to a viewmodel camera |
| `pistol_two_hand_side_pd.jpg` | File:Marines fire M9 pistol (4517947524).jpg | Public domain | Two-hand pistol wrap from the side, thumbs forward, elbows |
| `ak_support_hand_pd.jpg` | File:Firing an AK-47 101103-A-FN852-059.jpg | Public domain | Support hand on an AK wooden handguard, elbow down |
| `glove_flat_proportions_ccby4.jpg` | File:Gloves, 3 pairs (AM 1979.118-4).jpg | CC BY 4.0 | Flat glove laid out: palm outline and finger length ratios to trace |

## From-scratch hand, the AK way (plan)
1. **Trace the flat hand** from `glove_flat_proportions_ccby4.jpg` like a weapon: palm outline
   and each finger's three segments in pixels, scaled so the hand is 19.3 cm (ANSUR II).
   Store as `assets/source/arms/hand.json` (same JSON style as the weapon traces).
2. **Build it in Blender** from that JSON: rounded palm slab, three tapered capsules per finger
   (thumb two plus the metacarpal), knuckle bulges, wrist; one bone per segment.
3. **Glove and sleeve:** the glove is a thickened copy of the hand (+1.5 mm); the cuff and sleeve are a tube
   on the forearm. Use original generated textures (`finish_material` style: fabric and leather).
4. **Pose the AK in `build_fp_arm.for_viewmodel`**, not with the `fp_arms` curl. The support hand
   follows the `hold` block in `assets/source/weapons/ak47.json` (heel under the handguard, thumb
   along the near side, fingers on the far side). A thumb-on-top C-clamp is a different rifle.
   The firing hand is the rifle hold above: index straight at rest, on the trigger when firing,
   thumb over the grip.
5. **Gate**, as the outline gate does for guns: render from the viewmodel camera next to
   `rifle_grip_trigger_finger_pd.jpg` and `pistol_grip_firstperson_pd.jpg`, and compare
   finger count, finger spacing, thumb position and wrist angle. No finger may sit inside the gun mesh.

## Rigging techniques (online)

- [Blender Stack Exchange: Rigging two-handed weapon in Blender 2.8](https://blender.stackexchange.com/questions/196709/rigging-two-handed-weapon-in-blender-2-8) — the accepted answer parents two handle bones to a weapon root, constrains each hand controller to its handle with Child Of, then poses the fingers. A useful way to keep both wrists attached while the weapon moves.
- [Xandev: Rigging FPS arms in Blender](https://xandev133.github.io/2024/10/19/rigging-fps-arms.html) — practical FPS arm setup with controller bones, two-bone arm IK and a pole target, plus individual finger controls and a first-person camera.
- [Blender Manual: Inverse Kinematics](https://docs.blender.org/manual/en/latest/animation/armatures/posing/bone_constraints/inverse_kinematics/introduction.html) — official explanation of IK end-effectors; use it for wrist/arm placement while preserving direct control over finger poses.
- [Blender Artists: Quick Finger Collision](https://blenderartists.org/t/quick-finger-collision-hand-grabbing-and-finger-collision-for-blender/1649666) — a commercial add-on post describing object-collision-guided finger posing for grabbing and holding props; evidence this is a common hand/prop problem, not a required dependency.
- [SanjoSolutions/hand-posing](https://github.com/SanjoSolutions/hand-posing) — open-source Rigify add-on that fits editable hand controls to a nearby surface. It requires Rigify's standard controls and locally convex targets, so it does not plug into this project's custom hand rig directly.
- [V-ARM 01 Realistic Male Hands](https://superhivemarket.com/products/v-arm-01-realistic-male-hands) — commercial proportion/detail reference (listing: 17,952 tris, Rigify-based AXIS). Its GLB/FBX exports omit IK/FK controls and drivers, so it is not a drop-in for our custom hand-bone names and baked clips. Use only as a visual reference unless separately purchased; the seller's license forbids redistributing the raw asset.

**Takeaway for this project:** place the palm/wrist with arm IK, then fit each finger to the relevant contact surface and refine the thumb manually. Use the weapon for firing-hand contact and the firing hand itself for a pistol support hand; evaluate the final pose from the game camera.
