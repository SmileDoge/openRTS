"""Makes the figures of packs/people: the driver and the people of the platforms.

    python tools/people/make_people.py [--only NAME] [--jobs N] [--out DIR]

Everything is worked out here from formulas: the bodies and the clothes are
solids (sculpt.py, wardrobe.py), what they are painted with too (paint.py);
nothing is taken from anywhere. The solids are made triangles (mesh.py), three
levels of them, each with a picture of its own.

Wanted: numpy, scikit-image, Pillow, fast-simplification, xatlas
(python -m pip install them; the game does not need any of this).

A figure's file, NAME.figure (all numbers little-endian):

    "ORFG", u32 version (1)
    f32 x 3   where the eyes are, metres, the origin on the ground between the feet, z forward
    f32       the way one cycle of steps covers, metres (0: no steps)
    u32       frames (1, or the steps' cycle)
    u32       sets of colours, then u8 x 3 x 16 (sRGB) by set
    u32       levels, and by level, the finest first:
      u32 x 3   the picture's side, corners, triangles
      u16 x 2   by corner: the texture's place, 65535 = 1
      i16 x 3   by corner, frame after frame: the place, 1 = 1/8192 m
      i8 x 3    by corner, frame after frame: the normal, 127 = 1
      u16 x 3   by triangle: its corners, counter-clockwise from outside
      u32       the picture's length, then a PNG: red the paints (the low four
                bits one, the high four another), green the other's share
                (255 = 1), blue the tone (128 = 1)
"""
import argparse
import io
import json
import os
import struct
import sys
import time
from concurrent.futures import ProcessPoolExecutor

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import mesh  # noqa: E402
import people  # noqa: E402
import wardrobe  # noqa: E402
from sculpt import Volume  # noqa: E402

LEVELS = ((5000, 512), (1400, 256), (340, 128))  # triangles, the picture's side
VERSION = 1


def png(level):
    from PIL import Image
    share = np.round(level.share * 255 / 15) * 15
    tone = np.clip(np.round(level.tone * 128 / 4) * 4, 0, 255)
    rgb = np.stack([level.paint, share, tone], -1).astype(np.uint8)
    out = io.BytesIO()
    Image.fromarray(rgb).save(out, "PNG", optimize=True)
    return out.getvalue()


def make(name):
    started = time.time()
    person = next(p for p in people.everyone() if p.name == name)
    figure = person.figure()
    frames = [person.figure(pose) for pose in person.frames]
    volume = Volume(figure, (-.55, -.02, -.55), (.55, 1.92, .72), .005)
    v, f = mesh.surface(figure, volume)
    eye = person.pose.to_pose("head", (0, 1.6635, .085))
    out = [b"ORFG", struct.pack("<I3ffI", VERSION, *eye, person.stride, max(len(frames), 1)), struct.pack("<I", len(person.paints))]
    for paints in person.paints:
        out.append(bytes(c for name_ in wardrobe.PAINTS for c in people.rgb(paints[name_])))
    out.append(struct.pack("<I", len(LEVELS)))
    counts = []
    for triangles, size in LEVELS:
        level = mesh.level(figure, person.spec, volume, v, f, triangles, size, frames)
        picture = png(level)
        counts.append((len(level.uv), len(level.f), len(picture)))
        out.append(struct.pack("<3I", size, len(level.uv), len(level.f)))
        out.append(np.clip(np.round(level.uv * 65535), 0, 65535).astype("<u2").tobytes())
        for p in level.places:
            out.append(np.round(p * 8192).astype("<i2").tobytes())
        for n in level.normals:
            out.append(np.round(np.clip(n, -1, 1) * 127).astype("i1").tobytes())
        out.append(level.f.astype("<u2").tobytes())
        out.append(struct.pack("<I", len(picture)) + picture)
    return name, b"".join(out), counts, time.time() - started


def listing():
    rows = []
    for p in people.crowd():
        rows.append({"figure": p.name, "seasons": list(p.seasons), "colours": len(p.paints)})
    lines = ["// Who stands on the platforms, and in which seasons. Made by tools/people/make_people.py.", "{", '  "version": 1,', '  "platform": [']
    lines += ["    " + json.dumps(r) + ("," if r is not rows[-1] else "") for r in rows]
    return "\n".join(lines + ["  ]", "}", ""])


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    a = argparse.ArgumentParser()
    a.add_argument("--only")
    a.add_argument("--jobs", type=int, default=max(1, min(6, (os.cpu_count() or 2) // 2)))
    a.add_argument("--out", default=os.path.join(here, "..", "..", "packs", "people"))
    a = a.parse_args()
    os.makedirs(a.out, exist_ok=True)
    names = [p.name for p in people.everyone() if not a.only or a.only in p.name]
    total = 0
    with ProcessPoolExecutor(a.jobs) as pool:
        for name, data, counts, seconds in pool.map(make, names):
            with open(os.path.join(a.out, name + ".figure"), "wb") as file:
                file.write(data)
            total += len(data)
            print(f"{name}: {len(data) / 1e6:.2f} MB, corners/triangles/picture {counts}, {seconds:.0f} s", flush=True)
    with open(os.path.join(a.out, "people.json5"), "w", encoding="utf-8", newline="\n") as file:
        file.write(listing())
    print(f"{len(names)} figures, {total / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
