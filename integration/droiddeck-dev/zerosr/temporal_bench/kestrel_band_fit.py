"""Refit one scale projection over matched 702p, 720p and 738p sequences.

The upper-scale weights initialize the two matrices. Two additional
inputs per context row encode area and signed horizontal travel.
They start at zero. Only these 184
coefficients change. The loss measures the difference from the same
six-product motion estimate, including its frozen oblique adaptation.
The exact area ramp, cap and quantization apply before scoring.
"""

import argparse
import json
from pathlib import Path

import torch as t

import kestrel_angle as angle
import kestrel_fit as base

STEPS = 1900
VIEWS = 4


def data(near, wide, device):
    """Group by input size, footprint and sign. Never shuffle the time axis."""
    rows = []
    for folder, first in ((near, 16), (near, 0), (wide, 0)):
        meta = json.loads((folder / "probe.json").read_bytes())
        angle.validate(meta, wide=folder == wide, near=folder == near)
        for j in range(first, first + 16, VIEWS):
            group = [
                base.features(base.load(folder, i, meta["records"][i]), "cpu")
                for i in range(j, j + VIEWS)
            ]
            rows.append(t.cat(group))
    return t.stack(rows).to(device)


def fit(samples):
    if (
        samples.ndim != 6
        or samples.shape[0] != 12
        or samples.shape[1] < 1
        or samples.shape[2] != 12
        or min(samples.shape[3:5]) < 5
        or samples.shape[5] != 49
    ):
        raise ValueError(
            "expected 12 motion groups with 12 frames and 49 features per pixel"
        )
    device = samples.device

    def vec(x):
        return t.tensor(x, device=device, dtype=t.float32)

    t.manual_seed(350)
    model = base.Block(20, 26, 4).to(device)
    initial = angle.scale_profile()["weights"]
    with t.no_grad():
        model.l.weight.copy_(vec(initial["left"]))
        model.g.weight.zero_()
        model.g.weight[:, :24].copy_(vec(initial["right"]))
    core = angle.probe.profile()["fit"]
    left = vec(core["left"])
    right = vec(core["right"]).T
    diag = vec(angle.profile()["weights"]).T
    rows = t.arange(12, device=device)[:, None]
    dx, dy = (
        base.adj([angle.scale_plan(i * 4)[1][axis] for i in range(4)] * 3, device)
        for axis in (0, 1)
    )
    area = (
        vec([(h / 1080.0) ** 2 for h in (702, 720, 738)])
        .repeat_interleave(4)
        .view(12, 1, 1, 1, 1)
    )
    axis = ((area - 0.42) / 0.05).clamp(0.0, 1.0)
    axis = 2.0 * axis * axis * (3.0 - 2.0 * axis) - 1.0
    blend = ((area - 0.405) / (0.475 - 0.405)).clamp(0.0, 1.0)
    blend = blend * blend * (3.0 - 2.0 * blend)
    opt = t.optim.AdamW(
        model.parameters(), lr=0.0019, weight_decay=0.0007, fused=device.type == "cuda"
    )
    schedule = t.optim.lr_scheduler.CosineAnnealingLR(opt, STEPS, 0.00007)
    # Each size has two sharp directions followed by two area
    # directions. Emphasize the centre of the scale transition.
    weights = vec([13.0, 4.0, 5.0, 2.0, 29.0, 4.0]).expand(12, 6).clone()
    weights[:, 2] = vec([6.0, 6.0, 6.0, 6.0, 18.0, 10.35, 6.0, 6.0, 6.0, 6.0, 6.0, 6.0])
    margin = vec([0.003, 0.002, 0.001, 0.003, 0.006, 0.0004])
    goal = vec(
        [
            0.003,
            0.00245,
            0.001,
            0.001,
            0.007,
            0.007,
            0.001,
            0.001,
            0.012,
            0.007,
            0.002,
            0.001,
        ]
    )
    reward = vec([1.0, 0.2, 0.12, 0.12] * 3)
    contribution = vec([1.0, 1.0, 0.63, 0.52] * 3) * vec(
        [0.65, 1.0, 1.25]
    ).repeat_interleave(4)

    def loss(data, quant):
        x, z, g, q, y, out, _ = t.split(data, [20, 24, 1, 1, 1, 1, 1], -1)
        g, q, y, out = (a[..., 0] for a in (g, q, y, out))
        tilt = ((z[..., 20:22].abs().amin(-1, keepdim=True) - 0.56) / 0.16).clamp(
            0.0, 1.0
        )
        tilt = tilt * tilt * (3.0 - 2.0 * tilt)
        bias = z[..., [0, 20, 3, 7]]
        a = x @ left + (x[..., 12:16] * tilt) @ diag[4:]
        b = z @ right + (bias * tilt) @ diag[:4]
        raw = (a * b.relu()).sum(-1)
        u = model.l(x.contiguous())
        # The shader uses smoothstep(.42,.47,area) and travel.x.
        density = bias[..., :2] * axis[..., None]
        v = model.g(t.cat([z, density], -1))
        delta = blend * (1.0 - tilt[..., 0]) * (u * v.relu()).sum(-1)

        def score(c):
            value = c.clamp(-7.0, 7.0) * g
            if quant:
                value = value + ((value + q).round() - value).detach()
            return base.calc(out - y + value, y, dx, dy)

        old, old_contrast = score(raw)
        new, contrast = score(raw + delta)
        r = (new - old) / old.clamp_min(0.045)
        detail = contrast - old_contrast
        penalty = ((r + 34.0 * (r + margin).relu().square()) * weights).sum(1)
        penalty += 900.0 * (r[:, 2] + 0.002).relu().square()
        penalty += 0.0 * (r[:, 4] + 0.008).relu().square()
        penalty += (
            9400.0 * (goal - detail).relu().square()
            - 16.0 * reward * detail
            + 2600.0 * (detail - goal - 0.002).relu().square()
        )
        return (contribution * penalty).sum() + 0.002 * (
            model.l.weight.square().sum() + model.g.weight.square().sum()
        )

    for i in range(STEPS):
        ids = t.randint(0, samples.size(1), (12, 10), device=device)
        opt.zero_grad(set_to_none=True)
        value = loss(samples[rows, ids].float(), i >= STEPS * 4 // 5)
        value.backward()
        t.nn.utils.clip_grad_norm_(model.parameters(), 0.64)
        opt.step()
        schedule.step()
    return {
        "left": model.l.weight.detach().cpu().tolist(),
        "right": model.g.weight.detach().cpu().tolist(),
    }


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("near", type=Path)
    cli.add_argument("wide", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--device", choices=("cpu", "cuda"), default="cpu")
    cli.add_argument("--verify", action="store_true")
    args = cli.parse_args()
    t.set_num_threads(1)
    if args.device == "cuda":
        t.backends.cuda.matmul.allow_tf32 = True
    result = fit(data(args.near, args.wide, t.device(args.device)))
    args.output.write_text(json.dumps(result, allow_nan=False) + "\n")
    if args.verify and result != angle.band_profile()["weights"]:
        raise ValueError("multi-scale projection differs from the archived fit")
