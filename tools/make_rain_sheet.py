#!/usr/bin/env python3
"""
Makes the pictures of the Rainy Window visualizer from photos and textures
(all CC0, from Poly Haven, kept small in assets/source/rain/; see
assets/README.md), once, as four square PNGs the app loads at start. The app
only places them; nothing is drawn from code.

    assets/rain_sky.png    512 x 512: the view through the window, out of focus
                           (a lens blur, so lights become round bokeh): a rainy
                           day over a courtyard (top half) and a city at night
                           (bottom half), each 512 x 256.
    assets/rain.png        512 x 512: the window as seen from the room, 400 x 240
                           (the screen) with the glass left clear: the day one at
                           (0, 0), the night one at (0, 256); a photo frame at
                           (404, 0), 104 x 124.
    assets/rain_glass.png  512 x 512: what stays on the glass: hundreds of tiny
                           drops, mist along the bottom and the water gathered on
                           the bottom of each pane (day at (0, 0), night at
                           (0, 256), 400 x 240 each); rain streaks seen outside
                           and wet trails in the column from x 400.
    assets/rain_drops.png  512 x 512: drops on the glass, each refracting the view
                           behind it (a drop is a little lens: it shows what is
                           around it upside down and in focus). 32 x 32 cells, 16
                           across the glass by 4 down for round drops, then 4
                           rows of running (longer) drops; day in the top half,
                           night in the bottom half. A drop is drawn from the
                           cell of the place it is in.

The layout must match the RAIN_* constants in source/visualizers.c.

    python3 tools/make_rain_sheet.py assets/source/rain assets

Needs Pillow and numpy. Everything is seeded, so it makes the same every time.
"""
import os
import sys

import numpy as np
from PIL import Image, ImageFilter

# ---- the scene (screen coordinates, 400 x 240) ------------------------------------------------

W, H = 400, 240
OPEN = (10, 12, 390, 196)       # the opening in the wall
SASH = (22, 24, 378, 196)       # the window frame's outer edge (the reveals are between the two)
PANES = ((30, 32, 196, 186), (204, 32, 370, 186))  # the glass
GLASS = (30, 32, 370, 186)      # both panes, the bar between them included
SILL_TOP, SILL_NOSE, SILL_END = 196, 220, 230
# Where the view is drawn (the app draws rain_sky's halves at this centre and size).
SKY_CX, SKY_CY, SKY_W, SKY_H = 200.0, 108.0, 440.0, 236.0
LUM = np.asarray((0.3, 0.59, 0.11), np.float32)


# ---- helpers ----------------------------------------------------------------------------------

def load(path, size=None):
    img = Image.open(path).convert("RGB")
    if size:
        img = img.resize(size, Image.LANCZOS)
    return np.asarray(img, np.float32) / 255.0


def resize(arr, size):
    return np.asarray(Image.fromarray(np.clip(arr * 255 + 0.5, 0, 255).astype(np.uint8)).resize(size, Image.LANCZOS),
                      np.float32) / 255.0


def to_image(arr):
    mode = "RGBA" if arr.shape[2] == 4 else "RGB"
    return Image.fromarray(np.clip(arr * 255 + 0.5, 0, 255).astype(np.uint8)).convert(mode)


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0, 1)
    return t * t * (3 - 2 * t)


def gauss(arr, radius):
    """Gaussian blur (radius = sigma) of a float image (h, w, c) or (h, w), separable, edges clamped."""
    r = int(np.ceil(radius * 3))
    k = np.exp(-0.5 * (np.arange(-r, r + 1, dtype=np.float32) / radius) ** 2)
    k /= k.sum()
    a = np.pad(arr, [(r, r), (r, r)] + [(0, 0)] * (arr.ndim - 2), mode="edge")
    a = sum(k[i] * a[i:i + arr.shape[0]] for i in range(2 * r + 1))
    return sum(k[i] * a[:, i:i + arr.shape[1]] for i in range(2 * r + 1)).astype(np.float32)


