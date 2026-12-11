#!/usr/bin/env python3
"""Independent reference model for movement measurements (roadmap M1.1).

Re-implements the published Source-style ground/air movement equations from scratch, with
Open-Strike's the reference game-profile constants, and prints the reference table used by
AGENTS.md and tests/movement/movement_measurement_tests.cpp. It shares no code with
engine/movement, so an engine bug shows up as a mismatch instead of moving both sides.

    python3 tools/movement_lab/reference_model.py
"""
import math

DT = 1.0 / 128.0
MAX_SPEED = 250.0
ACCEL = 5.5
FRICTION = 5.2
STOP_SPEED = 80.0
GRAVITY = 800.0
JUMP = 301.993
AIR_ACCEL = 12.0
AIR_CAP = 30.0
ACCURATE = 0.34 * MAX_SPEED


def friction(v):
    speed = math.hypot(*v)
    if speed < 0.1:
        return [0.0, 0.0]
    new = max(speed - max(speed, STOP_SPEED) * FRICTION * DT, 0.0)
    return [c * new / speed for c in v]


def accel(v, wish, wish_speed, rate, cap=None):
    add = (wish_speed if cap is None else min(wish_speed, cap)) - (v[0] * wish[0] + v[1] * wish[1])
    if add <= 0:
        return v
    step = min(rate * wish_speed * DT, add)
    return [v[0] + wish[0] * step, v[1] + wish[1] * step]


def ticks_until(v, wish, done, limit=2000):
    for tick in range(1, limit):
        v = friction(v)
        if wish:
            v = accel(v, wish, MAX_SPEED, ACCEL)
        if done(math.hypot(*v)):
            return tick
    return limit


def jump(strafe):
    """Ground jump at 250 u/s. Returns (apex height, airborne ticks, horizontal speed on landing)."""
    z, vz, v = 0.0, 0.0, [MAX_SPEED, 0.0]
    apex, tick = 0.0, 0
    vz -= GRAVITY * 0.5 * DT
    vz += JUMP
    while True:
        tick += 1
        if tick > 1:
            vz -= GRAVITY * 0.5 * DT
        if strafe:  # ideal air strafe: wish direction perpendicular to velocity every tick
            speed = math.hypot(*v)
            v = accel(v, [-v[1] / speed, v[0] / speed], MAX_SPEED, AIR_ACCEL, AIR_CAP)
        z += vz * DT
        if z <= 0.0:
            return apex, tick, math.hypot(*v)
        apex = max(apex, z)
        vz -= GRAVITY * 0.5 * DT


def main():
    rows = {
        "accelerate_ticks_to_99pct": ticks_until([0.0, 0.0], [1.0, 0.0], lambda s: s >= 0.99 * MAX_SPEED),
        "stop_ticks_from_250": ticks_until([MAX_SPEED, 0.0], None, lambda s: s == 0.0),
        "counter_strafe_ticks_to_accurate": ticks_until([MAX_SPEED, 0.0], [-1.0, 0.0],
                                                        lambda s: s <= ACCURATE),
    }
    apex, air, _ = jump(False)
    _, air_strafe, landing_speed = jump(True)
    rows["jump_apex_units"] = round(apex, 2)
    rows["jump_air_ticks"] = air
    rows["running_jump_distance_units"] = round(MAX_SPEED * air * DT, 1)
    rows["ideal_strafe_jump_gain_ups"] = round(landing_speed - MAX_SPEED, 1)
    for name, value in rows.items():
        print(f"{name},{value}")


if __name__ == "__main__":
    main()
