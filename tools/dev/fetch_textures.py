#!/usr/bin/env python3
"""Mirror the CC0 texture libraries from Poly Haven and AmbientCG into assets/textures/library/.

Usage: fetch_textures.py [--source polyhaven|ambientcg|all] [--res 2k] [--limit N]
Skips sets already on disk, so it can be re-run to resume. Writes manifest.json per set.
Both libraries are CC0: https://polyhaven.com/license , https://docs.ambientcg.com/license/
"""
import argparse
import json
import os
import shutil
import sys
import tempfile
import urllib.request
import zipfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "assets", "textures", "library")
UA = {"User-Agent": "open-strike-texture-fetch/1.0"}


def get_json(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=60) as r:
        return json.load(r)


def download(url, dest):
    req = urllib.request.Request(url, headers=UA)
    with urllib.request.urlopen(req, timeout=300) as r, open(dest, "wb") as f:
        shutil.copyfileobj(r, f)


def polyhaven(res, limit):
    assets = get_json("https://api.polyhaven.com/assets?t=textures")
    for n, asset_id in enumerate(sorted(assets)):
        if limit and n >= limit:
            break
        out = os.path.join(ROOT, "polyhaven", asset_id)
        if os.path.exists(os.path.join(out, "manifest.json")):
            continue
        os.makedirs(out, exist_ok=True)
        files = get_json(f"https://api.polyhaven.com/files/{asset_id}")
        urls = []
        for map_name, by_res in files.items():
            if isinstance(by_res, dict) and res in by_res and "jpg" in by_res[res]:
                urls.append((map_name, by_res[res]["jpg"]["url"]))
        for map_name, url in urls:
            download(url, os.path.join(out, os.path.basename(url)))
        meta = {"source": "polyhaven", "id": asset_id, "license": "CC0-1.0", "res": res,
                "url": f"https://polyhaven.com/a/{asset_id}", "maps": [m for m, _ in urls]}
        json.dump(meta, open(os.path.join(out, "manifest.json"), "w"), indent=1)
        print(f"polyhaven {asset_id}: {len(urls)} maps", flush=True)


def ambientcg(res, limit):
    attr = res.upper() + "-JPG"
    page = "https://ambientcg.com/api/v2/full_json?type=Material&include=downloadData&limit=100"
    seen = 0
    while page:
        data = get_json(page)
        for asset in data.get("foundAssets", []):
            if limit and seen >= limit:
                return
            seen += 1
            asset_id = asset["assetId"]
            out = os.path.join(ROOT, "ambientcg", asset_id)
            if os.path.exists(os.path.join(out, "manifest.json")):
                continue
            entries = asset["downloadFolders"]["default"]["downloadFiletypeCategories"]["zip"]["downloads"]
            match = [e for e in entries if e["attribute"] == attr]
            if not match:
                print(f"ambientcg {asset_id}: no {attr} zip, skipped", flush=True)
                continue
            os.makedirs(out, exist_ok=True)
            with tempfile.TemporaryDirectory() as tmp:
                zpath = os.path.join(tmp, "set.zip")
                download(match[0]["downloadLink"], zpath)
                with zipfile.ZipFile(zpath) as z:
                    z.extractall(out)
            meta = {"source": "ambientcg", "id": asset_id, "license": "CC0-1.0", "res": res,
                    "url": f"https://ambientcg.com/view?id={asset_id}"}
            json.dump(meta, open(os.path.join(out, "manifest.json"), "w"), indent=1)
            print(f"ambientcg {asset_id}", flush=True)
        page = data.get("nextPageHttp") if data.get("nextPageHttp") and data.get("foundAssets") else None


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--source", default="all", choices=["polyhaven", "ambientcg", "all"])
    p.add_argument("--res", default="2k", choices=["1k", "2k", "4k"])
    p.add_argument("--limit", type=int, default=0, help="stop after N sets per source (0 = all)")
    a = p.parse_args()
    if a.source in ("polyhaven", "all"):
        polyhaven(a.res, a.limit)
    if a.source in ("ambientcg", "all"):
        ambientcg(a.res.lower(), a.limit)
    return 0


if __name__ == "__main__":
    sys.exit(main())
