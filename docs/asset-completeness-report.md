# Asset completeness report

Updated 2026-12-05. "✓" means verified in the running game or by a test. A weapon is complete only when every column is ✓.

| Asset | World model | PBR maps | Viewmodel | Viewmodel clips | Third-person on character | Status |
|---|---|---|---|---|---|---|
| Rifle (AK-class, `rifle`) | ✓ original, primitive-built | ✓ steel, wood | ✓ animated rig, 14 bones | ✓ idle, draw, fire, reload, reload_empty, inspect (checked in game: inspect, reload) | ✓ socket attach | **Reference slice.** Art fidelity: blockout+ (built from code shapes, not hand-modelled) |
| Pump shotgun (`shotgun`, 9 pellets) | ✓ original, primitive-built | ✓ steel, wood, polymer | ✓ animated rig, sliding pump bone | ✓ idle, draw, fire (pump rack), reload (shell by shell), inspect; no reload_empty by design (checked in game: idle, fire, reload) | ✓ socket attach | Second slice. Same fidelity as the rifle |
| Pistol (`pistol`, polymer 9 mm) | ✓ original, primitive-built | ✓ steel, polymer | ✓ animated rig: slide, magazine | ✓ all 6; empty reload starts slide-locked and releases it (checked in game: idle, reload_empty) | ✓ socket attach | Same fidelity as the rifle |
| Bolt sniper (`sniper`, scope 40°) | ✓ original, primitive-built | ✓ steel, polymer | ✓ animated rig: bolt, magazine | ✓ all 6; fire includes a right-hand bolt cycle (checked in game: idle, fire) | ✓ socket attach | Scope enforced by the server (protocol v7) |
| Knife (`knife`, one-handed) | ✓ original, primitive-built | ✓ steel, polymer | ✓ animated rig (right hand; left out of view) | ✓ idle, draw (twirl), fire (slash), inspect; no reload by design (checked in game: idle, fire, inspect) | ✓ socket attach | Same fidelity as the rifle |
| Grenades (HE/flash/smoke) | procedural sphere in flight | — | hidden while held | — | — | Placeholder |
| Default mannequin | ✓ original (built in code), segmented | colours | n/a | n/a | ✓ 22 clips, 4-way walk/run/crouch, aim pitch | Usable default; stylised blockout, not a final character |
| Other weapon categories (SMG, machine gun, …) | — | — | — | — | — | Not started |

## Rules for marking a weapon complete
1. The world model and viewmodel pass `openstrike_asset_validator` and the Blender add-on's Validate with 0 errors.
2. Every clip that suits its mechanics exists and was looked at in game (`viewmodel_play`).
3. Its PBR maps are present (not colour-only).
4. It works offline and online (the server owns damage and reload timing).

## Known limits
- **Scope:** the server applies +4° spread to unscoped shots from scoped weapons. Scoping is a player input like any other, so the client's flag is trusted only for that choice; it gains nothing on other weapons. There is no scope-in delay or scoped walk-speed penalty yet.
- I haven't seen the scope overlay on screen yet: right-click can't be driven from the test harness.
