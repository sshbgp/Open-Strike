#!/usr/bin/env python3
"""Find side-view reference photos on Wikimedia Commons and download previews.

  commons_refs.py <weapon_id> "<search words>" [count]
Writes <scratch>/refs/<id>_<n>.jpg (1200 px wide previews) and prints title, licence, size.
Only public-domain or CC licences are kept; the photo is a modelling reference, not shipped.
"""
import json, os, sys, urllib.parse, urllib.request

UA = {"User-Agent": "OpenStrikeReferenceTool/1.0 (modelling references)"}
OUT = os.environ.get("REF_DIR", "/tmp/claude-1000/s/743409243424/scratchpad/refs")


def get(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=60) as r:
        return r.read()


def main():
    wid, words = sys.argv[1], sys.argv[2]
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 4
    q = urllib.parse.urlencode({"action": "query", "format": "json", "generator": "search",
                                "gsrsearch": f"filetype:bitmap {words}", "gsrnamespace": 6, "gsrlimit": 25,
                                "prop": "imageinfo", "iiprop": "url|size|extmetadata", "iiurlwidth": 1200})
    pages = json.loads(get("https://commons.wikimedia.org/w/api.php?" + q)).get("query", {}).get("pages", {})
    os.makedirs(OUT, exist_ok=True)
    n = 0
    for p in sorted(pages.values(), key=lambda p: p.get("index", 99)):
        ii = p["imageinfo"][0]
        lic = ii.get("extmetadata", {}).get("LicenseShortName", {}).get("value", "?")
        if not (lic.lower().startswith(("public domain", "cc", "pd"))) or ii["width"] < 900 or ii["width"] < ii["height"]:
            continue
        path = os.path.join(OUT, f"{wid}_{n}.jpg")
        with open(path, "wb") as f:
            f.write(get(ii["thumburl"]))
        print(f"{path} | {p['title']} | {lic} | {ii['width']}x{ii['height']} | {ii['descriptionurl']}")
        n += 1
        if n >= count:
            break


if __name__ == "__main__":
    main()
