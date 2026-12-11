#!/usr/bin/env python3
"""Checks a weapon trace before building, with plain-English errors (for any agent or person).

  check_weapon_spec.py <id>        exit 0 = OK, 1 = fix the listed problems first
"""
import json
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
MATS = {"metal", "steel", "wood", "bakelite", "polymer", "green", "accent", "blade"}


HOLD_SUPPORTS = {"handguard", "foregrip", "magwell", "pump", "two_hand_pistol", "one_hand"}


def check(spec, root=ROOT):
    errs = []
    for key in ("id", "reference", "scale", "origin_px", "parts"):
        if key not in spec:
            errs.append(f"missing top-level '{key}' (copy the shape of assets_src/weapons/ak47.json)")
    if errs:
        return errs
    if not isinstance(spec["reference"], str) or not spec["reference"].strip():
        errs.append("reference must identify the public source or dimensioned drawing")
    ref_image = spec.get("ref_image")
    if ref_image:
        img = os.path.join(root, ref_image)
        if not os.path.isfile(img):
            errs.append(f"ref_image not found: {ref_image} (save the photo there first)")
    sc = spec["scale"]
    if not (0.1 < sc.get("length_m", 0) < 2.0):
        errs.append("scale.length_m must be the measured reference span in METRES (e.g. 0.88)")
    overall_length = spec.get("overall_length_m")
    if overall_length is not None and (
        not isinstance(overall_length, (int, float))
        or isinstance(overall_length, bool)
        or not (0.1 < overall_length < 2.0)
    ):
        errs.append("overall_length_m must be the assembled model length in METRES (0.1-2.0)")
    if abs(sc.get("px_to", 0) - sc.get("px_from", 0)) < 200:
        errs.append("scale.px_from/px_to must be the gun's two ends in the photo, far apart")
    if spec.get("muzzle", "right") not in ("left", "right"):
        errs.append("muzzle must be 'left' or 'right' (where the barrel points in the photo)")
    hold = spec.get("hold")
    if hold is not None:  # researched real-world hold (playbook step 2b)
        if hold.get("support") not in HOLD_SUPPORTS:
            errs.append(f"hold.support must be one of {sorted(HOLD_SUPPORTS)}")
        if not hold.get("source"):
            errs.append("hold.source must name where the hold came from (manual, manufacturer, training video URL)")
        part = hold.get("part")
        if part and part not in spec["parts"]:
            errs.append(f"hold.part '{part}' is not a part of this gun")
    for name, p in spec["parts"].items():
        where = f"part '{name}'"
        if ("profile" in p) == ("tube" in p):
            errs.append(f"{where}: needs exactly one of 'profile' (polygon) or 'tube' ([x_start, x_end])")
            continue
        if p.get("mat") not in MATS:
            errs.append(f"{where}: mat '{p.get('mat')}' unknown; use one of {sorted(MATS)}")
        if "profile" in p:
            pts = p["profile"]
            if len(pts) < 3 or any(len(q) != 2 for q in pts):
                errs.append(f"{where}: profile needs 3+ [x, y] pixel points")
            if not (0.001 <= p.get("width", 0) <= 0.08):
                errs.append(f"{where}: width {p.get('width')} must be METRES (0.001-0.08), e.g. 0.03 = 30 mm")
            if p.get("round", 0) * 2 >= p.get("width", 1):
                errs.append(f"{where}: round must be under half the width")
            for c in p.get("cuts", []):
                if len(c) != 6 or c[5] not in (0, 1, -1):
                    errs.append(f"{where}: cut {c} must be [x0, y0, x1, y1, depth_m, side 0|1|-1]")
        else:
            if len(p["tube"]) != 2 or "y" not in p or not (0.002 <= p.get("diameter", 0) <= 0.1):
                errs.append(f"{where}: tube needs [x_start, x_end], 'y' (pixel row of its centre) and diameter in METRES")
    return errs


def main():
    wid = sys.argv[1]
    path = os.path.join(ROOT, "assets_src", "weapons", wid + ".json")
    try:
        spec = json.load(open(path))
    except (OSError, json.JSONDecodeError) as e:
        print(f"FAIL: cannot read {path}: {e}")
        sys.exit(1)
    errs = check(spec)
    for e in errs:
        print("FAIL:", e)
    print("OK" if not errs else f"{len(errs)} problem(s)")
    sys.exit(1 if errs else 0)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--self-test":
        good = json.load(open(os.path.join(ROOT, "assets_src/weapons/ak47.json")))
        assert check(good) == [], check(good)
        reference_only = dict(good)
        reference_only.pop("ref_image", None)
        assert check(reference_only) == [], check(reference_only)
        reference_only["reference"] = ""
        assert any("reference must identify" in e for e in check(reference_only))
        assembled = dict(good, overall_length_m=0.9)
        assert check(assembled) == [], check(assembled)
        assembled["overall_length_m"] = "0.9"
        assert any("overall_length_m must" in e for e in check(assembled))
        bad = dict(good, hold=None, parts={"x": {"profile": [[0, 0], [1, 1]], "width": 30, "mat": "gold"}})
        assert len(check(bad)) == 3, check(bad)
        assert len(check(dict(good, hold={"support": "elbow"}))) == 2  # bad support + no source
        print("self-test OK")
    else:
        main()