def lens_blur(rgb, radius, boost):
    """An out-of-focus photo: in linear light, the bright points made brighter, spread into discs (bokeh)."""
    lin = rgb ** 2.2
    lin = lin * (1 + boost * smoothstep(0.3, 0.9, lin @ LUM))[..., None]
    h, w = lin.shape[:2]
    p = int(radius * 2) + 2
    hh, ww = h + 2 * p, w + 2 * p
    yy, xx = np.mgrid[0:hh, 0:ww].astype(np.float32)
    yy, xx = np.minimum(yy, hh - yy), np.minimum(xx, ww - xx)  # the disc centred at (0, 0), wrapping
    disc = np.clip(radius + 0.5 - np.sqrt(xx * xx + yy * yy), 0, 1)
    k = np.fft.rfft2(disc / disc.sum())
    out = np.stack([np.fft.irfft2(np.fft.rfft2(np.pad(lin[..., c], p, mode="reflect")) * k, s=(hh, ww))[p:p + h, p:p + w]
                    for c in range(3)], -1)
    out = out / (1 + out * 0.25)  # a soft roll-off of the brightest lights
    return np.clip(out, 0, None) ** (1 / 2.2)


def sample(img, x, y):
    """Bilinear sample of img (h, w, c) at float pixel coordinates, clamped at the edges."""
    h, w = img.shape[:2]
    x = np.clip(x, 0, w - 1.001)
    y = np.clip(y, 0, h - 1.001)
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
    tx, ty = (x - x0)[..., None], (y - y0)[..., None]
    a = img[y0, x0] * (1 - tx) + img[y0, x0 + 1] * tx
    b = img[y0 + 1, x0] * (1 - tx) + img[y0 + 1, x0 + 1] * tx
    return a * (1 - ty) + b * ty


def view_at(view, sx, sy):
    """The view (a 2:1 picture) at screen coordinates, as the app places it."""
    h, w = view.shape[:2]
    u = (sx - (SKY_CX - SKY_W / 2)) / SKY_W * w
    v = (sy - (SKY_CY - SKY_H / 2)) / SKY_H * h
    return sample(view, u, v)


def value_noise(w, h, cells, seed):
    rng = np.random.default_rng(seed)
    gx, gy = cells, max(1, int(cells * h / w))
    grid = rng.random((gy + 2, gx + 2))
    ys, xs = np.mgrid[0:h, 0:w].astype(np.float32)
    fx, fy = xs / w * gx, ys / h * gy
    x0, y0 = np.floor(fx).astype(int), np.floor(fy).astype(int)
    tx, ty = fx - x0, fy - y0
    tx, ty = tx * tx * (3 - 2 * tx), ty * ty * (3 - 2 * ty)
    a = grid[y0, x0] * (1 - tx) + grid[y0, x0 + 1] * tx
    b = grid[y0 + 1, x0] * (1 - tx) + grid[y0 + 1, x0 + 1] * tx
    return a * (1 - ty) + b * ty


# ---- the view outside -------------------------------------------------------------------------

def grade_night(rgb):
    """The city at night, darker and bluer, the lights kept bright and saturated."""
    lum = rgb @ LUM
    grey = lum[..., None]
    rgb = np.clip(grey + (rgb - grey) * 1.35, 0, 1)
    dark = rgb ** 1.6 * 0.8
    navy = np.asarray((0.035, 0.05, 0.12), np.float32)
    return np.clip(dark + navy * (1 - smoothstep(0.1, 0.6, lum))[..., None], 0, 1)


def grade_day(rgb):
    """A rainy day: washed out, cool and hazy (more haze further away, higher up)."""
    lum = rgb @ LUM
    grey = lum[..., None]
    rgb = grey + (rgb - grey) * 0.55
    haze = np.asarray((0.74, 0.78, 0.83), np.float32)
    depth = np.linspace(0.42, 0.22, rgb.shape[0], dtype=np.float32)[:, None, None]
    return np.clip(rgb * 0.92 * (1 - depth) + haze * depth, 0, 1)


# ---- drops ------------------------------------------------------------------------------------

