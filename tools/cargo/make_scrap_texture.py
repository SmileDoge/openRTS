# The steel scrap's texture (packs/cargo/GLOBAL/TEXTURES/oRTSCargo_scrap1.ace), drawn by openRTS itself: no photograph in it.
#   python tools/cargo/make_scrap_texture.py <scrap.png>
#   openrts-ace to-ace <scrap.png> --format bc7 --out <folder>, then name it oRTSCargo_scrap1.ace
# 512 x 512 is two metres of the heap (renderer/src/cargo_shape.cpp) and repeats without a seam: cuts of plate, beams,
# channels, pipes, bars and bent strips lie one over another, each over its shadow, all positions round the square's edges.
# The same numbers give the same picture.

import sys

import numpy as np
from PIL import Image, ImageFilter

SIZE, OVER = 512, 2        # drawn twice as large, then made smaller
N = SIZE * OVER
METRE = N / 2.0
LIGHT = np.array([-0.55, -0.45, 0.70])  # from the upper left
LIGHT /= np.linalg.norm(LIGHT)
rng = np.random.default_rng(316054)

RUST = [(96, 70, 55), (108, 78, 60), (82, 62, 51), (118, 88, 68), (72, 57, 50), (102, 84, 71)]
STEEL = [(92, 90, 88), (74, 73, 74), (110, 106, 101), (60, 58, 58)]
PAINT = [(74, 84, 90), (80, 86, 72), (106, 66, 56), (110, 102, 80)]


def noise(octaves, seed):
    """Value noise, -1 to 1, that repeats over the square: `octaves` of (cells on a side, strength)."""
    r = np.random.default_rng(seed)
    total = np.zeros((N, N), np.float32)
    for cells, strength in octaves:
        grid = r.random((cells, cells)).astype(np.float32) * 2 - 1
        at = np.arange(N) * cells / N
        i = at.astype(int)
        f = at - i
        f = f * f * (3 - 2 * f)
        a, b = grid[i % cells], grid[(i + 1) % cells]
        rows = a + (b - a) * f[:, None]
        total += strength * (rows[:, i % cells] + (rows[:, (i + 1) % cells] - rows[:, i % cells]) * f[None, :])
    return total


STAINS = noise([(6, 0.5), (14, 0.3), (40, 0.2)], 1)
GRAIN = noise([(128, 0.5), (256, 0.5)], 2)
PITS = noise([(64, 0.6), (200, 0.4)], 3)


def piece(picture, kind, length, width, angle, cx, cy, colour, roll):
    """Draws one piece over what lies there, its middle at (cx, cy), pixels."""
    reach = int(np.hypot(length, width) / 2 + 30)
    ys, xs = np.mgrid[-reach:reach, -reach:reach].astype(np.float32)
    c, s = np.cos(angle), np.sin(angle)
    u, v = xs * c + ys * s, -xs * s + ys * c      # along and across
    row, col = (ys.astype(int) + int(cy)) % N, (xs.astype(int) + int(cx)) % N
    wobble = PITS[row, col]
    bend = roll * (u / max(length, 1)) ** 2 * width if kind in ("strip", "bar") else 0.0
    v = v - bend
    half_u, half_v = length / 2 + wobble * 3, width / 2 + (wobble * 2 if kind == "plate" else 0)
    if kind == "plate":                           # torch-cut corners
        half_u = half_u - np.maximum(0, v * np.sign(roll) - width * 0.15) * abs(roll) * 2
    inside = (np.abs(u) < half_u) & (np.abs(v) < half_v)
    # Its shadow, to the lower right, soft.
    away = np.maximum(np.abs(u - 4 * c - 5 * s) - half_u, np.abs(v + 4 * s - 5 * c) - half_v)
    dark = np.clip(1 - away / 16, 0, 1) * 0.62
    picture[row, col] *= (1 - dark)[..., None]
    # The slope of its face across (t, -1 to 1) and along.
    t = np.clip(v / max(width / 2, 1), -1, 1)
    across = np.zeros_like(t)
    shade = np.ones_like(t)
    if kind == "pipe":
        across = t * 0.95
    elif kind == "bar":
        across = t * 0.8 + 0.25 * np.sin(u / 5.0)
    elif kind == "beam":                          # two flanges, the web deeper
        deep = np.abs(t) < 0.72
        shade = np.where(deep, 0.62, 1.0)
        shade = np.where((t > -0.72) & (t < -0.50), 0.38, shade)   # the flange's shadow on the web
    elif kind == "channel":
        shade = np.where(t < -0.6, 1.08, np.where(t < -0.3, 0.45, 0.82))
    elif kind == "strip":
        across = 0.5 * np.sin(u / max(length, 1) * 6 + roll * 9)
    else:
        across = np.full_like(t, roll * 0.5)
    along = np.full_like(t, 0.25 * np.cos(roll * 20))
    nx, ny = across * -s + along * c, across * c + along * s
    nz = np.sqrt(np.clip(1 - nx * nx - ny * ny, 0.05, 1))
    lit = 0.38 + 0.85 * np.clip(nx * LIGHT[0] + ny * LIGHT[1] + nz * LIGHT[2], 0, 1)
    edge = np.minimum(half_u - np.abs(u), half_v - np.abs(v))
    lit = lit + np.where(edge < 3, np.where(u * (LIGHT[0] * c + LIGHT[1] * s) + v * (-LIGHT[0] * s + LIGHT[1] * c) > 0, 0.16, -0.16), 0)
    if kind in ("pipe", "beam") and roll > 0:     # a cut end, dark
        lit = np.where(u > half_u - 14, lit * 0.45, lit)
    surface = np.asarray(colour, np.float32)[None, None, :] * (1 + 0.16 * GRAIN[row, col] + 0.10 * wobble)[..., None]
    rusty = np.clip((STAINS[row, col] + 0.25 * wobble) * 2.2 + 0.25, 0, 1)[..., None]
    surface = surface * (1 - 0.6 * rusty) + np.array([106, 72, 50], np.float32) * (1 + 0.2 * wobble)[..., None] * 0.6 * rusty
    colours = surface * (lit * shade)[..., None]
    block = picture[row, col]
    block[inside] = colours[inside]
    picture[row, col] = block


