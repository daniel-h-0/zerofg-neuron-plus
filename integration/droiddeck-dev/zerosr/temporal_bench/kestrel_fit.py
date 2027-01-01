"""Refit the Kestrel display residual from the training-only optical probe.

The training sampler draws whole motion sequences. The published weights
use FP32 AdamW with TF32 matrix multiplication on CUDA. For reproducibility
compare the weights as well as the probe inputs on any other platform.
"""

import argparse
import json
from pathlib import Path

import numpy as np
import torch as t
from torch import nn

import kestrel_probe as probe


def load(folder, index, record):
    with np.load(folder / f"{index:02d}.npz", allow_pickle=False) as archive:
        if set(archive.files) != {"raw", "target", "out"}:
            raise ValueError("unknown probe member")
        data = dict(archive)
    shape = (probe.TILES, probe.MOVING, probe.CROP, probe.CROP)
    for name, extra, dtype in (
        ("raw", (probe.CHANNELS,), "f2"),
        ("target", (), "u1"),
        ("out", (), "f4"),
    ):
        if data[name].shape != shape + extra or data[name].dtype != np.dtype(dtype):
            raise ValueError(f"bad {name} shape or dtype")
    if probe.digest(data) != record["digest"]:
        raise ValueError(f"training capture changed at index {index}")
    return data


def features(data, device):
    # Convert the sample differences to 8-bit luma units. State,
    # interpolation phase and confidence stay dimensionless.
    def read(name):
        return t.from_numpy(data[name]).to(device=device, dtype=t.float32)

    y = read("target")
    out = read("out")
    r = read("raw")
    g, res, ran, det = r[..., :4].split(1, -1)
    loose, tight, split_x = r[..., 4:16].split(4, -1)
    taps = r[..., 16:24]
    state = r[..., 24:32]
    frac = r[..., 32:40] * 2.0 - 1.0
    diff = loose - res
    delta = (diff.abs() / (ran + 0.025)).clamp(0, 1.5) - 0.25
    feats = t.cat([diff, tight - loose, split_x - loose, taps], -1) * 255.0
    signed = r[..., 40:42]
    portion = r[..., 42:43] - 0.5
    vote = r[..., 43:44]
    context = t.cat([state, frac.abs() - 0.5, delta, signed, portion, vote], -1)
    rounding = (res * 255.0 - out[..., None]).clamp(-0.5, 0.5)
    return (
        t.cat(
            [feats, context, g * det, rounding, y[..., None], out[..., None], det], -1
        )
        .half()
        .contiguous()
    )


def training_data(folder, device):
    meta = json.loads((folder / "probe.json").read_bytes())
    probe.validate(meta)
    # Eight sheets for each direction and input footprint.
    data = None
    for i, record in enumerate(meta["records"]):
        row = features(load(folder, i, record), "cpu")
        if data is None:
            data = t.empty(
                (4, 8 * len(row), *row.shape[1:]), device=device, dtype=row.dtype
            )
        group, sheet = divmod(i, 8)
        data[group, len(row) * sheet : len(row) * (sheet + 1)].copy_(row)
    return data


def lap(x):
    return x[..., 1:-1, 1:-1] - 0.25 * (
        x[..., :-2, 1:-1] + x[..., 2:, 1:-1] + x[..., 1:-1, :-2] + x[..., 1:-1, 2:]
    )


def calc(e, y, dx, dy):
    # First align neighboring frame errors with the fractional remainder
    # of the translation. Every fourth frame the offset is integral.
    b = e[..., :-1, :, :]
    x = b + (t.roll(b, 1, -1) - b) * dx[0] + (t.roll(b, -1, -1) - b) * dx[1]
    z = x + (t.roll(x, 1, -2) - x) * dy[0] + (t.roll(x, -1, -2) - x) * dy[1]
    adjacent = e[..., 1:, :, :] - z
    cycle = e[..., 4:, :, :] - e[..., :-4, :, :]
    fine = lap(e)
    truth = lap(y)
    weights = (truth.square().flatten(2).mean(2) + 40.0).pow(-0.13)
    weights = weights / weights.mean(1, keepdim=True)

    def average(a):
        return (a[..., 1:-1, 1:-1].flatten(2).mean(2) * weights).mean(1)

    # Separate detail that tracks the target from energy at unrelated
    # locations. Also penalize errors in nearly uniform areas.
    aligned = average(truth * fine)
    energy = average(truth.square()).clamp_min(0.01)
    power = average(fine.square())
    return t.stack(
        [
            average(e[..., 1:-1, 1:-1].square()),
            average(adjacent[..., 1:-1, 1:-1].square()),
            average(cycle[..., 1:-1, 1:-1].square()),
            power,
            power - aligned.square() / energy,
            average((fine / (1.0 + truth.square() / 25.0)).square()),
        ],
        1,
    ), aligned / energy


def adj(ds, device):
    vals = np.asarray(ds)
    pos = np.floor(np.arange(1, 13)[None, :] * vals[:, None])
    a = t.tensor(vals[:, None] - np.diff(pos), device=device, dtype=t.float32)[
        :, None, :, None, None
    ]
    return a.clamp_min(0), (-a).clamp_min(0)


