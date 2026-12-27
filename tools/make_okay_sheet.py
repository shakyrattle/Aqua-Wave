#!/usr/bin/env python3
"""
Makes the picture of the Okay Hey visualizer, assets/okay.png (512 x 512), from
two CC0 concrete textures (Poly Haven, in assets/source/okay/). Every piece is
white, with its shape in the transparency, so the app tints it: light marks on
black in Dark, dark marks on white in Light.

    (0, 0)     400 x 240  grunge: smudges, stains and dust over the screen
    (400, 0)   4 splatters of paint, 56 x 56: (400, 0), (456, 0), (400, 56), (456, 56)
    (400, 112) 112 x 128  scratches and specks (film dust)
    (0, 256)   4 brush strokes, 256 x 64: (0, 256), (256, 256), (0, 320), (256, 320)
    (0, 384)   128 x 128  a dry brush dab
    (128, 384) 128 x 128  grain, tiling

The layout must match the OKAY_* constants in source/visualizers.c.

    python3 tools/make_okay_sheet.py assets/source/okay assets/okay.png

Needs Pillow and numpy. Seeded: it makes the same picture every time.
"""
import os
import sys

import numpy as np
from PIL import Image


def load(path, size):
    return np.asarray(Image.open(path).convert("L").resize(size, Image.LANCZOS), np.float32) / 255.0


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0, 1)
    return t * t * (3 - 2 * t)


def value_noise(w, h, cx, cy, seed):
    """Smooth noise with cx cells across and cy down."""
    rng = np.random.default_rng(seed)
    grid = rng.random((cy + 2, cx + 2))
    ys, xs = np.mgrid[0:h, 0:w].astype(np.float32)
    fx, fy = xs / w * cx, ys / h * cy
    x0, y0 = np.floor(fx).astype(int), np.floor(fy).astype(int)
    tx, ty = fx - x0, fy - y0
    tx, ty = tx * tx * (3 - 2 * tx), ty * ty * (3 - 2 * ty)
    a = grid[y0, x0] * (1 - tx) + grid[y0, x0 + 1] * tx
    b = grid[y0 + 1, x0] * (1 - tx) + grid[y0 + 1, x0 + 1] * tx
    return a * (1 - ty) + b * ty


def white(alpha):
    out = np.ones(alpha.shape + (4,), np.float32)
    out[..., 3] = np.clip(alpha, 0, 1)
    return Image.fromarray((out * 255 + 0.5).astype(np.uint8))


def shrink(alpha, size):
    return white(alpha).resize(size, Image.LANCZOS)


def grunge(src):
    """Dark smudges of one texture and the streaks and specks of another, as how much mark there is."""
    smudge = load(os.path.join(src, "painted_concrete.jpg"), (400, 240))
    streak = load(os.path.join(src, "concrete_wall.jpg"), (400, 240))
    # Where the walls are dark becomes a mark; stretched so most of it is clear.
    smudge = (smudge - smudge.mean()) / smudge.std()
    streak = (streak - streak.mean()) / streak.std()
    a = smoothstep(-0.6, -2.2, smudge) * 0.7 + smoothstep(-1.0, -2.6, streak) * 0.6 + smoothstep(1.2, 2.8, streak) * 0.25
    ys, xs = np.mgrid[0:240, 0:400].astype(np.float32)
    vign = np.sqrt(((xs - 200) / 200) ** 2 + ((ys - 120) / 120) ** 2)
    a = a * (0.6 + 0.4 * smoothstep(0.3, 1.2, vign)) + smoothstep(0.8, 1.5, vign) * 0.3
    return white(np.clip(a, 0, 1))


def stroke(w, h, seed):
    """A dry brush stroke from left to right: a ragged edge, bristle streaks, breaking up at its end."""
    s = 2
    W, H = w * s, h * s
    rng = np.random.default_rng(seed)
    ys, xs = np.mgrid[0:H, 0:W].astype(np.float32)
    t = xs / W
    bend = (rng.random() - 0.5) * H * 0.25
    centre = H / 2 + bend * np.sin(t * np.pi) + (rng.random() - 0.5) * H * 0.1 * t
    half = H * 0.36 * (np.sqrt(smoothstep(0.0, 0.1, t)) * (1 - 0.3 * t)) * (0.85 + 0.3 * value_noise(W, 1, 12, 1, seed)[0])
    edge = (value_noise(W, H, 26, 3, seed + 1) - 0.5) * H * 0.08
    inside = np.abs(ys - centre) < half + edge
    bristles = value_noise(W, H, 3, 90, seed + 2)  # streaks along the stroke
    dry = smoothstep(0.55, 1.0, t) * 0.9 + 0.1
    a = inside * (bristles > dry * 0.65) * (0.75 + 0.25 * bristles)
    a = a * (1 - smoothstep(0.92, 1.0, t))
    return shrink(a, (w, h))


