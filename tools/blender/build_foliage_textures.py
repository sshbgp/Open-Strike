# Composites alpha-cutout foliage layers for the engine's texture array (512 px RGBA PNG):
#   foliage.png  broadleaf clump  (from ambientCG LeafSet024, CC0)
#   conifer.png  pine branch mass (from ambientCG LeafSet019, CC0)
#   grass_blades.png  procedural grass tufts
# Source sets are downloaded to SRC (see THIRD_PARTY_ASSETS.md); run through blender_bridge.py.
import bpy, math, random, os
import numpy as np

ROOT = r"\\wsl.localhost\Debian\home\siR\open-strike"
SRC = r"\\wsl.localhost\Debian\tmp\claude-1000\s\207960521374\scratchpad\acg"
OUT = os.path.join(ROOT, "assets", "materials")
N = 512
rng = random.Random(3)


def load(path):
    img = bpy.data.images.load(path, check_existing=False)
    w, h = img.size
    px = np.array(img.pixels[:], dtype=np.float32).reshape(h, w, 4)
    bpy.data.images.remove(img)
    return px


def save(arr, name):
    img = bpy.data.images.new(name, N, N, alpha=True)
    img.pixels[:] = arr.astype(np.float32).ravel()
    img.filepath_raw = os.path.join(OUT, name + ".png")
    img.file_format = "PNG"
    img.save()
    bpy.data.images.remove(img)


def stamp(dst, src_rgb, src_a, rect, center, scale, angle, tint=(1, 1, 1)):
    """Rotate/scale a source rect onto dst (premultiplied 'over'), nearest sampling."""
    x0, y0, x1, y1 = rect
    sw, sh = x1 - x0, y1 - y0
    half = int(max(sw, sh) * scale * 0.75) + 2
    cx, cy = center
    ys, xs = np.mgrid[-half:half, -half:half]
    c, s = math.cos(-angle), math.sin(-angle)
    u = (c * xs - s * ys) / scale + sw / 2
    v = (s * xs + c * ys) / scale + sh / 2
    inside = (u >= 0) & (u < sw - 1) & (v >= 0) & (v < sh - 1)
    ui = np.clip(u.astype(int) + x0, 0, src_a.shape[1] - 1)
    vi = np.clip(v.astype(int) + y0, 0, src_a.shape[0] - 1)
    a = np.where(inside, src_a[vi, ui], 0.0)
    rgb = src_rgb[vi, ui] * np.array(tint, dtype=np.float32)
    dx = (xs + cx).astype(int)
    dy = (ys + cy).astype(int)
    ok = (dx >= 0) & (dx < N) & (dy >= 0) & (dy < N) & (a > 0.02)
    dx, dy, a, rgb = dx[ok], dy[ok], a[ok][:, None], rgb[ok]
    dst[dy, dx, :3] = dst[dy, dx, :3] * (1 - a) + rgb * a
    dst[dy, dx, 3] = np.maximum(dst[dy, dx, 3], a[:, 0])


def build_broadleaf():
    col = load(os.path.join(SRC, "LeafSet024", "LeafSet024_1K-PNG_Color.png"))[..., :3]
    opa = load(os.path.join(SRC, "LeafSet024", "LeafSet024_1K-PNG_Opacity.png"))[..., 0]
    size = col.shape[0]
    cell = size // 3
    rects = [(i * cell, j * cell, (i + 1) * cell, (j + 1) * cell) for i in range(3) for j in range(3)]
    dst = np.zeros((N, N, 4), np.float32)
    dst[..., :3] = (0.12, 0.2, 0.08)
    for k in range(420):
        # Dense in the middle, ragged towards the edge of the card (silhouette reads as a clump).
        r = (rng.random() ** 0.7) * N * 0.46
        a = rng.uniform(0, 2 * math.pi)
        center = (N / 2 + math.cos(a) * r, N / 2 + math.sin(a) * r)
        shade = rng.uniform(0.55, 1.05) * (1.0 - 0.35 * (r / (N * 0.46)) * rng.random())
        stamp(dst, col, opa, rng.choice(rects), center, rng.uniform(0.17, 0.26), rng.uniform(0, 2 * math.pi),
              (shade * 0.95, shade, shade * 0.85))
    return dst


def build_conifer():
    col = load(os.path.join(SRC, "LeafSet019", "LeafSet019_1K-PNG_Color.png"))[..., :3]
    opa = load(os.path.join(SRC, "LeafSet019", "LeafSet019_1K-PNG_Opacity.png"))[..., 0]
    h = col.shape[0]
    rects = [(320, 120, 700, 330), (160, 330, 860, 620), (120, 620, 900, 920)]
    dst = np.zeros((N, N, 4), np.float32)
    dst[..., :3] = (0.08, 0.14, 0.08)
    # Branch "tier" card: sprigs fan out from the top-centre and droop (image top = card top).
    for k in range(160):
        a = rng.uniform(-math.pi * 0.95, -math.pi * 0.05)
        r = rng.uniform(0.05, 0.42) * N
        center = (N / 2 + math.cos(a) * r, N * 0.15 - math.sin(a) * r * 0.85)
        shade = rng.uniform(0.55, 1.0)
        stamp(dst, col, opa, rng.choice(rects), center, rng.uniform(0.28, 0.42), -a + rng.uniform(-0.3, 0.3),
              (shade * 0.9, shade, shade * 0.9))
    return dst


def build_grass():
    dst = np.zeros((N, N, 4), np.float32)
    ys, xs = np.mgrid[0:N, 0:N]
    for k in range(260):
        base_x = rng.gauss(N / 2, N * 0.18)
        height = rng.uniform(0.45, 0.98) * N
        lean = rng.uniform(-0.35, 0.35)
        width = rng.uniform(3.0, 7.0)
        dry = rng.random()
        color = np.array((0.32 + 0.35 * dry, 0.45 + 0.15 * dry, 0.12 + 0.1 * dry), np.float32) * rng.uniform(0.7, 1.1)
        t = np.clip((N - 1 - ys) / height, 0, 1)            # 0 at the bottom, 1 at the tip
        centre = base_x + lean * (N - 1 - ys) * t * 0.9
        mask = (np.abs(xs - centre) < width * (1 - t) + 0.6) & ((N - 1 - ys) < height)
        shade = (0.55 + 0.45 * t)[..., None]
        dst[mask, :3] = (color * shade[mask])
        dst[mask, 3] = 1.0
    return dst


for name, fn in (("foliage", build_broadleaf), ("conifer", build_conifer), ("grass_blades", build_grass)):
    arr = fn()
    if name != "grass_blades":
        arr = arr[::-1]  # numpy rows run bottom-up in Blender pixels; keep "top of card" at top
    save(arr, name)
result = {"ok": True}
