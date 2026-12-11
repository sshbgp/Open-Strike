#!/usr/bin/env python3
"""reference parity audit for console variables.

Reads every register_cvar / add_cvar call in the game and server sources and checks the ones
listed in REFERENCE against reference: the name must exist, the default must match and, when given,
the range (CvarRange) must match. Exits 1 on any mismatch so CI catches a drifted setting.

Values come from community references (cited per entry); only values two sources agree on, or
that a sourced reference config shows, are listed. Run: python3 tools/dev/ref_cvar_audit.py
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]

# name: (default, min, max, source). min/max None = no range check.
REFERENCE = {
    # Viewmodel (public command pages; Classic preset = reference default).
    "viewmodel_fov": ("60", 54, 68, "reference Desktop preset"),
    "viewmodel_offset_x": ("1", -2.5, 2.5, "reference Desktop preset"),
    "viewmodel_offset_y": ("1", -2, 2, "reference Desktop preset"),
    "viewmodel_offset_z": ("-1", -2, 2, "reference Desktop preset"),
    "cl_prefer_lefthanded": ("0", None, None, "reference is right-handed by default"),
    "cl_righthand": ("1", None, None, "the reference game name, right-handed by default"),
    # Mouse.
    "zoom_sensitivity_ratio": ("1.0", None, None, "csdb.gg zoom_sensitivity_ratio"),
    "m_yaw": ("0.022", None, None, "Source default"),
    "m_pitch": ("0.022", None, None, "Source default"),
    # World FOV is fixed at 90 for players in reference.
    "fov": ("90", None, None, "reference locks fov at 90 (fov_cs_debug needs sv_cheats)"),
    "sv_cheats": ("0", None, None, "Source default"),
    # Crosshair (reference names).
    "cl_crosshairsize": ("5", None, None, "public command page"),
    "cl_crosshairalpha": ("200", 0, 255, "csdb.gg cl_crosshairalpha"),
    # Movement (reference server defaults, see AGENTS.md).
    "sv_gravity": ("800", None, None, "reference default"),
    "sv_maxspeed": ("320", None, None, "reference default"),
    "sv_accelerate": ("5.5", None, None, "reference default"),
    "sv_airaccelerate": ("12", None, None, "reference default"),
    "sv_friction": ("5.2", None, None, "reference default"),
    # Competitive rules (gamemode_competitive.cfg values, emeraldhost / steamanalyst guides).
    "mp_freezetime": ("15", None, None, "gamemode_competitive"),
    "mp_roundtime": ("1.92", None, None, "gamemode_competitive"),
    "mp_buytime": ("20", None, None, "gamemode_competitive"),
    "mp_maxrounds": ("24", None, None, "gamemode_competitive (MR12)"),
    "mp_startmoney": ("800", None, None, "gamemode_competitive"),
    "mp_c4timer": ("40", None, None, "gamemode_competitive"),
    "mp_maxmoney": ("16000", None, None, "gamemode_competitive"),
}

# Open-Strike fixes competitive bunny-hop behavior in movement rules and exposes no switches
# to enable the alternate behavior (8a18f05).
FIXED_MOVEMENT_CVARS = {"sv_autobunnyhopping", "sv_enablebunnyhopping"}

# Names reference does not have, allowed only as hidden aliases of the reference name.
OLD_NAMES = {
    "cl_crosshair_length": "cl_crosshairsize",
    "cl_crosshair_gap": "cl_crosshairgap",
    "cl_crosshair_thickness": "cl_crosshairthickness",
    "cl_crosshaircolor_a": "cl_crosshairalpha",
}

# Read only by the settings screen on purpose (a readout, not an engine setting).
DISPLAY_ONLY = {"dpi"}

CALL = re.compile(
    r'(?:register_cvar|add_cvar)\(\s*"(?P<name>[A-Za-z0-9_+]+)"\s*,\s*'
    r'(?:"(?P<default>[^"]*)"|(?P<expr>[^,]+))(?P<rest>.*?)\);',
    re.S,
)
RANGE = re.compile(r"CvarRange\{true,\s*(-?[\d.]+)f?,\s*true,\s*(-?[\d.]+)f?\}")


def same_number(a, b):
    try:
        return abs(float(a) - float(b)) < 1e-6
    except ValueError:
        return a == b


def registrations():
    found = {}
    for path in [p for d in ("game", "server", "engine") for p in (ROOT / d).rglob("*.cpp")]:
        text = path.read_text(encoding="utf-8")
        for m in CALL.finditer(text):
            line = text.count("\n", 0, m.start()) + 1
            found.setdefault(m.group("name"), []).append(
                (m.group("default"), m.group("rest"), f"{path.relative_to(ROOT)}:{line}")
            )
    return found


def main():
    found = registrations()
    problems = []
    for name in sorted(FIXED_MOVEMENT_CVARS & found.keys()):
        problems.append(f"{name}: must remain unregistered under fixed competitive movement rules")
    for name, (default, lo, hi, source) in REFERENCE.items():
        if name not in found:
            problems.append(f"{name}: missing (reference has it; {source})")
            continue
        for value, rest, where in found[name]:
            if value is None:
                # Computed default (settings / MatchConfig): checked through the shipped cfg or a
                # unit test, not here. Listed so it is never silently assumed correct.
                print(f"not checked (computed default): {where} {name}")
                continue
            if not same_number(value, default):
                problems.append(f"{where} {name}: default {value}, reference {default} ({source})")
            if lo is not None:
                r = RANGE.search(rest)
                if not r or not same_number(r.group(1), lo) or not same_number(r.group(2), hi):
                    got = f"{r.group(1)}..{r.group(2)}" if r else "none"
                    problems.append(f"{where} {name}: range {got}, reference {lo}..{hi} ({source})")
    # The server's match rules come from the shipped competitive cfg: check it the same way.
    cfg = ROOT / "cfg/gamemode_competitive.cfg"
    for number, line in enumerate(cfg.read_text(encoding="utf-8").splitlines(), 1):
        parts = line.split("//")[0].split()
        if parts and parts[0] in FIXED_MOVEMENT_CVARS:
            problems.append(f"cfg/gamemode_competitive.cfg:{number} {parts[0]}: "
                            "must remain absent under fixed competitive movement rules")
        if len(parts) >= 2 and parts[0] in REFERENCE:
            want = REFERENCE[parts[0]][0]
            if not same_number(parts[1].strip('"'), want):
                problems.append(f"cfg/gamemode_competitive.cfg:{number} {parts[0]}: "
                                f"{parts[1]}, reference {want}")
    for old, new in OLD_NAMES.items():
        for _, rest, where in found.get(old, []):
            if "CvarFlags::hidden" not in rest:
                problems.append(f"{where} {old}: not a reference name; keep it hidden, use {new}")
    # A cvar nothing reads (no other mention, no change callback) is fake: it lies to players.
    # The settings screen only shows and sets values; it does not count as using them.
    sources = "\n".join(p.read_text(encoding="utf-8")
                        for d in ("game", "server", "engine") for p in (ROOT / d).rglob("*.cpp")
                        if p.name != "settings_screen.cpp")
    for name, entries in found.items():
        has_callback = any("[" in rest and "](" in rest for _, rest, _ in entries)
        if name in DISPLAY_ONLY:
            continue
        if sources.count(f'"{name}"') <= len(entries) and not has_callback:
            problems.append(f"{entries[0][2]} {name}: registered but never read (fake setting)")
    for problem in problems:
        print("reference MISMATCH", problem)
    print(f"ref_cvar_audit: {len(REFERENCE)} reference cvars, {len(problems)} mismatches")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
