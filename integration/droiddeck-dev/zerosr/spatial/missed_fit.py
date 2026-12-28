"""Fit the spatial fallback for a missing NPU response.

The seven terms use only four source texels and the five bilinear
samples already in zsr_out.frag. Ground truth and the frozen student
are needed only during the fit. The shader uses one set of constants.
"""

import argparse
import hashlib
import json
from pathlib import Path

import distill
import knots
import numpy as np
import torch

TERMS = (
    "along",
    "slope",
    "bend",
    "rough_bend",
    "rough_edge",
    "rough_lap",
    "cross",
)
SEED = 512251
BATCH = 96
STEPS = 1152
PAIR = 1.25
TRUTH = 0.14


def features(low, px, py, qx, qy):
    """Symmetric scalar terms. The displacement and each phase are continuous per axis."""
    c, a, b, d, e = knots._samples(low[:, None], px, py, None)[:, 0].unbind(1)
    ix, iy = px.floor().long()[:, None], py.floor().long()[:, :, None]
    index = torch.arange(len(low), device=low.device)[:, None, None]
    h, w = low.shape[-2:]
    tl, tr, bl, br = [
        low[index, (iy + j).clamp(0, h - 1), (ix + i).clamp(0, w - 1)]
        for j in (0, 1)
        for i in (0, 1)
    ]
    x, y = px[:, None] - ix, py[:, :, None] - iy
    fx, fy = 4 * x * (1 - x), 4 * y * (1 - y)
    gx, gy = 0.5 * (b - a), 0.5 * (e - d)
    dx, dy = c - 0.5 * (a + b), c - 0.5 * (d + e)
    sx, sy = torch.lerp(tr - tl, br - bl, y), torch.lerp(bl - tl, br - tr, x)
    bend = 0.5 * (fx * dx + fy * dy)
    edge = 0.5 * ((2 * x - 1) * fx * sx + (2 * y - 1) * fy * sy)
    lap = 0.5 * (dx + dy)
    mx, my = fx * sx.abs(), fy * sy.abs()
    local = mx + my
    norm = 0.10 + ((dx.abs() + dy.abs()) + gx.abs() + gy.abs())
    diff = fx * (sx - gx).abs() + fy * (sy - gy).abs()
    # A smooth ramp has no curvature and both estimates of slope agree.
    gate = ((dx.abs() + dy.abs() + diff) * 25).clamp(0, 1)
    cross = tl + br - tr - bl
    terms = [
        (fx * dx - fy * dy) * (gy.abs() - gx.abs()) / norm,
        edge * ((gx.abs() + gy.abs()) / norm) * gate,
        bend * local / (norm + local),
        bend * diff / norm,
        edge * diff / norm,
        lap * diff / norm,
        cross * (fx * fy) * gx * gy / (norm * norm),
    ]
    taper = (8 * (1 - 0.5 * (qx + qy))).clamp(0, 1)
    return [f * taper for f in terms]


def fit(stats, pair=PAIR, truth=TRUTH):
    """Regularized least squares on individual pixels and paired phase differences."""
    gram = stats[0] + pair * stats[1]
    n = len(TERMS)
    system = gram[:n, :n]
    target = gram[:n, n:] @ np.array([0.12, 0.88 - truth, truth])
    regularizer = 0.00035 * np.diag(np.diag(system)) + 1e-11 * np.eye(n)
    return np.linalg.solve(system + regularizer, target)


@torch.no_grad()
def estimate(data, weights, device, steps=STEPS):
    torch.set_num_threads(1)
    torch.manual_seed(SEED)
    with np.load(weights) as archive:
        model = distill.load(archive, device).requires_grad_(False)
    if model.shape != distill.NPU5_SHAPE:
        raise ValueError("expected the mixed-width 5x5 NPU checkpoint")
    mix = distill.RECIPES["npu5-curve"].sources()
    sources = {n: (p, 0.0, c, 0.0) for n, (p, _, c, _) in mix.items()}
    pairs = distill.Pairs(data, BATCH, device, sources)
    normal = phase = count = 0
    for _ in range(steps):
        low, truth, px, py, qx, qy, level, _ = pairs.sample()
        low = (low * 255).round() / 255
        corr = distill.correction(
            model, low, px, py, qx, qy, 0.0 * level, distill.NPU5_SPANS
        )
        base = knots.base(low, px, py)
        terms = features(low, px, py, qx, qy)
        terms.extend([corr, knots.base(low, px, py, corr) - base, truth - base])
        x = torch.stack(terms).flatten(1)
        y = x.reshape(len(terms), len(low), -1)
        dy = (y[:, ::2] - y[:, 1::2]).flatten(1)
        normal = normal + (x @ x.T).double()
        phase = phase + (dy @ dy.T).double()
        count += x.shape[1]
    stats = np.stack([normal.cpu().numpy() / count, 2 * phase.cpu().numpy() / count])
    return count, stats


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("data", type=Path)
    p.add_argument("weights", type=Path)
    p.add_argument("--device", default="cuda")
    a = p.parse_args()
    count, stats = estimate(a.data, a.weights, a.device)
    print(
        json.dumps(
            {
                "model": hashlib.sha256(a.weights.read_bytes()).hexdigest(),
                "pixels": count,
                "terms": TERMS,
                "seed": SEED,
                "pair": PAIR,
                "truth": TRUTH,
                "moments": stats.tolist(),
                "coefficients": fit(stats).tolist(),
            },
            allow_nan=False,
            separators=(",", ":"),
        )
    )


if __name__ == "__main__":
    main()
