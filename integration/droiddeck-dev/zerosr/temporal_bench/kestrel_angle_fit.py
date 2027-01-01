"""Refit the oblique component with the first six projections frozen.

Regress only changes to the per-frame residual. Penalize independent
detail and errors after aligning neighboring frames or a four-frame
cycle. A straight-through estimator simulates rounding at the end.
"""

import argparse
import json
from pathlib import Path

import torch as t
from torch import nn

import kestrel_angle as angle
import kestrel_fit as base

STEPS = 1750


def data(folder, device):
    meta = json.loads((folder / "probe.json").read_bytes())
    angle.validate(meta)
    parts = []
    for group in range(4):
        start = angle.SHEETS * group
        rows = [
            base.features(base.load(folder, i, meta["records"][i]), "cpu")
            for i in range(start, start + angle.SHEETS)
        ]
        parts.append(t.cat(rows).to(device))
    return t.stack(parts)


def fit(examples):
    device = examples.device
    t.manual_seed(277)

    def vector(values):
        return t.tensor(values, device=device, dtype=t.float32)

    pinned = angle.probe.profile()["fit"]
    left = vector(pinned["left"])
    right = vector(pinned["right"]).T
    weights = nn.Parameter(t.zeros((8, 6), device=device))
    optimizer = t.optim.AdamW(
        [weights], lr=0.0085, weight_decay=0.0005, fused=device.type == "cuda"
    )
    decay = t.optim.lr_scheduler.CosineAnnealingLR(optimizer, STEPS, 0.00010)
    idx = t.arange(4, device=device)[:, None]
    dx, dy = (
        base.adj([angle.plan(angle.SHEETS * g)[1][j] for g in range(4)], device)
        for j in range(2)
    )
    costs = vector([2.0, 2.9, 3.3, 1.6, 3.5, 0.94])
    impact = vector([1.0, 1.0, 0.61, 0.61])
    target = vector([0.030, 0.026, 0.004, 0.004])
    value = vector([1.0, 1.13, 0.10, 0.10])
    slack = vector([0.005, 0.003, 0.004, 0.005, 0.006, 0.001])

    def step(batch, quant):
        x, z, g, q, y, out, _ = t.split(batch, [20, 24, 1, 1, 1, 1, 1], -1)
        y, out, g = (j[..., 0] for j in [y, out, g])
        a, b = x @ left, z @ right
        # Fade out when either component is too small. The four
        # extra signals are residual, bend, previous detail and Laplacian.
        tilt = ((z[..., 20:22].abs().amin(-1, keepdim=True) - 0.56) / 0.16).clamp(0, 1)
        tilt = tilt * tilt * (3 - 2 * tilt)
        ctx = tilt * z[..., [0, 20, 3, 7]]
        a = a + (x[..., 12:16] * tilt) @ weights[4:]
        b = b + ctx @ weights[:4]
        correction = (a * b.relu()).sum(-1).clamp(-7.0, 7.0) * g
        if quant:
            correction = (
                correction + ((correction + q[..., 0]).round() - correction).detach()
            )
        e = out - y
        old, c0 = base.calc(e, y, dx, dy)
        new, c1 = base.calc(e + correction, y, dx, dy)
        r = (new - old) / old.clamp_min(0.035)
        delta = c1 - c0
        loss = ((r + 10.0 * t.relu(r + slack).square()) * costs).sum(1)
        loss += (
            -19.0 * value * delta
            + 680 * (target - delta).relu().square()
            + 120 * (delta - target - 0.006).relu().square()
        )
        return (impact * loss).sum() + 0.003 * weights.square().sum()

    for i in range(STEPS):
        ids = t.randint(0, examples.size(1), size=(4, 18), device=device)
        optimizer.zero_grad(set_to_none=True)
        loss = step(examples[idx, ids].float(), i >= 4 * STEPS // 5)
        loss.backward()
        t.nn.utils.clip_grad_norm_([weights], 0.42)
        optimizer.step()
        decay.step()
    return weights.T.detach().cpu().tolist()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--device", choices=("cpu", "cuda"), default="cpu")
    parser.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    t.set_num_threads(1)
    if args.device == "cuda":
        t.backends.cuda.matmul.allow_tf32 = True
    result = fit(data(args.folder, t.device(args.device)))
    args.output.write_text(json.dumps(result, allow_nan=False) + "\n")
    if args.verify and result != angle.profile()["weights"]:
        raise ValueError("angle weights differ from the archived fit")
