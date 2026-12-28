#!/usr/bin/env python3
"""Procedural texture patches for the spatial scaler.

Each patch has a different orientation and spectrum. A mask separates two
areas with independent fine structure. Form the two low-resolution views
from the same signal at different phases with a box or triangle filter.
"""
import argparse
from pathlib import Path
import numpy as np
from patches import SOURCE, OUTPUT, RIM, save


def fields(rng, count, size):
    def uniform(a, b):
        return rng.uniform(a, b, (count, 1, 1)).astype("f4")

    def normalize(x):
        return (x-x.mean((1,2), keepdims=True)) / (x.std((1,2), keepdims=True)+1.e-6)

    fx = np.fft.rfftfreq(size).astype("f4")[None, None]
    fy = np.fft.fftfreq(size).astype("f4")[None, :, None]
    x = np.arange(size, dtype="f4")[None, None] - size//2
    y = x.transpose(0,2,1)

    def noise():
        a = uniform(0,np.pi)
        u, v = np.cos(a), np.sin(a)
        r2 = ((u*fx+v*fy)**2 + (uniform(.65,2.9)*(v*fx-u*fy))**2)
        curve = np.power(r2+uniform(.006,.06)**2, -uniform(.34,.84))
        spectrum = np.fft.rfft2(rng.standard_normal((count,size,size), dtype="f4"))
        return normalize(np.fft.irfft2(spectrum*curve))

    angle = uniform(0, np.pi)
    line = np.sin(angle)*x + np.cos(angle)*y
    pattern = np.cos((line + .014*x*y*uniform(-1,1))*uniform(.31,2.91)+uniform(0,6.28))
    mask = noise()
    mask = np.where(uniform(0,1)<.4, line + uniform(-9,9), mask+uniform(-.9,.9))
    mask = np.tanh(mask*np.exp(uniform(.4,3.4)))
    ground = noise()
    ground = np.where(uniform(0,1)<.5, ground, np.tanh(ground*uniform(.6,3.6)))
    grain = noise()*uniform(.2,.8) + pattern*uniform(.1,1.)
    z = ground*(1-mask)*uniform(0,.7) + grain*(1+mask)*uniform(.05,.7) + mask*uniform(.08,1.12)
    return np.clip(normalize(z)*uniform(.05,.21)+uniform(.20,.78), 0, 1)


def group(rng, count):
    q = np.exp(rng.uniform(np.log(.32), np.log(.98)))
    size = 2*int(np.ceil((SOURCE/2+2)/q))
    truth = fields(rng, count, size)
    crop = size//2 - OUTPUT//2
    hi = truth[:, crop-RIM:crop+OUTPUT+RIM, crop-RIM:crop+OUTPUT+RIM]
    offset = rng.uniform(-.5, .5, (count, 1, 2))
    shift = rng.uniform(-.46, .46, (count, 1, 2))
    offset = np.concatenate([offset, offset+shift], 1)
    center = (SOURCE-1)*.5
    pos = offset + center - (OUTPUT-1)*q*.5
    use_box = rng.random((count, 1, 1, 1)) < .63

    def weights(t):
        src = (np.arange(SOURCE) - center - t[..., None])/q
        delta = np.abs(src[..., None] - (np.arange(size)+.5-size/2))
        area = np.clip(.5 + .5/q - delta, 0, 1)
        triangle = np.maximum(0, 1-delta)
        a = np.where(use_box, area, triangle).astype("f4")
        return a/a.sum(-1, keepdims=True)

    x, y = weights(offset[..., 0]), weights(offset[..., 1])
    lo = y @ truth[:, None] @ x.transpose(0,1,3,2)
    # Keep the input quantization found in an 8-bit render target.
    low = np.rint(lo*255).astype(np.uint16)*257
    return low, np.rint(hi*65535).astype(np.uint16), pos.astype("f4"), np.array([q, q], "f4")


def make(out, groups=96, count=128):
    rng = np.random.default_rng(5126)
    items = [group(rng, count) for _ in range(groups)]
    dest = out/"materials"
    dest.mkdir(exist_ok=True, parents=True)
    save(dest/"all.npz", **{name: np.stack(v) for name, v in
                            zip(("low", "hi", "pos", "q"), zip(*items))})


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("out", type=Path)
    make(p.parse_args().out)