def splatter(size, seed):
    """A splash of paint: a blob, drops thrown out round it and a few streaks."""
    s = 3
    S = size * s
    rng = np.random.default_rng(seed)
    ys, xs = np.mgrid[0:S, 0:S].astype(np.float32)
    c = S / 2
    ang = np.arctan2(ys - c, xs - c)
    r = np.sqrt((xs - c) ** 2 + (ys - c) ** 2)
    wob = 1 + 0.35 * np.sin(ang * rng.integers(5, 9) + rng.random() * 6) * value_noise(S, S, 8, 8, seed)
    a = (r < S * 0.17 * wob).astype(np.float32)
    for _ in range(rng.integers(14, 24)):  # drops
        th = rng.random() * 2 * np.pi
        dist = S * (0.2 + rng.random() * 0.26)
        dr = S * (0.008 + rng.random() ** 2 * 0.035)
        dx, dy = c + np.cos(th) * dist, c + np.sin(th) * dist
        a = np.maximum(a, (np.sqrt((xs - dx) ** 2 + (ys - dy) ** 2) < dr).astype(np.float32))
    for _ in range(rng.integers(3, 6)):  # streaks thrown out
        th = rng.random() * 2 * np.pi
        along = (xs - c) * np.cos(th) + (ys - c) * np.sin(th)
        across = -(xs - c) * np.sin(th) + (ys - c) * np.cos(th)
        length = S * (0.25 + rng.random() * 0.2)
        width = S * 0.02 * (1 - along / length)
        a = np.maximum(a, ((along > 0) & (along < length) & (np.abs(across) < width)).astype(np.float32))
    return shrink(a, (size, size))


def scratches(w, h, seed):
    """Film dust: thin vertical scratches and specks."""
    s = 2
    W, H = w * s, h * s
    rng = np.random.default_rng(seed)
    ys, xs = np.mgrid[0:H, 0:W].astype(np.float32)
    a = np.zeros((H, W), np.float32)
    for _ in range(5):
        x = rng.random() * W
        wob = (value_noise(1, H, 1, 4, int(rng.integers(1000)))[:, 0] - 0.5) * 6
        a = np.maximum(a, np.exp(-((xs - x - wob[:, None]) / 1.2) ** 2) * (0.4 + 0.6 * rng.random())
                       * smoothstep(0, 0.2, value_noise(W, H, 1, 6, int(rng.integers(1000)))))
    for _ in range(60):
        x, y, r = rng.random() * W, rng.random() * H, 0.8 + rng.random() ** 3 * 4
        a = np.maximum(a, (np.sqrt((xs - x) ** 2 + (ys - y) ** 2) < r) * (0.5 + 0.5 * rng.random()))
    return shrink(a, (w, h))


def dab(size, seed):
    """A round, dry dab of the brush."""
    s = 2
    S = size * s
    ys, xs = np.mgrid[0:S, 0:S].astype(np.float32)
    r = np.sqrt((xs - S / 2) ** 2 + (ys - S / 2) ** 2) / (S / 2)
    n = value_noise(S, S, 14, 14, seed)
    bristles = value_noise(S, S, 4, 70, seed + 1)
    a = (r < 0.8 + (n - 0.5) * 0.3) * (bristles > 0.25 + 0.5 * smoothstep(0.4, 0.9, r))
    return shrink(a.astype(np.float32), (size, size))


def grain(size, seed):
    rng = np.random.default_rng(seed)
    a = (rng.random((size, size)) ** 6) * 0.9
    return white(a.astype(np.float32))


def main():
    src, out = sys.argv[1], sys.argv[2]
    sheet = Image.new("RGBA", (512, 512), (255, 255, 255, 0))
    sheet.alpha_composite(grunge(src), (0, 0))
    for i in range(4):
        sheet.alpha_composite(splatter(56, 10 + i), (400 + (i % 2) * 56, (i // 2) * 56))
    sheet.alpha_composite(scratches(112, 128, 20), (400, 112))
    for i in range(4):
        sheet.alpha_composite(stroke(256, 64, 30 + i), ((i % 2) * 256, 256 + (i // 2) * 64))
    sheet.alpha_composite(dab(128, 40), (0, 384))
    sheet.alpha_composite(grain(128, 50), (128, 384))
    sheet.save(out, optimize=True)


if __name__ == "__main__":
    main()
