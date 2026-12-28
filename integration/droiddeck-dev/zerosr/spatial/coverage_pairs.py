#!/usr/bin/env python3
"""Build extra registered pairs with real 2 x 2 coverage and near-native render sizes."""
import argparse
from pathlib import Path
import subprocess
import sys

import numpy as np

from pairs import OUT, PATCH, TEXTURES
from patches import capture, sample, save


def footprint(rng, seed, i):
    # Include a low render size, then focus on the region from 52% to native.
    qx = rng.uniform(.31 if i == 0 else .52, .65 if i == 0 else .995)
    qy = qx
    if seed % 6 == 0 and i >= 3:
        qy = 1.
    elif rng.random() < .2:
        qy = min(1., qx * rng.uniform(.84, 1.19))
    return round(OUT[0]*qx), round(OUT[1]*qy)


def one(folder, render, first, seed):
    rng = np.random.default_rng(3077+seed)
    textures = folder / f"tex{seed%6}"
    if seed-first < 6:
        textures.mkdir(exist_ok=True)
        subprocess.run([sys.executable, "-c", PATCH, str(seed), str(TEXTURES), str(textures)],
                       check=True, capture_output=True)
    scene = "scrub" if seed % 4 == 3 else "mix"
    data = []
    for i in range(5):
        w, h = footprint(rng, seed, i)
        args = (render, textures, seed, (6, h, w), i != 1, scene)
        low, _, ref = capture(*args, jitter=False, reference=i == 0)
        if i == 0:
            truth = ref
        moved, shifts, _ = capture(*args)
        data.append(sample(rng, truth, low, moved, shifts, 432, 0.))
    save(folder/"coverage"/f"{seed}.npz",
         **{name: np.stack(v) for name, v in zip(("low", "hi", "pos", "q"), zip(*data))})


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", type=Path)
    p.add_argument("render", type=Path)
    p.add_argument("--first", type=int, default=511)
    p.add_argument("--seeds", type=int, default=22)
    a = p.parse_args()
    (a.folder/"coverage").mkdir(parents=True, exist_ok=True)
    for n in range(a.first, a.first+a.seeds):
        one(a.folder, a.render.resolve(), a.first, n)
        print(n, flush=True)
