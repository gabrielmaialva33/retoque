#!/usr/bin/env -S uv run --script
# /// script
# dependencies = ["numpy", "pillow"]
# ///
"""Moving synthetic scenes with the true in-between frames, and the comparison against them.

    scenes.py make <folder>                 <folder>/<scene>/in/F.png, true/F_1.png (halves) and true3/F_K.png (thirds)
    scenes.py compare <true> <candidate>... PSNR of every frame both have, whole and per region
"""
from pathlib import Path
import sys

import numpy as np
from PIL import Image, ImageDraw

W, H, S = 1280, 720, 2  # drawn at twice the size and averaged down


def texture(size, seed, cells):
    """Smooth noise in several octaves plus hard-edged tiles, wide enough to scroll."""
    rng = np.random.default_rng(seed)
    out = np.zeros((size[1], size[0], 3), np.float32)
    for octave, weight in ((cells, 0.4), (cells * 4, 0.3), (cells * 16, 0.2)):
        small = rng.random((octave * size[1] // size[0] + 2, octave, 3), np.float32) * 255
        out += weight * np.asarray(Image.fromarray(small.astype(np.uint8)).resize(size, Image.BICUBIC), np.float32)
    return Image.fromarray(np.clip(out + 12, 0, 255).astype(np.uint8))


BACK = texture((W * S * 2, H * S * 2), 1, 10)
draw = ImageDraw.Draw(BACK)
for n in range(0, W * S * 2, 320):  # poles and beams: repeated thin structure
    draw.rectangle((n, 0, n + 10, H * S * 2), fill=(40, 40, 48))
for n in range(0, H * S * 2, 360):
    draw.rectangle((0, n, W * S * 2, n + 6), fill=(210, 205, 190))
BALL = texture((360, 360), 2, 5)
MASK = Image.new("L", (360, 360), 0)
ImageDraw.Draw(MASK).ellipse((4, 4, 356, 356), fill=255)


def render(t, scene):
    pan = {"pan": 14, "occlusion": 6, "fast": 48, "hud": 14}[scene] * t * S
    x, y = 300 + pan, 200 + pan * 0.35
    frame = BACK.transform((W * S, H * S), Image.AFFINE, (1, 0, x, 0, 1, y), Image.BICUBIC)
    if scene == "occlusion":
        cx, cy = 260 * S + 34 * S * t, 300 * S - 9 * S * t
        turn = BALL.rotate(4 * t, Image.BICUBIC)
        layer = Image.new("RGB", frame.size)
        layer.paste(turn.transform(frame.size, Image.AFFINE, (1, 0, -cx, 0, 1, -cy), Image.BICUBIC))
        cover = MASK.transform(frame.size, Image.AFFINE, (1, 0, -cx, 0, 1, -cy), Image.BICUBIC)
        frame.paste(layer, (0, 0), cover)
    if scene == "hud":
        d = ImageDraw.Draw(frame)
        d.rectangle((60 * S, 620 * S, 360 * S, 660 * S), fill=(20, 20, 20), outline=(255, 255, 255), width=3 * S)
        d.rectangle((66 * S, 626 * S, 260 * S, 654 * S), fill=(200, 30, 30))
        d.text((980 * S, 40 * S), "AMMO 24 / 120", fill=(255, 255, 255), font_size=30 * S)
        d.line((625 * S, 360 * S, 655 * S, 360 * S), fill=(0, 255, 90), width=2 * S)
        d.line((640 * S, 345 * S, 640 * S, 375 * S), fill=(0, 255, 90), width=2 * S)
    return frame.resize((W, H), Image.BOX)


def make(root):
    for scene in ("pan", "occlusion", "fast", "hud"):
        for name in ("in", "true"):
            (root / scene / name).mkdir(parents=True, exist_ok=True)
        for f in range(8):
            render(f, scene).save(root / scene / "in" / f"{f}.png")
            if f >= 6:
                render(f - 0.5, scene).save(root / scene / "true" / f"{f}_1.png")
                for k in (1, 2):
                    (root / scene / "true3").mkdir(exist_ok=True)
                    render(f - 1 + k / 3, scene).save(root / scene / "true3" / f"{f}_{k}.png")


def psnr(a, b):
    error = np.mean((a.astype(np.float32) - b.astype(np.float32)) ** 2)
    return 99.0 if error == 0 else 10 * np.log10(255 ** 2 / error)


def compare(true, candidates):
    load = lambda p: np.asarray(Image.open(p).convert("RGB"))  # noqa: E731
    for candidate in candidates:
        cells = []
        for path in sorted(true.glob("*.png")):
            if (candidate / path.name).exists():
                a, b = load(path), load(candidate / path.name)
                cells.append(f"{path.stem} {psnr(a, b):5.2f} dB (inside 64 px: {psnr(a[64:-64, 64:-64], b[64:-64, 64:-64]):5.2f})")
        print(f"{candidate}: " + ", ".join(cells))


if __name__ == "__main__":
    if sys.argv[1] == "make":
        make(Path(sys.argv[2]))
    else:
        compare(Path(sys.argv[2]), [Path(p) for p in sys.argv[3:]])