class Block(nn.Module):
    def __init__(self, m, n, r):
        super().__init__()
        self.l = nn.Linear(m, r, bias=False)
        self.g = nn.Linear(n, r, bias=False)
        nn.init.normal_(self.l.weight, std=0.005)
        nn.init.normal_(self.g.weight, std=0.16)

    def forward(self, x, z):
        a = self.l(x)
        b = self.g(z)
        b = b.relu()
        return (a * b).sum(-1)


def fit(data):
    device = data.device
    # Left projection is a homogeneous linear function of luma differences.
    # No bias means even a large gate cannot change a flat input.
    m, n = 20, 24
    rank = 6
    cap = 7.0
    seed = 72
    contrast = 16.0
    steps = 2900
    batch = 22
    t.manual_seed(seed)
    model = Block(m, n, rank).to(device)
    opt = t.optim.AdamW(
        model.parameters(), lr=0.005, weight_decay=0.0001, fused=device.type == "cuda"
    )
    sched = t.optim.lr_scheduler.CosineAnnealingLR(opt, steps, 0.00012)
    group = t.arange(data.size(0), device=device)[:, None]
    dx, dy = adj([1.25, -1.25] * 2, device), adj([-0.5, 0.5] * 2, device)

    def vector(x):
        return t.tensor(x, device=device, dtype=t.float32)

    # Metric order follows calc(). Group order follows probe.plan().
    costs = vector([1.30, 1.40, 2.6, 1.6, 4.0, 0.75])
    importance = vector([1.0, 1.0, 0.70, 0.76])
    strength = vector([1.0, 0.4, 0.14, 0.17])
    target = vector([0.031, 0.015, 0.004, 0.005])
    slack = vector([0.003, 0.006, 0.002, 0.004, 0.009, 0.002])

    def batch_step(ex, quant=False):
        x, z, g, q, y, out, det = t.split(ex, [m, n, 1, 1, 1, 1, 1], -1)
        y, out, g, det = (a[..., 0] for a in [y, out, g, det])
        agreement = ((z[..., 3] * 0.5 + 0.04) / 0.24).clamp(0.0, 1.0)
        f = (det / 0.82).clamp(0.0, 1.0)
        scale = (
            g
            * f
            * f
            * (3.0 - 2.0 * f)
            * 0.68
            * (1.0 - 0.15 * agreement**2 * (3.0 - 2.0 * agreement))
        )
        change = model(x, z).clamp(-cap, cap) * scale
        if quant:
            # Straight-through estimate of the final luma code.
            change = change + ((change + q[..., 0]).round() - change).detach()
        e = out - y
        base, c0 = calc(e, y, dx, dy)
        new, c1 = calc(e + change, y, dx, dy)
        ratio = (new - base) / base.clamp_min(0.035)
        delta = c1 - c0
        loss = ((ratio + 6.0 * (ratio + slack).relu().square()) * costs).sum(1)
        loss -= contrast * strength * delta
        loss += (
            400.0 * (target - delta).relu().square()
            + 110.0 * (delta - target - 0.003).relu().square()
        )
        penalty = (change[:, :, 4:] - change[:, :, :-4]).square().flatten(1).mean(1)
        loss += 0.15 * penalty / base[:, 2].clamp_min(0.3)
        cost = (loss * importance).sum()
        cost += (
            0.00036 * model.l.weight.square().sum()
            + 0.00018 * model.g.weight.square().sum()
        )
        return cost

    for i in range(steps):
        idx = t.randint(0, data.size(1), size=(data.size(0), batch), device=device)
        ex = data[group, idx].float()
        opt.zero_grad(set_to_none=True)
        loss = batch_step(ex, i >= steps * 4 // 5)
        loss.backward()
        t.nn.utils.clip_grad_norm_(model.parameters(), 0.74)
        opt.step()
        sched.step()

    return {
        "left": model.l.weight.detach().cpu().numpy().T.tolist(),
        "right": model.g.weight.detach().cpu().numpy().tolist(),
        "meta": {
            "arch": "split",
            "rank": rank,
            "flags": "r",
            "taps": m,
            "context": n,
            "step": steps,
            "cap": cap,
            "contrast": contrast,
            "seed": seed,
        },
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("folder", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument("--device", choices=("cpu", "cuda"), default="cpu")
    ap.add_argument(
        "--verify",
        action="store_true",
        help="require the archived fit down to the last weight",
    )
    args = ap.parse_args()
    t.set_num_threads(1)
    if args.device == "cuda":
        t.backends.cuda.matmul.allow_tf32 = True
    weights = fit(training_data(args.folder, t.device(args.device)))
    args.output.write_text(json.dumps(weights, sort_keys=True, allow_nan=False) + "\n")

    if args.verify and weights != probe.profile()["fit"]:
        raise ValueError("weights differ from the reference device and runtime")


if __name__ == "__main__":
    main()