def draw():
    picture = np.zeros((N, N, 3), np.float32) + np.array([44, 34, 28], np.float32)
    picture *= (1 + 0.3 * STAINS + 0.25 * GRAIN)[..., None]
    shapes = [("plate", (0.25, 0.70), (0.14, 0.40), 46), ("strip", (0.40, 1.00), (0.05, 0.10), 34), ("beam", (0.35, 0.90), (0.10, 0.17), 22),
              ("channel", (0.30, 0.90), (0.07, 0.12), 24), ("pipe", (0.25, 0.90), (0.05, 0.12), 26), ("bar", (0.40, 1.10), (0.016, 0.03), 40)]
    pieces = [(kind, length, width) for kind, length, width, count in shapes for _ in range(count)]
    # The wide ones lower, what is thin on top; in among each other all the same.
    order = sorted(range(len(pieces)), key=lambda i: -pieces[i][2][1] + rng.normal(0, 0.16))
    for i in order:
        kind, length, width = pieces[i]
        palette = RUST if rng.random() < 0.62 else STEEL if rng.random() < 0.86 else PAINT
        piece(picture, kind, rng.uniform(*length) * METRE, rng.uniform(*width) * METRE, rng.uniform(0, np.pi * 2), rng.uniform(0, N), rng.uniform(0, N),
              palette[rng.integers(len(palette))], rng.uniform(-0.6, 0.6))
    # Small stuff between them.
    for _ in range(190):
        palette = RUST if rng.random() < 0.7 else STEEL
        piece(picture, ("plate", "strip", "bar")[rng.integers(3)], rng.uniform(0.04, 0.20) * METRE, rng.uniform(0.008, 0.045) * METRE, rng.uniform(0, np.pi * 2), rng.uniform(0, N), rng.uniform(0, N),
              palette[rng.integers(len(palette))], rng.uniform(-0.6, 0.6))
    return picture


def main():
    if len(sys.argv) != 2:
        sys.exit("make_scrap_texture.py <scrap.png>")
    picture = draw()
    small = picture.reshape(SIZE, OVER, SIZE, OVER, 3).mean(axis=(1, 3))
    # No part lighter than the rest: the heap would show the squares.
    wide = np.tile(small.mean(axis=2), (3, 3))
    blurred = Image.fromarray(np.clip(wide, 0, 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(70))
    even = np.asarray(blurred, np.float32)[SIZE:2 * SIZE, SIZE:2 * SIZE]
    small = small * (even.mean() / np.maximum(even, 1))[..., None] ** 0.7
    small *= 74.0 / small.mean()
    Image.fromarray(np.clip(small, 0, 255).astype(np.uint8)).save(sys.argv[1])


main()
