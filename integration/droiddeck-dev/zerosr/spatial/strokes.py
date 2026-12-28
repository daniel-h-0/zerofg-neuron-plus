#!/usr/bin/env python3
"""Make synthetic lines and corners with known subpixel coverage for fit.py."""
from pathlib import Path
import argparse

import numpy as np

from patches import SOURCE, OUTPUT, RIM, save


def group(rng, count):
    # Express geometry in source coordinates. Stroke thickness stays constant
    # in this system while the two resolutions have different pixel footprints.
    q = float(np.exp(rng.uniform(np.log(.27), np.log(.98))))
    shifts = rng.uniform(-.45, .45, (count, 2))
    shifts[rng.random(count) < .6] = 0  # stationary overlays
    center = (SOURCE-1)*.5
    origin = center + rng.uniform(-.5, .5, (count, 2)) - (OUTPUT-1)*q*.5
    width = rng.choice([1., 1., 1., 1.5, 2., 2., 3., 4.], (count, 1, 1))
    axis = rng.random((count, 1, 1)) < .56
    slope = np.where(axis, 0., rng.uniform(-1., 1., (count, 1, 1)))
    align = axis & (rng.random(axis.shape) < .7)
    left = rng.integers(-2, 3, axis.shape) + center + np.where(align, 0, rng.uniform(-.5, .5, axis.shape))
    top = rng.integers(-3, 4, axis.shape) + center
    kind = rng.integers(0, 6, axis.shape)
    period = width + rng.integers(1, 8, axis.shape)
    ink = rng.uniform(.32, .94, axis.shape)
    paper = rng.random(axis.shape)*(1-ink)

    def draw(x, y, scale):
        u, v = x-left, y-top
        u = u-v*slope
        stem = np.abs(u-width*.5)-width*.5
        cross = np.abs(v-width*.5)-width*.5
        bars = np.abs((u+.5*(period-width)) % period - .5*period) - .5*width
        # Half-plane, single wire, parallel wires, plus, L and short bar.
        d = np.select([kind == i for i in range(5)],
                      [-u, stem, bars, np.minimum(stem, cross),
                       np.minimum(np.maximum(stem, -v), np.maximum(cross, -u))],
                      np.maximum(stem, np.abs(v)-3.5))
        coverage = np.clip(.5 - d / (scale*np.sqrt(1 + slope*slope)), 0, 1)
        return np.rint((paper + ink*coverage)*65535).astype(np.uint16)

    x = np.arange(SOURCE)[None, None, :]
    low = np.stack([draw(x, x.transpose(0, 2, 1), 1.),
                    draw(x-shifts[:, 0, None, None],
                         x.transpose(0, 2, 1)-shifts[:, 1, None, None], 1.)], axis=1)
    xy = origin[:, :, None] + np.arange(-RIM, OUTPUT+RIM)*q
    hi = draw(xy[:, 0, None, :], xy[:, 1, :, None], q)
    pos = np.stack([origin, origin+shifts], axis=1).astype(np.float32)
    return low, hi, pos, np.array([q, q], np.float32)


def make(out, groups=64, count=176):
    rng = np.random.default_rng(5104)
    items = [group(rng, count) for _ in range(groups)]
    dest = out/"strokes"
    dest.mkdir(exist_ok=True, parents=True)
    save(dest/"all.npz", **{name: np.stack(v) for name, v in
                            zip(("low", "hi", "pos", "q"), zip(*items))})


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("out", type=Path)
    make(p.parse_args().out)
