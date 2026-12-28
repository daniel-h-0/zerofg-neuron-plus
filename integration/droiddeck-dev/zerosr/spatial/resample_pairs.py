"""Render additional training distributions from the procedural pairs.py bank.

resampled starts with the supersampled reference. refilter starts with a
single rendered exposure and moves the reference onto a fresh subpixel grid.
reexpose uses a wider filter and offsets from the four-phase jitter pattern.
Both low-resolution views always see the same exposure as their target.
"""

import argparse
import os
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

from patches import OUTPUT, RIM, SOURCE, gray, save

PHASES = np.array([[-1, -3], [3, -1], [-3, 1], [1, 3]]) / 8


def sample(image, x, y, u, v, radius, cutoff):
    """Windowed sinc with a random bandwidth. Coordinates are relative to (x,y)."""

    def taps(at, origin, extent):
        lo = int(np.floor(at.min() - radius / cutoff))
        hi = int(np.ceil(at.max() + radius / cutoff))
        if origin + lo < 0 or origin + hi >= extent:
            raise ValueError("sample footprint exceeds the training frame")
        i = np.arange(lo, hi + 1)
        d = (at[:, None] - i) * cutoff
        a = np.sinc(d) * np.sinc(d / radius)
        a[abs(d) >= radius] = 0
        return i + origin, (a / a.sum(1, keepdims=True)).astype("f4")

    ix, horizontal = taps(u, x, image.shape[1])
    iy, vertical = taps(v, y, image.shape[0])
    result = vertical @ image[np.ix_(iy, ix)].astype("f4") @ horizontal.T
    return np.rint(result).clip(0, 65535).astype("u2")


def patches(frames, q, rng, count, refilter, *, phase=False):
    n, h, w = frames.shape
    margin = 65
    if not n or min(h, w) <= OUTPUT + 2 * margin:
        raise ValueError("training frames too small for the widest footprint")
    low = np.empty((count, 2, SOURCE, SOURCE), "u2")
    hi = np.empty((count, OUTPUT + 2 * RIM, OUTPUT + 2 * RIM), "u2")
    pos = np.empty((count, 2, 2), "f4")
    src = np.arange(SOURCE)
    dst = np.arange(-RIM, OUTPUT + RIM)

    def draw():
        x, y, index = rng.integers(
            [margin, margin, 0], [w - margin - OUTPUT, h - margin - OUTPUT, n]
        )
        return frames[index, y : y + OUTPUT, x : x + OUTPUT].std(), x, y, index

    for i in range(count):
        # Give textured regions more weight without discarding flat backgrounds.
        choose_texture = not phase and (not refilter or rng.random() < 0.63)
        _, x, y, index = max(draw(), draw()) if choose_texture else draw()
        im = frames[index]
        if phase or refilter:
            if phase:
                radius = int(rng.choice((3, 4, 5, 5, 6)))
                cutoff = 1.0
                ax, ay = PHASES[rng.integers(4)] if rng.random() < 0.58 else rng.uniform(-0.5, 0.5, 2)
            else:
                radius = int(rng.choice((2, 3, 3, 4)))
                cutoff = 1.0 if rng.random() < 0.84 else rng.uniform(0.76, 1.0)
                ax, ay = rng.uniform(-0.5, 0.5, 2)
            hi[i] = sample(im, x, y, dst + ax, dst + ay, radius, 1.0)
        else:
            ax = ay = 0.0
            hi[i] = im[y - RIM : y + OUTPUT + RIM, x - RIM : x + OUTPUT + RIM]
        delta = 0.45 if refilter else 0.47
        spread = 0.5 if phase else 0.48
        origin = (SOURCE - 1) * 0.5 - (OUTPUT - 1) * 0.5 * q + rng.uniform(-spread, spread, 2)
        pos[i, 0] = origin
        # Keep the existing banks' float32 origins for reproducibility.
        pos[i, 1] = origin + PHASES[rng.integers(4)] if phase else pos[i, 0] + rng.uniform(-delta, delta, 2)
        if not (refilter or phase):
            radius = int(rng.choice((2, 3, 4)))
            cutoff = 1.0 if rng.random() < 0.63 else rng.uniform(0.68, 1.0)
        for j in range(2):
            u = (src - pos[i, j, 0]) / q[0] + ax
            v = (src - pos[i, j, 1]) / q[1] + ay
            low[i, j] = sample(im, x, y, u, v, radius, cutoff)
    return low, hi, pos, q


def build(job):
    source, out, folder = job
    seed = int(source.stem)
    offsets = {"resampled": 25913, "refilter": 76202, "reexpose": 523123}
    rng = np.random.default_rng(seed + offsets[folder])
    refilter = folder != "resampled"
    rows = []
    with np.load(source) as bank:
        if not refilter:
            frames = gray(bank["truth"])
        for i in range(5 if refilter else 6):
            if refilter:
                frames = gray(bank[f"in{i}"])
            if folder == "reexpose":
                scale = rng.uniform(0.56, 0.79) if i < 3 else rng.uniform(0.34, 0.98)
                q = np.full(2, scale, "f4")
                if rng.random() < 0.28:
                    q[rng.integers(2)] = rng.uniform(0.45, 1.0)
                rows.append(patches(frames, q, rng, 144, refilter, phase=True))
                continue
            scale = (0.5, 2 / 3)[i] if i < 2 else rng.uniform(0.35, 0.985)
            q = np.array([scale, scale], "f4")
            if i == 5:
                q[seed % 2] = 1.0
            rows.append(patches(frames, q, rng, 112 if refilter else 96, refilter))
    arrays = dict(
        zip(("low", "hi", "pos", "q"), map(np.stack, zip(*rows)), strict=True)
    )
    save(out, **arrays)
    print(out, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("sources", type=Path, nargs="+")
    args = parser.parse_args()
    files = [p for root in args.sources for p in sorted(root.glob("*.npz"))]
    if not files or len({p.name for p in files}) != len(files):
        parser.error("expected distinct procedural seeds in the input directories")
    jobs = []
    for folder in ("resampled", "refilter", "reexpose"):
        (args.out / folder).mkdir(parents=True, exist_ok=True)
        for p in files:
            dest = args.out / folder / p.name
            if not dest.exists():
                jobs.append((p, dest, folder))
    with ProcessPoolExecutor(max_workers=int(os.environ.get("THOR_JOBS", "1"))) as pool:
        list(pool.map(build, jobs))