def drop_pixels(nx, ny, d, sx, sy, reach, sharp, night):
    """A drop's pixels: it shows the view around it upside down (a lens), with a dark rim where the light bends away,
    a bright crescent at the bottom and a highlight at the top left."""
    bend = 1.0 + 1.6 * d * d
    col = view_at(sharp, sx - nx * reach * bend, sy - ny * reach * bend * 0.8)
    col = col * (1.55 if night else 1.04) + (0.04 if night else 0.05)
    rim = smoothstep(0.72, 1.0, d) * (0.65 + 0.35 * smoothstep(-0.2, -0.9, ny))
    col = col * (1 - rim[..., None] * (0.75 if night else 0.6))
    crescent = smoothstep(0.55, 0.9, d) * smoothstep(0.25, 0.85, ny) * (d < 0.97)
    col = col + crescent[..., None] * (0.25 if night else 0.35)
    hl = np.exp(-(((nx + 0.32) / 0.16) ** 2 + ((ny + 0.40) / 0.11) ** 2))
    col = col + hl[..., None] * (0.75 if night else 0.8)
    alpha = np.clip((1.0 - d) * 6.0, 0, 1) * 0.96
    return np.clip(col, 0, 1), alpha


def drop_cell(cx, cy, long_one, sharp, night, seed, size=32):
    s = size * 4
    ys, xs = np.mgrid[0:s, 0:s].astype(np.float32)
    rng = np.random.default_rng(seed)
    c = s / 2
    if long_one:  # a running drop: narrower at the top, round at the bottom
        ny = (ys - c - s * 0.04) / (s * 0.44)
        rx = s * 0.33 * (0.78 + 0.22 * np.clip(ny + 0.6, 0, 1))
        nx = (xs - c) / rx
    else:
        wob = 1 + 0.04 * np.sin(np.arctan2(ys - c, xs - c) * 3 + rng.random() * 6)
        nx = (xs - c) / (s * 0.40 * wob)
        ny = (ys - c - s * 0.02) / (s * 0.40 * wob)
    d = np.sqrt(nx * nx + ny * ny)
    # A drop shown some 14 pixels across sees about 50 pixels of the view around it.
    col, alpha = drop_pixels(nx, ny, d, cx, cy, 38.0 if night else 24.0, sharp, night)
    return to_image(np.dstack([col, alpha])).resize((size, size), Image.LANCZOS)


def drops_sheet(sharp_day, sharp_night):
    sheet = Image.new("RGBA", (512, 512), (0, 0, 0, 0))
    gx0, gy0, gx1, gy1 = GLASS
    for half, (sharp, night) in enumerate(((sharp_day, False), (sharp_night, True))):
        for row in range(8):
            for col in range(16):
                cx = gx0 + (col + 0.5) * (gx1 - gx0) / 16
                cy = gy0 + ((row % 4) + 0.5) * (gy1 - gy0) / 4
                cell = drop_cell(cx, cy, row >= 4, sharp, night, half * 1000 + row * 16 + col)
                sheet.alpha_composite(cell, (col * 32, half * 256 + row * 32))
    return sheet


