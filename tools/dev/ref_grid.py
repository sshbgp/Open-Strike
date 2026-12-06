#!/usr/bin/env python3
"""Measuring grid over a reference photo, for writing a weapon trace (assets/source/weapons/<id>.json).

  ref_grid.py <photo> <out_dir> [--crop x0 y0 x1 y1]
Writes <out_dir>/grid_<n>.png: ~1050 px wide tiles with a 50 px grid labelled in the photo's own
native pixels, so coordinates read off a tile go straight into the JSON (same pixel space as
'ref_image').
"""
import argparse
import os

from PIL import Image, ImageDraw


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("photo")
    ap.add_argument("out_dir")
    ap.add_argument("--crop", type=int, nargs=4)
    a = ap.parse_args()
    im = Image.open(a.photo).convert("RGB")
    if a.crop:
        im = im.crop(a.crop)
    os.makedirs(a.out_dir, exist_ok=True)
    step, tile = 1000, 1050
    for i, x0 in enumerate(range(0, im.width, step)):
        c = im.crop((x0, 0, min(x0 + tile, im.width), im.height))
        d = ImageDraw.Draw(c)
        for x in range(0, c.width, 50):
            d.line([(x, 0), (x, c.height)], fill=(255, 0, 0) if (x + x0) % 200 == 0 else (255, 180, 180))
            if (x + x0) % 200 == 0:
                d.text((x + 2, 2), str(x + x0), fill="red")
        for y in range(0, c.height, 50):
            d.line([(0, y), (c.width, y)], fill=(255, 0, 0) if y % 200 == 0 else (255, 180, 180))
            d.text((2, y + 2), str(y), fill="blue")
        out = os.path.join(a.out_dir, f"grid_{i}.png")
        c.save(out)
        print(out)


if __name__ == "__main__":
    main()
