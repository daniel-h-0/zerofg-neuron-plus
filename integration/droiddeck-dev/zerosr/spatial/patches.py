#!/usr/bin/env python3
"""Make registered training patches. Run patches.py PAIRS RENDER OUT.

For each source in pairs.py, render the same frozen scene with a subpixel
camera offset. Both views supervise the same high-sample reference. Some
pairs simulate area-filtered screen images, at both sampling phases.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

import numpy as np

SOURCE, OUTPUT, RIM = 28, 20, 3


def save(path, **arrays):
    """np.savez in one step: fit.py maps these files, so one in use is replaced, never rewritten."""
    part = path.with_name(path.name + ".part")  # not *.npz, which a trainer would pick up
    with part.open("wb") as f:
        np.savez(f, **arrays)
    os.replace(part, path)
LUMA = np.array([.2126, .7152, .0722], np.float32) * 257


def gray(a):
    return np.tensordot(a, LUMA, 1).astype(np.uint16)


def capture(render, textures, seed, shape, aa, scene, *, jitter=True, reference=False):
    """Sample the same frozen scene at a given footprint and camera phase."""
    n, h, w = shape
    factor = 2 if aa else 1
    truth = None
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([render, textures, tmp, scene, "tour", str(n), f"seed={seed}",
                        f"in={w*factor}x{h*factor}", "pattern=rgss" if jitter else "pattern=off",
                        f"truth={int(reference)}", "wind=0"],
                       check=True, capture_output=True)
        rgb = np.fromfile(Path(tmp) / "in.rgba", np.uint8).reshape(n, h*factor, w*factor, 4)[..., :3]
        offsets = np.loadtxt(Path(tmp) / "labels.txt", dtype=np.float32, ndmin=2)[:, 2:] / factor
        if reference:
            rgba = np.fromfile(Path(tmp) / "truth.rgba", np.uint8).reshape(n, 1080, 1920, 4)
            truth = gray(rgba[..., :3])
    if aa:
        rgb = ((rgb[:, ::2, ::2].astype(np.uint16) + rgb[:, 1::2, ::2] +
                rgb[:, ::2, 1::2] + rgb[:, 1::2, 1::2] + 2) // 4).astype(np.uint8)
    return gray(rgb), offsets, truth


def areas(start, q, limit, shift):
    lo = (np.arange(start, start + SOURCE) - shift) / q
    hi = lo + 1/q
    k = np.arange(max(0, int(np.floor(lo.min()))), min(limit, int(np.ceil(hi.max()))))
    overlap = np.minimum(hi[:, None], k + 1) - np.maximum(lo[:, None], k)
    weight = np.maximum(overlap, 0).astype(np.float32)
    return slice(k[0], k[-1] + 1), weight / weight.sum(1, keepdims=True)


def hud(u, v):
    # The renderer jitters no HUD geometry. Use the stationary sample
    # twice if a patch can overlap a screen-space label or the reticle.
    return ((v < .1 and .29 < u < .71) or (v > .84 and u < .31) or
            (.73 < v < .86 and u > .68) or (abs(u-.5) < .03 and abs(v-.5) < .05))


def sample(rng, truth, raw, moved, shifts, count, soft):
    n, h, w = truth.shape
    qx, qy = raw.shape[2] / w, raw.shape[1] / h
    low = np.empty((count, 2, SOURCE, SOURCE), np.uint16)
    hi = np.empty((count, OUTPUT + 2*RIM, OUTPUT + 2*RIM), np.uint16)
    pos = np.empty((count, 2, 2), np.float32)

    def candidate():
        f = rng.integers(n)
        x, y = (rng.integers(int(np.ceil(SOURCE/q)), size - OUTPUT - int(np.ceil(SOURCE/q)))
                for size, q in [(w, qx), (h, qy)])
        return truth[f, y:y+OUTPUT, x:x+OUTPUT].std(), f, x, y

    for i in range(count):
        _, frame, x, y = max(candidate(), candidate())
        px, py = (x+.5)*qx-.5, (y+.5)*qy-.5
        left = int(np.floor(px + qx*(OUTPUT-1)/2)) - SOURCE//2
        top = int(np.floor(py + qy*(OUTPUT-1)/2)) - SOURCE//2
        pos[i, 0] = px - left, py - top
        pos[i, 1] = pos[i, 0] + shifts[frame]
        hi[i] = truth[frame, y-RIM:y+OUTPUT+RIM, x-RIM:x+OUTPUT+RIM]
        if rng.random() < soft:
            dx, dy = shifts[frame]
            for j in (0, 1):
                kx, mx = areas(left, qx, w, j*dx)
                ky, my = areas(top, qy, h, j*dy)
                low[i, j] = my @ truth[frame, ky, kx].astype(np.float32) @ mx.T
        else:
            crop = np.s_[frame, top:top+SOURCE, left:left+SOURCE]
            low[i, 0] = raw[crop]
            if hud((x+.5*OUTPUT)/w, (y+.5*OUTPUT)/h):
                low[i, 1], pos[i, 1] = low[i, 0], pos[i, 0]
            else:
                low[i, 1] = moved[crop]
    return low, hi, pos, np.array([qx, qy], np.float32)


def subsets(source, seed, render, scene, out):
    groups = [("bank", 512, .17, 1097), ("smooth", 224, 1., 4616)]
    if scene == "scrub":
        groups = [("scrub", 416, 0., 1097)]
    rng = {key: np.random.default_rng(first + seed) for key, _, _, first in groups}
    data = {key: [] for key in rng}
    textures = source.parent / f"tex{seed % 6}"
    with np.load(source) as pairs:
        truth = gray(pairs["truth"])
        for name in sorted(k for k in pairs if k.startswith("in")):
            rgb = pairs[name]
            if any(a > b for a, b in zip(rgb.shape[1:3], truth.shape[1:3])):
                continue
            raw = gray(rgb)
            moved, shifts, _ = capture(render, textures, seed, rgb.shape[:3], int(name[2:]) % 5 == 4, scene)
            for key, count, smooth, _ in groups:
                data[key].append(sample(rng[key], truth, raw, moved, shifts, count, smooth))
    for key, entries in data.items():
        target = out / key / source.name
        target.parent.mkdir(exist_ok=True, parents=True)
        save(target, **{name: np.stack(v) for name, v in zip(("low", "hi", "pos", "q"), zip(*entries))})


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("pairs", type=Path)
    p.add_argument("render", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--scene", choices=("mix", "scrub"), default="mix")
    a = p.parse_args()
    files = sorted(a.pairs.glob("*.npz"))
    if not files:
        p.error("no pairs found")
    for f in files:
        subsets(f, int(f.stem), a.render.resolve(), a.scene, a.out)
        print(f.name, flush=True)