def glass_layer(sharp, night, seed):
    """What stays on the glass: tiny drops, mist along the bottom and the water gathered there (400 x 240, RGBA)."""
    k = 2  # made at twice the size, then shrunk
    out = np.zeros((H * k, W * k, 4), np.float32)
    rng = np.random.default_rng(seed)

    def put(x, y, r, stretch=1.0, reach=None):
        x0, x1 = max(int((x - r - 1) * k), 0), int((x + r + 1) * k) + 1
        y0, y1 = max(int((y - r * stretch - 1) * k), 0), int((y + r * stretch + 1) * k) + 1
        py, px = np.mgrid[y0:y1, x0:x1].astype(np.float32) / k
        nx, ny = (px - x) / r, (py - y) / (r * stretch)
        d = np.sqrt(nx * nx + ny * ny)
        col, alpha = drop_pixels(nx, ny, d, x, y, reach or r * (4.0 if night else 2.6), sharp, night)
        a_old = out[y0:y1, x0:x1, 3]
        a = alpha + a_old * (1 - alpha)
        out[y0:y1, x0:x1, :3] = (col * alpha[..., None] + out[y0:y1, x0:x1, :3] * (a_old * (1 - alpha))[..., None]) \
            / np.maximum(a, 1e-4)[..., None]
        out[y0:y1, x0:x1, 3] = a

    for (px0, py0, px1, py1) in PANES:
        area = (px1 - px0) * (py1 - py0)
        for _ in range(int(area * 0.035)):  # mist: very fine drops everywhere, more towards the bottom
            x = px0 + 2 + rng.random() * (px1 - px0 - 4)
            y = py0 + 2 + (1 - rng.random() ** 1.6) * (py1 - py0 - 4)
            put(x, y, 0.45 + rng.random() ** 3 * 1.1)
        for _ in range(int(area * 0.0035)):  # small drops
            x = px0 + 4 + rng.random() * (px1 - px0 - 8)
            y = py0 + 4 + rng.random() * (py1 - py0 - 10)
            put(x, y, 1.4 + rng.random() ** 2 * 1.8)
        x = px0 + 1.0
        while x < px1 - 1:  # water gathered along the bottom: beads sitting on the frame, merged into a line
            r = 1.2 + rng.random() ** 2 * 2.6
            if x + 2 * r < px1:
                put(x + r, py1 - r * 0.8 + 0.6, r, 0.8, r * 3.0)
            x += r * (1.1 + rng.random() * 0.9)
    arr = np.asarray(to_image(out).resize((W, H), Image.LANCZOS), np.float32) / 255.0
    # Condensation along the bottom of the panes (and a little round the edges), under the drops.
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    noise = value_noise(W, H, 24, seed + 5) * 0.6 + value_noise(W, H, 60, seed + 6) * 0.4
    fog = np.zeros((H, W), np.float32)
    for (px0, py0, px1, py1) in PANES:
        inside = (xx >= px0) & (xx < px1) & (yy >= py0) & (yy < py1)
        edge = np.minimum(np.minimum(xx - px0, px1 - 1 - xx), yy - py0)
        f = smoothstep(py1 - 22, py1 - 2, yy) * (0.5 + 0.5 * noise) + (1 - smoothstep(0, 10, edge)) * 0.25
        fog = np.where(inside, np.maximum(fog, f), fog)
    fog_col = np.asarray((0.55, 0.62, 0.78) if night else (0.94, 0.95, 0.97), np.float32)
    fog_a = fog * (0.28 if night else 0.55)
    a = arr[..., 3]
    res = np.zeros_like(arr)
    res[..., 3] = a + fog_a * (1 - a)
    res[..., :3] = (arr[..., :3] * a[..., None] + fog_col * (fog_a * (1 - a))[..., None]) \
        / np.maximum(res[..., 3], 1e-4)[..., None]
    return res


def streak(w, h):
    """A falling raindrop outside, drawn out into a streak by its speed (white; tinted when drawn)."""
    s = 4
    ys, xs = np.mgrid[0:h * s, 0:w * s].astype(np.float32)
    t = ys / (h * s)
    core = np.exp(-((xs - w * s / 2) / (w * s * 0.14)) ** 2)
    out = np.ones((h * s, w * s, 4), np.float32)
    out[..., 3] = np.clip(core * np.sin(np.pi * t) ** 0.8 * (0.3 + 0.7 * t), 0, 1) * 0.8
    return to_image(out).resize((w, h), Image.LANCZOS)


def trail(w, h, seed):
    """Where a drop ran: a wavering line wiped through the mist, its edges catching the light (white)."""
    s = 4
    ys, xs = np.mgrid[0:h * s, 0:w * s].astype(np.float32)
    wander = (value_noise(1, h * s, 5, seed)[:, 0] - 0.5) * w * s * 0.25
    d = np.abs(xs - (w * s / 2 + wander[:, None])) / (w * s * 0.28)
    a = np.exp(-((d - 0.85) / 0.18) ** 2) * 0.7 + np.clip(1 - d, 0, 1) * 0.18
    a *= smoothstep(0, h * s * 0.25, ys)  # fading out towards its top
    out = np.ones((h * s, w * s, 4), np.float32)
    out[..., 3] = np.clip(a, 0, 1)
    return to_image(out).resize((w, h), Image.LANCZOS)


# ---- the window -------------------------------------------------------------------------------

