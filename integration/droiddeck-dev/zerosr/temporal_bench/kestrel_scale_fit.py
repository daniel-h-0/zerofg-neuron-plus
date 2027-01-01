"""Fit the Kestrel correction toward the upper end of the scale range.

Regress only changes to the per-frame residual. Penalize independent
detail and errors after aligning neighboring frames or a four-frame
cycle. A straight-through estimator simulates rounding at the end.
"""

import argparse
import json
from pathlib import Path

import torch as t

import kestrel_angle as angle
import kestrel_fit as base

STEPS = 2550


def data(folder, device):
    meta = json.loads((folder / "probe.json").read_bytes())
    angle.validate(meta, wide=True)
    parts = []
    for group in range(4):
        start = 4 * group
        rows = [
            base.features(base.load(folder, i, meta["records"][i]), "cpu")
            for i in range(start, start + 4)
        ]
        parts.append(t.cat(rows).to(device))
    return t.stack(parts)


def fit(samples):
    """Train a rank-four correction. Freeze the base and angle products."""
    d = samples.device
    steps = STEPS
    t.manual_seed(308)

    def vec(values):
        return t.tensor(values, device=d, dtype=t.float32)

    pinned = angle.probe.profile()["fit"]
    left, right = vec(pinned["left"]), vec(pinned["right"]).T
    diag = vec(angle.profile()["weights"]).T
    model = base.Block(20, 24, 4).to(d)
    opt = t.optim.AdamW(
        model.parameters(), lr=0.006, weight_decay=0.0007, fused=d.type == "cuda"
    )
    rate = t.optim.lr_scheduler.CosineAnnealingLR(opt, steps, 0.0001)
    idx = t.arange(4, device=d)[:, None]
    dx, dy = (
        base.adj([angle.scale_plan(g * 4)[1][j] for g in range(4)], d) for j in range(2)
    )
    costs = vec([2.5, 4.0, 4.5, 1.9, 15.0, 2.5])
    limits = vec([0.004, 0.002, 0.001, 0.003, 0.010, 0.0005])
    reward = vec([1.0, 0.31, 0.14, 0.14])
    target = vec([0.017, 0.002, 0.003, 0.002])
    contribution = vec([1.0, 0.45, 0.60, 0.45])

    def step(ex, quant):
        x, z, g, q, y, out, _ = t.split(ex, [20, 24, 1, 1, 1, 1, 1], -1)
        g, q, y, out = (j[..., 0] for j in [g, q, y, out])
        tilt = ((z[..., 20:22].abs().amin(-1, keepdim=True) - 0.56) / 0.16).clamp(0, 1)
        tilt = tilt * tilt * (3 - 2 * tilt)
        a = x @ left + (x[..., 12:16] * tilt) @ diag[4:]
        h = z @ right + (z[..., [0, 20, 3, 7]] * tilt) @ diag[:4]
        raw = (a * h.relu()).sum(-1)
        u = model.l(x.contiguous())
        v = model.g(z.contiguous())
        delta = (1.0 - tilt[..., 0]) * (u * v.relu()).sum(-1)

        def err(c):
            value = c.clamp(-7.0, 7.0) * g
            if quant:
                value = value + ((value + q).round() - value).detach()
            return base.calc(out - y + value, y, dx, dy)

        m, c = err(raw)
        n, c1 = err(raw + delta)
        r = (n - m) / m.clamp_min(0.045)
        detail = c1 - c
        loss = ((r + 28.0 * (r + limits).relu().square()) * costs).sum(1)
        loss += (
            3650.0 * (target - detail).relu().square()
            - 18.0 * reward * detail
            + 1850.0 * (detail - target - 0.002).relu().square()
        )
        return (contribution * loss).sum() + 0.002 * (
            model.l.weight.square().sum() + model.g.weight.square().sum()
        )

    for i in range(steps):
        ids = t.randint(0, samples.size(1), size=(4, 18), device=d)
        opt.zero_grad(set_to_none=True)
        loss = step(samples[idx, ids].float(), i >= 4 * steps // 5)
        loss.backward()
        t.nn.utils.clip_grad_norm_(model.parameters(), 0.44)
        opt.step()
        rate.step()
    return {
        "left": model.l.weight.detach().cpu().tolist(),
        "right": model.g.weight.detach().cpu().tolist(),
    }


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
    if args.verify and result != angle.scale_profile()["weights"]:
        raise ValueError("scale weights differ from the archived fit")
