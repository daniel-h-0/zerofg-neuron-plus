"""Synthetic training clips for a post-only overlay classifier. Never reads the evaluation recordings."""

import argparse
import subprocess as sp
import sys
import tempfile
from pathlib import Path

import cv2
import numpy as np

from screen_features import CHECK, PHASES, TRAIN, reduce_patches

w = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(w / "spatial"))
from pairs import PATCH, TEXTURES

cv2.setNumThreads(1)
FRAMES = 16


def paint(seq, H, W, t, seed):
    rand = np.random.default_rng(seed)
    layers = []
    for i in range(7):
        width, height = int(rand.integers(85, 320)), int(rand.integers(27, 76))
        x, y = rand.integers(8, W - width - 8), rand.integers(8, H - height - 8)
        scale = rand.uniform(0.4, 1.06)
        white = float(rand.uniform(0.18, 0.96))
        solid = rand.uniform(0.42, 1.0)
        stroke = int(rand.choice([1, 1, 1, 2, 2, 3]))
        color = float(rand.uniform(0.02, 0.23)) if white > 0.51 else float(rand.uniform(0.69, 0.96))
        line = rand.choice([8, 16, 16, 16])
        thickness = int(rand.choice([0, 0, 0, 1, 1, 2]))
        font = int(rand.integers(0, 8))
        stride = rand.choice([1, 1, 2, 2, 4, 6, 8, 100, 1000])
        change = int(t // stride)
        alpha = float(rand.choice([0.0, 0.0, 0.0, 0.0, 0.23, 0.4, 0.5, 0.8, 1.0]))
        letters = "".join(rand.choice(list("A98L4co-.=+><ZP"), size=4))
        number = int(rand.integers(1, 67000))
        text = (
            f"{letters} {number + change:05d}"
            if i % 2
            else f"{number % 30:02d}:{number % 60:02d}.{(number + t) % 100:02d}"
        )
        loc = (8 * 4, (height // 2 + 6) * 4)
        blur = rand.choice([0, 0, 0, 0.35, 0.5])
        shape = rand.choice(["rect", "rect", "rect", "circle", "wave", "arrow"])
        blink = rand.choice([0, 0, 0, 0, 2, 3, 6])
        scale_factor = 4
        on = not blink or (t // blink) % 2 == 1
        mask = np.zeros((height * 4, width * 4), np.uint8)
        m, n = width * 4, height * 4
        if shape == "circle":
            cv2.circle(mask, (m // 2, n // 2), n // 3, 255, 4 * stroke, lineType=int(line))
            cv2.line(mask, (m // 2 - 40, n // 2), (m // 2 + 40, n // 2), 255, 4)
            cv2.line(mask, (m // 2, n // 2 - 40), (m // 2, n // 2 + 40), 255, 4)
        elif shape == "wave":
            for a in range(8, m - 12, 20):
                cv2.line(
                    mask,
                    (a, n * 2 // 3),
                    (a, int(n * (0.43 + 0.16 * np.sin(a * 0.017 + number)))),
                    255,
                    4 * stroke,
                )
            cv2.line(mask, (10, n * 2 // 3), (m - 10, n * 2 // 3), 255, 4)
        elif shape == "arrow":
            cv2.arrowedLine(
                mask, (m // 4, n * 3 // 4), (m * 3 // 4, n // 4), 255, 4 * stroke, line_type=int(line)
            )
        else:
            cv2.putText(mask, text, loc, font, scale_factor * scale, 255, stroke * 4, int(line))
        border = (
            cv2.dilate(mask, np.ones((thickness * 8 + 1, thickness * 8 + 1), np.uint8))
            if thickness
            else mask
        )
        cov = mask.astype(np.float32) / 255
        other = border.astype(np.float32) / 255
        val = cov * white + (other - cov) * color
        al = other * solid
        val = val * solid
        if alpha > 0 and shape == "rect":
            box = np.zeros_like(al)
            box[8:-8, 8:-8] = alpha
            val += color * box * (1 - al)
            al += box * (1 - al)
        if on:
            layers.append((x, y, width, height, np.stack([val, al], -1), blur))
    return layers


def composite(world, layers, dx, dy):
    result = world.astype(np.float32)
    coverage = np.zeros_like(world, dtype=np.float32)
    for x, y, width, height, va, blur in layers:
        vv = cv2.warpAffine(
            va,
            np.float32([[1, 0, dx * 4], [0, 1, dy * 4]]),
            (width * 4, height * 4),
            flags=cv2.INTER_LINEAR,
        )
        img = cv2.resize(vv, (width, height), interpolation=cv2.INTER_AREA)
        if blur > 0:
            img = cv2.GaussianBlur(img, (3, 3), float(blur))
        block = result[y : y + height, x : x + width]
        al = img[:, :, 1]
        block[:] = block * (1 - al) + img[:, :, 0] * 255
        cut = coverage[y : y + height, x : x + width]
        cut[:] = al + (1 - al) * cut
    return np.clip(np.rint(result), 0, 255).astype("u1"), np.rint(coverage * 255).astype("u1")


def sample(t, stack, mask, oldmask, kind, rng, stride=4):
    H, W = stack.shape[1:]
    # Gather around the geometric centre of a stride x stride cell.
    ys, xs = np.mgrid[stride // 2 : H : stride, stride // 2 : W : stride].reshape(2, -1)

    def at(d):
        return d[ys.clip(0, H - 1), xs.clip(0, W - 1)]

    def nearby(d, n):
        return at(cv2.dilate(d, np.ones((n, n), np.uint8), anchor=(n // 2, n // 2)))

    def spread(d):
        return nearby(d, 6) + nearby(255 - d, 6).astype("f") - 255

    current = stack[t]
    high = nearby(mask, 4)
    around = nearby(mask, 8)
    old = nearby(oldmask, 6)
    C = spread(current)
    cover = spread(mask)
    changed = np.abs(mask.astype("i2") - oldmask.astype("i2")).astype("u1")
    change = nearby(changed, 4)
    groups = [
        ((high > 38) & (cover > 24)),
        ((change > 17) & (np.maximum(old, high) > 32)),
        ((around > 40) & (high < 39)),
        ((around < 8) & (C >= 30)),
        (C >= 8),
    ]
    if kind == "world":
        groups = groups[-2:]
    chosen = []
    for valid in groups:
        idx = np.flatnonzero(valid)
        if len(idx):
            chosen.extend(rng.choice(idx, size=min(len(idx), 110), replace=False).tolist())
    ix = np.unique(chosen)
    x = xs[ix, None, None]
    y = ys[ix, None, None]
    j, i = np.mgrid[-10:10, -10:10]
    g = stack[t - 3 : t + 1][::-1, (y + j).clip(0, H - 1), (x + i).clip(0, W - 1)]
    info = np.column_stack(
        [
            high[ix],
            around[ix],
            old[ix],
            C[ix],
            cover[ix],
            change[ix],
            np.full(len(ix), ["world", "fixed", "shifted"].index(kind)),
            np.full(len(ix), t % 4),
        ]
    )
    return np.moveaxis(g, 0, 1), info.astype("u1")


def render_examples(index, program):
    rng = np.random.default_rng(192013 + index)
    scene = ["scrub", "mix"][index % 4]
    seq = ["rest", "walk", "pan", "stopgo", "turn", "strafe", "cut"][(3 * index) % 7]
    W, H = [(640, 360), (864, 486), (1016, 568), (768, 432), (1152, 648)][
        (index * 13 + index // 7) % 5
    ]
    seed = 913029 + index * 983
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        tex = path / "tex"
        tex.mkdir()
        sp.run([sys.executable, "-c", PATCH, str(seed), TEXTURES, tex], check=True, stdout=sp.DEVNULL)
        sp.run(
            [
                program,
                tex,
                path,
                scene,
                seq,
                str(FRAMES),
                f"in={W}x{H}",
                f"out={2 * W}x{2 * H}",
                f"seed={seed}",
                f"fps={rng.uniform(23, 90):.1f}",
                "hud=hidden",
                "truth=0",
            ],
            check=True,
            stderr=None,
        )
        labels = np.loadtxt(path / "labels.txt")
        if not np.array_equal(labels[:, 2:], np.tile(PHASES, (4, 1))):
            raise ValueError("expected RGSS4 ledger")
        world = np.fromfile(path / "in.rgba", np.uint8).reshape(FRAMES, H, W, 4)[:, :, :, 1].copy()
    if index % 6 == 1:
        world = np.stack([cv2.GaussianBlur(row, (3, 3), 0.6) for row in world])
    overlay = [paint(seq, H, W, t, seed) for t in range(FRAMES)]
    samples = []
    for kind in ["world", "fixed", "shifted"]:
        stack = world.copy()
        mask = np.zeros_like(world)
        if kind != "world":
            for t in range(FRAMES):
                dx, dy = labels[t, 2:] if kind == "shifted" else (0.0, 0.0)
                stack[t], mask[t] = composite(stack[t], overlay[t], dx, dy)
        if index % 5 == 3:
            stack = np.clip(
                np.rint(stack.astype("f") + rng.normal(0, 1.7, stack.shape)), 0, 255
            ).astype("u1")
        for t in range(3, FRAMES):
            samples.append(sample(t, stack, mask[t], mask[t - 1], kind, rng))
    data, info = map(np.concatenate, zip(*samples))
    return data, info


# High-contrast edges, drawn glyphs and repeated strokes on both the
# surface and the overlay. Independent of the replay corpus.
def thin_examples(idx):
    seed = 121959 + idx * 321
    r = np.random.default_rng(seed)
    W, H = 620, 360
    sub = 5
    t = r.integers(0, 256, (r.integers(3, 14), r.integers(3, 32)), dtype="u1")
    tex = cv2.resize(t, (W * sub, H * sub), interpolation=cv2.INTER_CUBIC)
    if idx % 2:
        tex.fill(int(r.integers(8, 246)))
    for i in range(r.integers(50, 220)):
        pt = (int(r.uniform(-10, W) * sub), int(r.uniform(-10, H) * sub))
        level = int(r.choice([r.integers(1, 64), r.integers(155, 253), r.integers(1, 256)]))
        sz = r.integers(12, 290, (2,)) * sub
        shift = np.array([r.uniform(-1, 1), r.uniform(-1, 1)]) * sz
        if i % 3 == 0:
            q = np.array(
                [
                    pt,
                    np.array(pt) + [0, sz[1]],
                    np.array(pt) + sz + shift * 0.34,
                    np.array(pt) + [sz[0], 0.07 * sz[1]] + shift * 0.18,
                ]
            ).astype("i")
            cv2.fillConvexPoly(tex, q, level)
        elif i % 3 == 1:
            cv2.line(tex, pt, tuple((pt + shift).astype(int)), level, int(r.integers(1, 12)))
        else:
            q = np.array([pt, np.array(pt) + shift, np.array(pt) + shift * 0.34 + [6, 2]]).astype("i")
            cv2.fillConvexPoly(tex, q, level)
    for i in range(20):
        origin = np.array([r.integers(-10, W), r.integers(-10, H)]) * sub
        theta = r.uniform(0, np.pi)
        if i % 3 == 0:
            theta = r.choice([0, np.pi / 2])
        length = r.uniform(6, 120) * sub
        gap = r.uniform(1, 9) * sub
        end = origin + np.array([np.cos(theta), np.sin(theta)]) * length
        offset = gap * np.array([np.sin(theta), -np.cos(theta)])
        shade = int(r.integers(0, 256))
        width = int(r.integers(1, 12))
        for j in range(r.integers(4, 32)):
            cv2.line(
                tex,
                tuple((origin + offset * j).astype(int)),
                tuple((end + offset * j).astype(int)),
                shade,
                width,
            )
    for i in range(15):
        at = (int(r.uniform(-10, W) * sub), int(r.uniform(-10, H) * sub))
        cv2.putText(
            tex,
            f"{r.integers(1, 99)}//{r.integers(0, 15)}",
            at,
            int(r.integers(0, 8)),
            float(r.uniform(0.27, 0.96) * sub),
            int(r.integers(0, 256)),
            int(r.integers(2, 9)),
        )
    y, x = np.mgrid[:H, :W].astype("f")
    if idx % 4 == 1:
        tex = cv2.GaussianBlur(tex, (7, 7), 1.8)
    dx, dy = r.uniform(-12, 12, (2,))
    if idx % 3 == 0:
        dx = dy = 0.0
    if idx % 3 == 2:
        dx, dy = dx / 28.0, dy / 28.0
    turning = 0.0 if idx % 3 == 0 else r.uniform(-0.018, 0.018)
    world = []
    for t in range(FRAMES):
        jx, jy = PHASES[t % 4]
        angle = t * turning
        qx = x - W * 0.5
        qy = y - H * 0.5
        a = (np.cos(angle) * qx + np.sin(angle) * qy + (W * 0.5 + 0.5 + dx * t - jx)) * sub - 0.5
        b = (np.cos(angle) * qy - np.sin(angle) * qx + (H * 0.5 + 0.5 + dy * t - jy)) * sub - 0.5
        interp = cv2.INTER_NEAREST if idx % 4 == 2 else cv2.INTER_LINEAR
        world.append(
            cv2.remap(tex, a.astype("f"), b.astype("f"), interp, borderMode=cv2.BORDER_REFLECT_101)
        )
    world = np.stack(world)
    overlays = [paint("pan", H, W, t, seed) for t in range(FRAMES)]
    items = []
    for kind in ["world", "fixed", "shifted"]:
        stack = world.copy()
        mask = np.zeros_like(world)
        if kind != "world":
            for t in range(FRAMES):
                dx, dy = PHASES[t % 4] if kind == "shifted" else (0.0, 0.0)
                stack[t], mask[t] = composite(stack[t], overlays[t], dx, dy)
        for t in range(3, FRAMES):
            items.append(sample(t, stack, mask[t], mask[t - 1], kind, r))
    raw, meta = map(np.concatenate, zip(*items))
    return raw, meta


def generate(root, program, index):
    dest = root / f"f{index:03}.npz"
    raw, meta = render_examples(index, program) if index < 84 else thin_examples(index)
    x = reduce_patches(raw, meta)
    with dest.open("xb") as out:
        np.savez(out, x=x, meta=meta)
    print(index, len(x), flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("data", type=Path)
    ap.add_argument("render", type=Path)
    ap.add_argument("--index", type=int, action="append", choices=TRAIN + CHECK)
    args = ap.parse_args()
    args.data.mkdir(parents=True, exist_ok=True)
    for index in args.index or TRAIN + CHECK:
        generate(args.data, args.render.resolve(), index)


if __name__ == "__main__":
    main()