def rect_dist(xs, ys, rect):
    x0, y0, x1, y1 = rect
    dx = np.maximum(np.maximum(x0 - xs, 0), xs - x1)
    dy = np.maximum(np.maximum(y0 - ys, 0), ys - y1)
    return np.sqrt(dx * dx + dy * dy)


def window(paint, oak, blurred_view, night):
    """The window seen from the room: the wall, the reveals going in to the frame, the painted frame round the glass,
    and an oak sill with the light from outside and a blurred reflection of the view on it."""
    k = 2
    h, w = H * k, W * k
    ys, xs = np.mgrid[0:h, 0:w].astype(np.float32) / k
    out = np.zeros((h, w, 4), np.float32)
    glass = np.zeros((h, w), bool)
    for p in PANES:
        glass |= (xs >= p[0]) & (xs < p[2]) & (ys >= p[1]) & (ys < p[3])
    d_glass = np.minimum(rect_dist(xs, ys, (PANES[0][0], PANES[0][1], PANES[0][2] - 0.5, PANES[0][3] - 0.5)),
                         rect_dist(xs, ys, (PANES[1][0], PANES[1][1], PANES[1][2] - 0.5, PANES[1][3] - 0.5)))
    window_light = np.exp(-d_glass / (7.0 if night else 10.0))  # the light the window gives, strongest by the glass
    light_col = np.asarray((0.42, 0.50, 0.72) if night else (1.0, 1.0, 1.0), np.float32)
    room = 0.28 if night else 0.80

    pt = paint[:, 40:72]  # one painted plank, between the grooves
    pt = pt / pt.mean()

    def paint_tex(u, v):
        return sample(pt, (u * 3.0) % (pt.shape[1] - 1.01), (v * 3.0) % (pt.shape[0] - 1.01))

    # The wall.
    plaster = np.asarray((0.84, 0.82, 0.78), np.float32)
    noise = value_noise(w, h, 90, 3)[..., None]
    vign = smoothstep(0, 40, rect_dist(xs, ys, (OPEN[0], OPEN[1], OPEN[2], SILL_TOP)))
    shade_wall = room * (1.0 - 0.25 * vign) + (0.5 if night else 0.35) * window_light
    out[..., :3] = plaster * (0.94 + 0.06 * noise) * shade_wall[..., None] * light_col ** 0.3
    wall = ~((xs >= OPEN[0]) & (xs < OPEN[2]) & (ys >= OPEN[1]) & (ys < SILL_TOP))

    # The reveals: the wall's thickness in perspective, lighter towards the window.
    sash_box = (xs >= SASH[0]) & (xs < SASH[2]) & (ys >= SASH[1]) & (ys < SILL_TOP)
    reveal = ~wall & ~sash_box & (ys < SILL_TOP)
    side_depth = np.where(xs < 200, (xs - OPEN[0]) / (SASH[0] - OPEN[0]), (OPEN[2] - xs) / (OPEN[2] - SASH[2]))
    top_depth = (ys - OPEN[1]) / (SASH[1] - OPEN[1])
    is_top = (ys < SASH[1]) & (top_depth < np.clip(side_depth, 0, 1.0001))
    depth = np.clip(np.where(is_top, top_depth, side_depth), 0, 1)
    face = np.where(is_top, 0.78, 1.0)  # the top faces down, so it is a little darker
    tex = paint_tex(np.where(is_top, xs, ys), np.where(is_top, ys, xs))
    col_rev = plaster * (0.5 + 0.5 * tex)
    shade_rev = (room * 0.9 + (0.25 + 0.55 * depth) * (0.7 if night else 0.35)) * face
    out[..., :3] = np.where(reveal[..., None], col_rev * shade_rev[..., None] * light_col ** 0.6, out[..., :3])
    corner = np.minimum(np.minimum(xs - OPEN[0], OPEN[2] - xs), ys - OPEN[1])
    out[..., :3] += (np.exp(-(corner / 0.8) ** 2) * reveal)[..., None] * 0.10  # the wall's edge catching the light

    # The frame: a moulded profile (a rounded bead by the glass, a flat face, a chamfer outside), painted, lit from
    # the room and, on the faces turned to the glass, from outside.
    frame = sash_box & ~glass
    inner_out = np.minimum(np.minimum(xs - SASH[0], SASH[2] - xs), ys - SASH[1])
    hmap = 1.4 * smoothstep(0, 1.2, d_glass) + 2.2 * smoothstep(1.0, 3.5, d_glass) \
        - 0.6 * np.exp(-((d_glass - 5.0) / 0.8) ** 2) - 2.0 * (1 - smoothstep(0, 1.6, inner_out))
    hmap = np.where(frame, hmap, 0)
    gy, gx = np.gradient(gauss(hmap.astype(np.float32), 0.8 * k))
    nx, ny, nz = -gx * 1.8 * k, -gy * 1.8 * k, np.ones_like(hmap)
    n = np.sqrt(nx * nx + ny * ny + nz * nz)
    L = np.asarray((-0.25, -0.55, 0.8), np.float32)
    L /= np.linalg.norm(L)
    lam = np.clip((nx * L[0] + ny * L[1] + nz * L[2]) / n, 0, 1)
    Hv = np.asarray((L[0], L[1], L[2] + 1), np.float32)
    Hv /= np.linalg.norm(Hv)
    spec = np.clip((nx * Hv[0] + ny * Hv[1] + nz * Hv[2]) / n, 0, 1) ** 30
    vertical = (np.minimum(xs - SASH[0], SASH[2] - xs) < 8.5) | ((xs > 195) & (xs < 205))
    tex = paint_tex(np.where(vertical, xs, ys), np.where(vertical, ys, xs))
    base = np.asarray((0.95, 0.94, 0.91), np.float32) * tex
    shade_f = room * (0.55 + 0.55 * lam) + window_light * (0.6 if night else 0.3)
    frame_rgb = base * shade_f[..., None] * light_col ** 0.5 + spec[..., None] * (0.06 if night else 0.12)
    out[..., :3] = np.where(frame[..., None], frame_rgb, out[..., :3])

    # The sill: oak, its top seen from a little above (narrower at the back), lit and reflecting the view near the
    # window; its rounded front edge; the wall below in its shadow.
    sill = ys >= SILL_TOP
    t_top = np.clip((ys - SILL_TOP) / (SILL_NOSE - SILL_TOP), 0, 1)
    u = (xs - 200) / (0.82 + 0.18 * t_top) + 200
    v = SILL_TOP + (ys - SILL_TOP) * (1.4 - 0.4 * t_top)
    wood = sample(oak, (u * 1.4) % 510, (v * 2.2 + 40) % 510)
    if night:
        wood = wood * np.asarray((0.85, 0.8, 0.78), np.float32)
    top = sill & (ys < SILL_NOSE)
    near = smoothstep(OPEN[0] - 4, GLASS[0] + 6, xs) * smoothstep(OPEN[2] + 4, GLASS[2] - 6, xs)
    shade_top = room * (0.95 + 0.1 * t_top) + (0.85 if night else 0.35) * np.exp(-np.maximum(ys - SILL_TOP, 0) / 9.0) * near
    shade_top = shade_top * (1 - 0.35 * np.exp(-np.maximum(ys - SILL_TOP, 0) / 1.6))  # where the frame meets the sill
    top_rgb = wood * shade_top[..., None] * light_col ** 0.5
    refl = view_at(blurred_view, xs, GLASS[3] - (ys - SILL_TOP) * 2.5 - 6)
    refl_a = (0.32 if night else 0.22) * np.exp(-np.maximum(ys - SILL_TOP, 0) / 12.0) \
        * smoothstep(GLASS[0] - 6, GLASS[0] + 10, xs) * smoothstep(GLASS[2] + 6, GLASS[2] - 10, xs)
    top_rgb = top_rgb * (1 - refl_a[..., None]) + refl * refl_a[..., None] * (1.4 if night else 1.0)
    out[..., :3] = np.where(top[..., None], top_rgb, out[..., :3])
    nose = sill & (ys >= SILL_NOSE) & (ys < SILL_END)
    tn = (ys - SILL_NOSE) / (SILL_END - SILL_NOSE)
    shade_nose = room * (1.15 - 0.75 * tn) + np.exp(-((tn - 0.18) / 0.12) ** 2) * (0.25 if night else 0.3)
    out[..., :3] = np.where(nose[..., None], wood * 0.92 * shade_nose[..., None] * light_col ** 0.4, out[..., :3])
    tb = (ys - SILL_END) / (H - SILL_END)
    out[..., :3] = np.where((ys >= SILL_END)[..., None],
                            plaster * (room * (0.45 + 0.35 * tb))[..., None] * light_col ** 0.3, out[..., :3])

    # The glass: clear, with the frame's soft shadow round its edges.
    inner = np.full((h, w), 99.0, np.float32)
    for p in PANES:
        e = np.minimum(np.minimum(xs - p[0], p[2] - xs), np.minimum(ys - p[1], p[3] - ys))
        inner = np.where((xs >= p[0]) & (xs < p[2]) & (ys >= p[1]) & (ys < p[3]), e, inner)
    out[..., 3] = np.where(glass, np.exp(-inner / 2.5) * (0.45 if night else 0.28), 1.0)
    out[..., :3] = np.where(glass[..., None], 0.0, out[..., :3])
    return to_image(np.clip(out, 0, 1)).resize((W, H), Image.LANCZOS)


