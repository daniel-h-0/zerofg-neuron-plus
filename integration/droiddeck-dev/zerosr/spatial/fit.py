#!/usr/bin/env python3
"""Train the shared-knot model on the registered pairs made by patches.py."""
import argparse
from pathlib import Path
import struct
import time
import zipfile

import numpy as np
import torch
from torch.nn import functional as F

import knots
import train
from patches import SOURCE, OUTPUT


def mapped(path):
    """The arrays of an .npz mapped from the file instead of read into memory.

    np.savez does not compress, so every array lies in the file as it is. Trainers that run
    at once then share the pages, and the kernel can drop them. Do not rewrite a data file
    while a trainer has it open: write a new one and rename it. Arrays that cannot be
    mapped (np.savez_compressed) are read as before.
    """
    out = {}
    with zipfile.ZipFile(path) as z, open(path, "rb") as f:
        for info in z.infolist():
            name = info.filename.removesuffix(".npy")
            if info.compress_type == zipfile.ZIP_STORED:
                # The local header may carry another extra field than the directory's.
                f.seek(info.header_offset + 26)
                f.seek(sum(struct.unpack("<HH", f.read(4))), 1)
                if np.lib.format.read_magic(f) == (1, 0):
                    shape, fortran, dtype = np.lib.format.read_array_header_1_0(f)
                    if not (fortran or dtype.hasobject) and np.prod(shape):
                        # Copy on write: torch wants a writable array.
                        out[name] = np.memmap(path, dtype, "c", f.tell(), shape)
                        continue
            with z.open(info) as member:
                out[name] = np.lib.format.read_array(member)
    return out


class Patches:
    """One shape per minibatch, two sampling positions per target."""
    def __init__(self, folder, seed):
        self.rng = np.random.default_rng(seed)
        self.groups = []
        for p in sorted(folder.glob("*.npz")):
            d = mapped(p)
            fields = [torch.from_numpy(d[k]) for k in ("low", "hi", "pos")]
            self.groups.extend(zip(*fields, np.array(d["q"])))
        if not self.groups:
            raise ValueError(f"No training patches in {folder}")

    def batch(self, count, sharp):
        r = self.rng
        low, hi, pos, q = self.groups[r.integers(len(self.groups))]
        ids = torch.from_numpy(r.integers(len(hi), size=count))
        a = low.index_select(0, ids).float() / 65535
        b = hi.index_select(0, ids).float() / 65535
        t = pos.index_select(0, ids)
        qx, qy = map(float, q)
        x = t[..., 0, None] + torch.arange(OUTPUT)*qx
        y = t[..., 1, None] + torch.arange(OUTPUT)*qy
        if r.random() < .5:
            a, b, x = a.flip(-1), b.flip(-1), SOURCE-1-x.flip(-1)
        if r.random() < .5:
            a, b, y = a.flip(-2), b.flip(-2), SOURCE-1-y.flip(-1)
        if r.random() < .5:
            a, b = a.transpose(-2, -1), b.transpose(-2, -1)
            x, y, qx, qy = y, x, qy, qx

        # Change brightness, contrast and polarity the same way for both phases.
        gain = torch.from_numpy(r.uniform(.62, 1., count).astype("f4"))
        c = (1-gain)*torch.from_numpy(r.random(count, dtype="f4"))
        flip = torch.from_numpy(r.random(count) < .3)
        gain = torch.where(flip, -gain, gain)[:, None, None]
        c = torch.where(flip, 1-c, c)[:, None, None]
        a, b = a*gain[:, None] + c[:, None], b*gain + c
        target = train.sharpen(b, sharp, (qx*qy)**.5).repeat_interleave(2, 0)
        return a.flatten(0, 1), target, x.flatten(0, 1), y.flatten(0, 1), qx, qy


