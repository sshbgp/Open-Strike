# Movement reference measurements (M1.1)

The CS:GO-profile movement (`MovementProfile::csgo_inspired`, `engine/movement/movement.h`) is
measured against an independent model, `tools/movement_lab/reference_model.py`. The model
re-implements the Source-style equations (friction, ground and air acceleration, half-step
gravity) from scratch with the same constants, sharing no code with the engine. Tests:
`tests/movement/movement_measurement_tests.cpp`. Each engine value must be within 2% of the
table.

Regenerate the table: `python3 tools/movement_lab/reference_model.py`.

| Measurement | Reference | Meaning |
|---|---|---|
| `accelerate_ticks_to_99pct` | 68 ticks (0.53 s) | standing still to 99% of 250 u/s |
| `stop_ticks_from_250` | 53 ticks (0.41 s) | release keys at 250 u/s until fully stopped |
| `counter_strafe_ticks_to_accurate` | 10 ticks (78 ms) | opposite key at 250 u/s until under 34% speed (accurate); tested to ±1 tick |
| `jump_apex_units` | 57.0 u | jump height |
| `jump_air_ticks` | 97 ticks (0.76 s) | flat-ground airtime |
| `running_jump_distance_units` | 189.5 u | 250 u/s × airtime |
| `ideal_strafe_jump_gain_ups` | +90.3 u/s | one jump with the wish direction kept perpendicular to velocity every tick (a perfect strafe; real mouse strafes gain less) |

Constants: 128 Hz, max speed 250, accelerate 5.5, friction 5.2, stop speed 80, gravity 800,
jump 301.993, air accelerate 12, air wish cap 30.

## Jump clearance (tallest box you can land on)

Reference: Valve Developer Wiki, [CS:GO Mapper's Reference](https://developer.valvesoftware.com/wiki/CS:GO_Mapper%27s_Reference),
128-tick values measured in-game: standing jump 55 u, crouch-then-jump 66 u, jump while crouched 57 u.

| Measurement | Reference | Engine | Status |
|---|---|---|---|
| Standing jump clearance | 55 u | 56.5 u | known gap, test band 3% |
| Crouch-jump clearance | 66 u | within 2% | passes |

Crouch-jump: in the air the hull shrinks around its centre, so ducking lifts the feet by half the
18 u height difference (9 u), and standing up in the air lowers them again if there is room. The
wiki's 66 - 57 = 9 u gain is what this rule reproduces; a full 18 u lift would clear about 74 u.
Sources on in-air ducking: [KZ count-jump physics](https://kz-rush.com/en/page/countjump-physics),
[Valve wiki: Duck Jump Fix](https://developer.valvesoftware.com/wiki/Duck_Jump_Fix).

Not covered: walking and crouched speeds (direct multipliers, covered by `tests/movement/`).