def photo(w, h):
    """An instant photo's white frame with a soft shadow; the cover goes in its square window (10, 10, 84 x 84)."""
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    sh = np.zeros((h, w, 4), np.float32)
    sh[6:h - 2, 6:w - 2, 3] = 110
    out.alpha_composite(Image.fromarray(sh.astype(np.uint8)).filter(ImageFilter.GaussianBlur(3)))
    paper = np.zeros((h - 8, w - 8, 4), np.float32)
    grain = value_noise(w - 8, h - 8, 20, 3)
    paper[..., :3] = np.asarray((250, 248, 242), np.float32)[None, None, :] * (0.97 + grain[..., None] * 0.04)
    paper[..., 3] = 255
    paper[8:92, 8:92, :3] = (40, 40, 44)
    out.alpha_composite(Image.fromarray(np.clip(paper, 0, 255).astype(np.uint8)), (2, 2))
    return out


def main():
    src, dst = sys.argv[1], sys.argv[2]
    day = grade_day(load(os.path.join(src, "day_courtyard.jpg"), (1024, 512)))
    night = grade_night(load(os.path.join(src, "night_city.jpg"), (1024, 512)))
    paint = load(os.path.join(src, "white_paint.jpg"))
    oak = load(os.path.join(src, "oak.jpg"))

    # What the drops see: nearly sharp. What is seen through the glass: well out of focus.
    sharp_day, sharp_night = gauss(day, 1.2), gauss(night, 1.2)
    blur_day = lens_blur(resize(day, (512, 256)), 5.0, 1.5)
    blur_night = lens_blur(resize(night, (512, 256)), 7.0, 7.0)
    sky = np.zeros((512, 512, 3), np.float32)
    sky[:256], sky[256:] = blur_day, blur_night
    to_image(sky).save(os.path.join(dst, "rain_sky.png"), optimize=True)

    sheet = Image.new("RGBA", (512, 512), (0, 0, 0, 0))
    sheet.alpha_composite(window(paint, oak, blur_day, False), (0, 0))
    sheet.alpha_composite(window(paint, oak, blur_night, True), (0, 256))
    sheet.alpha_composite(photo(104, 124), (404, 0))
    sheet.save(os.path.join(dst, "rain.png"), optimize=True)

    layer = Image.new("RGBA", (512, 512), (0, 0, 0, 0))
    for half, (sharp, is_night) in enumerate(((sharp_day, False), (sharp_night, True))):
        layer.alpha_composite(to_image(glass_layer(sharp, is_night, 30 + half)), (0, half * 256))
    layer.alpha_composite(streak(8, 64), (404, 0))
    layer.alpha_composite(streak(8, 48), (412, 0))
    layer.alpha_composite(trail(16, 96, 41), (424, 0))
    layer.alpha_composite(trail(16, 96, 42), (440, 0))
    layer.save(os.path.join(dst, "rain_glass.png"), optimize=True)

    drops_sheet(sharp_day, sharp_night).save(os.path.join(dst, "rain_drops.png"), optimize=True)


if __name__ == "__main__":
    main()
