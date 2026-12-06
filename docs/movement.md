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

Not covered yet: crouch-jump height (depends on the duck-hull rules, which have no independent
model) and walking/crouched speeds (direct multipliers, covered by `tests/movement/`).
