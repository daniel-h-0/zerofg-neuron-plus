"""Procedural textures for the ground-truth renderer. Deterministic, no game assets.

Writes raw RGBA8 files: needle, twig, fern, grass (alpha-tested cards),
stone, ground, brick, cloth (opaque) and glyphs (16x6 ASCII atlas from 32).
"""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont


def noise(n, octaves, seed, stretch=(1, 1), gain=.62):
    rng = np.random.default_rng(seed)
    out = np.zeros((n, n), np.float32)
    total = 0.0
    for o in range(octaves):
        c = min(4 << o, n)
        cx, cy = max(c // stretch[0], 1), max(c // stretch[1], 1)
        g = rng.random((cy, cx), np.float32)
        ys, xs = np.arange(n) * cy / n, np.arange(n) * cx / n
        y0, x0 = ys.astype(int), xs.astype(int)
        fy, fx = (ys - y0)[:, None], (xs - x0)[None]
        fy, fx = fy * fy * (3 - 2 * fy), fx * fx * (3 - 2 * fx)
        y1, x1 = (y0 + 1) % cy, (x0 + 1) % cx
        v = (g[y0][:, x0] * (1 - fx) + g[y0][:, x1] * fx) * (1 - fy) + (g[y1][:, x0] * (1 - fx) + g[y1][:, x1] * fx) * fy
        a = gain ** o
        out += a * v
        total += a
    return out / total


def rgb(lo, hi, t):
    return (np.array(lo, np.float32) + (np.array(hi, np.float32) - np.array(lo, np.float32)) * t[..., None])


def opaque(a):
    a = np.clip(a, 0, 255).astype(np.uint8)
    return np.dstack([a, np.full(a.shape[:2], 255, np.uint8)])


def card(n, draw, base, seed):
    """Draw at 2x and reduce. Colour is flooded outwards so mips do not darken."""
    im = Image.new("RGBA", (2 * n, 2 * n), (0, 0, 0, 0))
    draw(ImageDraw.Draw(im), 2 * n, np.random.default_rng(seed))
    a = np.asarray(im.resize((n, n), Image.BOX), np.float32)
    al = a[..., 3:4] / 255
    col = np.where(al > 0, a[..., :3] / np.maximum(al, 1e-3) * al + np.array(base) * (1 - al), np.array(base))
    col = np.where(al > 0.02, np.minimum(a[..., :3], 255), col)
    return np.dstack([np.clip(col, 0, 255), a[..., 3]]).astype(np.uint8)


def needle(d, n, r):
    d.line([(n * .02, n * .5), (n * .98, n * .5)], fill=(74, 56, 38, 255), width=n // 90)
    for i in range(26):
        x = n * (.05 + .9 * i / 26)
        for s in (-1, 1):
            ln = n * .42 * (1 - .75 * i / 26) * r.uniform(.8, 1.1)
            ex, ey = x + ln * .7, n * .5 + s * ln
            d.line([(x, n * .5), (ex, ey)], fill=(80, 62, 40, 255), width=max(n // 220, 1))
            for k in range(22):
                t = k / 22
                px, py = x + (ex - x) * t, n * .5 + (ey - n * .5) * t
                q = n * .035 * r.uniform(.7, 1.2)
                g = int(r.uniform(70, 150))
                c = (int(g * .72), g, int(g * .38), 255) if r.random() > .12 else (176, 186, 84, 255)
                d.line([(px, py), (px + q, py + s * q * .15)], fill=c, width=max(n // 260, 1))
                d.line([(px, py), (px + q * .2, py + s * q)], fill=c, width=max(n // 260, 1))


def twig(d, n, r):
    def branch(x, y, a, ln, w, depth):
        steps = 8
        for _ in range(steps):
            a += r.uniform(-.22, .22)
            nx, ny = x + np.cos(a) * ln / steps, y - np.sin(a) * ln / steps
            v = r.uniform(.8, 1.2)
            d.line([(x, y), (nx, ny)], fill=(int(178 * v), int(142 * v), int(72 * v), 255), width=max(int(w), 1))
            x, y = nx, ny
            if depth and r.random() < .5:
                branch(x, y, a + r.choice([-1, 1]) * r.uniform(.4, 1.0), ln * .55, w * .7, depth - 1)
    for _ in range(9):
        branch(n * r.uniform(.35, .65), n * .99, np.pi / 2 + r.uniform(-.7, .7), n * r.uniform(.6, 1.0), n / 130, 3)


def fern(d, n, r):
    for f in range(7):
        a = np.pi / 2 + (f - 3) * .32 + r.uniform(-.08, .08)
        x, y, ln = n * .5, n * .98, n * r.uniform(.75, .95)
        for k in range(30):
            t = k / 30
            a += (f - 3) * .012
            x2, y2 = x + np.cos(a) * ln / 30, y - np.sin(a) * ln / 30
            w = n * .07 * np.sin(np.pi * min(t + .1, 1)) + 2
            g = int(r.uniform(90, 160))
            for s in (-1, 1):
                b = a + s * 1.1
                d.polygon([(x, y), (x + np.cos(b) * w, y - np.sin(b) * w), (x2, y2)], fill=(int(g * .62), g, int(g * .3), 255))
            x, y = x2, y2


def grass(d, n, r):
    for _ in range(60):
        x = n * r.uniform(.05, .95)
        h, b = n * r.uniform(.4, .97), n * r.uniform(-.16, .16)
        g = r.uniform(.7, 1.25)
        c = (int(140 * g), int(136 * g), int(60 * g), 255)
        d.polygon([(x - n * .007, n), (x + n * .007, n), (x + b, n - h)], fill=c)


def glyphs(cell=64):
    names = ["/usr/share/fonts/TTF/DejaVuSans-Bold.ttf", "/usr/share/fonts/noto/NotoSans-Bold.ttf"]
    font = next((ImageFont.truetype(p, 46) for p in names if Path(p).is_file()), None) or ImageFont.load_default(46)
    im = Image.new("L", (16 * cell, 8 * cell), 0)
    d = ImageDraw.Draw(im)
    for i in range(96):
        c = chr(32 + i) if i < 95 else " "
        d.text(((i % 16 + .5) * cell, (i // 16 + .5) * cell), c, fill=255, font=font, anchor="mm")
    a = np.asarray(im)
    return np.dstack([np.full(a.shape, 255, np.uint8)] * 3 + [a])


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("out", type=Path)
    out = ap.parse_args().out
    out.mkdir(parents=True, exist_ok=True)
    made = {
        "needle": card(512, needle, (70, 88, 42), 1), "twig": card(512, twig, (150, 118, 62), 2),
        "fern": card(512, fern, (70, 112, 38), 3), "grass": card(512, grass, (128, 124, 56), 4),
    }
    n = 1024
    crack = np.abs(noise(n, 7, 11, (1, 3)) - .5) * 2
    made["stone"] = opaque(rgb((44, 44, 40), (168, 160, 144), np.clip((noise(n, 9, 10, gain=.86) - .3) * 2.5, 0, 1)) * (.35 + .65 * np.clip(crack * 6, 0, 1))[..., None])
    grit = noise(n, 9, 12, gain=.86)
    made["ground"] = opaque(rgb((58, 44, 30), (170, 138, 98), np.clip((grit - .3) * 2.5, 0, 1)))
    y, x = np.mgrid[:n, :n]
    row = y // 64
    bx = (x + (row % 2) * 64) % 128
    mortar = (bx < 5) | (y % 64 < 5)
    tone = np.random.default_rng(5).random((16, 9))[row % 16, ((x + (row % 2) * 64) // 128) % 9]
    made["brick"] = opaque(np.where(mortar[..., None], np.array([172, 166, 156]), rgb((96, 48, 36), (172, 96, 70), .55 * tone + .45 * noise(n, 8, 6))))
    weave = .72 + .28 * (((x // 8) + (y // 8)) % 2)
    made["cloth"] = opaque(rgb((92, 40, 34), (150, 88, 60), noise(n, 5, 7)) * weave[..., None])
    made["glyphs"] = glyphs()
    for k, v in made.items():
        v.tofile(out / f"{k}_{v.shape[1]}x{v.shape[0]}.rgba")
        print(k, v.shape)
    Image.fromarray(np.vstack([np.hstack([np.where(made[k][..., 3:] > 127, made[k], 40)[..., :3] for k in ("needle", "twig", "fern", "grass")]),
                               np.hstack([made[k][:512, :512, :3] for k in ("stone", "ground", "brick", "cloth")])]).astype(np.uint8)).save(out / "sheet.png")


if __name__ == "__main__":
    main()