def blur(v):
    kernel = v.new_tensor([1., 2., 1.])
    return F.conv2d(v[:, None], (kernel[:, None]*kernel)[None, None]/16)[:, 0]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("data", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--seed", type=int, default=81)
    p.add_argument("--steps", type=int, default=32000)
    p.add_argument("--shape", default="4x32,1x8,b4")
    p.add_argument("--batch", type=int, default=9)
    p.add_argument("--threads", type=int, default=1)
    p.add_argument("--start", type=Path)
    p.add_argument("--lr", type=float, default=.004)
    p.add_argument("--motion", type=float, default=.42)
    p.add_argument("--abs", type=float, default=.076)
    p.add_argument("--texture", type=float, default=.03)
    p.add_argument("--jitter", type=float, default=.011)
    p.add_argument("--smooth", type=float, default=.56)
    p.add_argument("--neutral", type=float, default=.32)
    p.add_argument("--scrub", type=float, default=.19)
    p.add_argument("--gain", type=float, default=1.20)
    p.add_argument("--floor", type=float, default=.08)
    p.add_argument("--hold", type=float, default=.36)
    p.add_argument("--strokes", type=float, default=0.)
    p.add_argument("--materials", type=float, default=0.)
    p.add_argument("--energy", type=float, default=.0)
    p.add_argument("--coverage", type=float, default=0.)
    p.add_argument("--quantized", type=float, nargs="+", metavar="SPAN",
                   help="one positive HTP activation range per 3x16 layer")
    p.add_argument("--low-contrast", action="store_true", help="include low-amplitude inputs in quantized training")
    a = p.parse_args()
    if min(a.batch, a.steps, a.threads) <= 0 or not a.shape.endswith(",b4"):
        p.error("use a b4 model, positive batch size, threads and steps")
    if a.quantized and (len(a.quantized) not in (2, 3) or
                        a.shape != "3x16," * len(a.quantized) + "b4" or
                        not all(np.isfinite(v) and v > 0 for v in a.quantized)):
        p.error("expected two or three 3x16 layers and one positive HTP range per layer")
    if a.low_contrast and not a.quantized:
        p.error("use --low-contrast with --quantized")
    if any(not 0 <= value <= 1 for value in (a.strokes, a.materials, a.neutral, a.smooth, a.scrub, a.coverage)):
        p.error("sampling probabilities must be in [0, 1]")
    print(vars(a), flush=True)
    torch.set_num_threads(a.threads)
    torch.manual_seed(a.seed)
    if a.start:
        with np.load(a.start) as d:
            if str(d["shape"]) != a.shape:
                p.error("checkpoint and requested shapes differ")
            net = train.Net(a.shape, scale_terms=len(d["last"]))
            net.load_state_dict({k: torch.from_numpy(d[k]) for k in net.state_dict()})
    else:
        net = train.Net(a.shape)
    mixed = Patches(a.data/"bank", a.seed)
    smooth = Patches(a.data/"smooth", a.seed+1)
    scrub = Patches(a.data/"scrub", a.seed+2) if a.scrub else None
    lines = Patches(a.data/"strokes", a.seed+3) if a.strokes else None
    material = Patches(a.data/"materials", a.seed+4) if a.materials else None
    coverage = Patches(a.data/"coverage", a.seed+5) if a.coverage else None
    opt = torch.optim.Adam(net.parameters(), lr=a.lr)
    running = np.zeros(4)
    start = time.monotonic()
    rng = mixed.rng
    for i in range(a.steps):
        opt.param_groups[0]["lr"] = a.lr*min(1, i/100+.1)*(.5+.5*np.cos(np.pi*i/a.steps)) + 1e-5
        s = float(rng.random()) if rng.random() > .45 else 0.
        # Supersampled scenes can sustain more contrast. Pressure on
        # shifting thin edges is greater for the dense foliage set.
        if lines and lines.rng.random() < a.strokes:
            group, level, weight = lines, s*.28, .22
        elif material and material.rng.random() < a.materials:
            group, level, weight = material, s*.60+.025, .21
        elif coverage and coverage.rng.random() < a.coverage:
            group, level, weight = coverage, s*a.gain*.72, .90
        elif rng.random() < a.scrub:
            group, level, weight = scrub, s*(a.gain-a.hold)*.55, 1.5
        elif rng.random() < (a.smooth if s else a.neutral):
            group, level, weight = smooth, s*a.gain+a.floor, .35
        else:
            group, level, weight = mixed, s*(a.gain-a.hold), 1.
        lo, truth, x, y, qx, qy = group.batch(a.batch, level)
        # Include low contrast signals. Balance each loss in units of
        # the original scene after the actual rounding of the data.
        contrast = float(10**rng.uniform(-1.02, 0)) if a.low_contrast and rng.random() < .39 else 1.
        if contrast < 1:
            black = (1-contrast)*rng.random()
            lo = lo*contrast + black
            truth = truth*contrast + black
        e0 = knots.base(lo, x, y) - truth
        if a.quantized:
            import qat
            delta = qat.predict(net, lo, x, y, qx, qy, s, a.quantized)
        else:
            delta = knots.predict(net, lo, x, y, qx, qy, s, training=True,
                                  quantize=i >= a.steps*.55)
        factor = max(.24, contrast)
        e = (delta + e0)/factor
        e0 = e0/factor
        drift = blur(e[::2] - e[1::2])
        high = e[:, 1:-1, 1:-1] - blur(e)
        loss = e.square().mean() + a.abs*e.abs().mean() + a.texture*high.abs().mean()
        loss = loss + weight*(a.motion*drift.square().mean() + a.jitter*drift.abs().mean())
        if a.energy:
            signal = (truth[:, 1:-1, 1:-1] - blur(truth))/factor
            field = (signal+high).abs() - signal.abs()
            loss = loss + a.energy*F.avg_pool2d(field[:, None], 6, stride=6).abs().mean()
        opt.zero_grad(set_to_none=True)
        loss.backward()
        torch.nn.utils.clip_grad_norm_(net.parameters(), .5)
        opt.step()
        with torch.no_grad():
            # Enforce the unity-scale vertex constraint on every step.
            net.last[0, 0].zero_()
            running += [e.square().mean().item(), e0.square().mean().item(),
                        drift.square().mean().item(), blur(e0[::2]-e0[1::2]).square().mean().item()]
        if (i+1) % 1000 == 0 or i+1 == a.steps:
            gain = 100*(1-np.sqrt(running[::2]/running[1::2]))
            print(f"{i+1} steps, {time.monotonic()-start:.1f} s, "
                  f"training RMS savings {gain[0]:.2f}%, shifted pair {gain[1]:.2f}%", flush=True)
            running.fill(0)
            path = a.out if i+1 == a.steps else a.out.with_suffix(".partial.npz")
            np.savez(path, shape=a.shape, **{k: v.numpy() for k, v in net.state_dict().items()})


if __name__ == "__main__":
    main()
