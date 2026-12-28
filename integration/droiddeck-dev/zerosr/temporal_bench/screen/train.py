"""Fit the post-only screen classifier. The model sees green taps and phase differences."""

import argparse
from pathlib import Path

import numpy as np
import torch
from torch import nn

from screen_features import CHECK, TRAIN, border_penalty


def sets(data, ids):
    allx = []
    ally = []
    for i in ids:
        file = data / f"f{i:03}.npz"
        with np.load(file) as z:
            xx = z["x"]
            labels = z["meta"]
            if (
                not len(xx)
                or xx.shape != (len(labels), 36)
                or not np.isfinite(xx).all()
                or labels.shape != (len(xx), 8)
                or labels.dtype != np.uint8
                or xx.dtype != np.float32
                or (labels[:, 6] > 2).any()
                or (labels[:, 7] > 3).any()
            ):
                raise ValueError(f"invalid feature block {i}")
            allx.append(xx)
            ally.append(labels)
    return torch.tensor(np.vstack(allx)), torch.tensor(np.vstack(ally), dtype=torch.float32)


def build(n=24):
    return nn.Sequential(
        nn.Linear(36, n), nn.LeakyReLU(0.0625), nn.Linear(n, 8), nn.LeakyReLU(0.0625), nn.Linear(8, 1)
    )


def objective(meta):
    peak, wide, last, level, delta, change, kind, _phase = meta.T
    pos = (kind == 1) & (wide > 40) & (level >= 9) & ((delta >= 8) | (change >= 10))
    hard = (level >= 30) & (wide > 25) & (delta >= 14)
    wt = torch.where(
        pos,
        0.65 + 1.7 * (change > 30) + 1.0 * hard + 1.0 * (peak > 64),
        0.5 + 1.5 * hard + 1.25 * (kind == 2) + 1.0 * (level > 30),
    )
    wt = torch.where((kind == 1) & (wide < 9) & (last >= 24), wt * 0.2, wt)
    wt = torch.where((kind == 1) & (wide > 17) & ~pos, wt * 0.05, wt)
    # Changing glyphs occupy very few cells even in a caption. Balance
    # their cost against uncovered, projected and newly vacated cells.
    keep = 1.0 + 1.5 * (change >= 12) + 3.0 * (change >= 50) + 1.25 * (peak >= 60)
    skip = 1.0 + 2.0 * (kind == 0) + 1.75 * (kind == 2) + 1.5 * ((last >= 48) & (wide < 20))
    wt = wt * torch.where(pos, keep, skip)
    return pos.float(), wt


def fit(data, output, steps=22500):
    torch.set_num_threads(1)
    torch.set_num_interop_threads(1)
    torch.manual_seed(7019)
    x, y = sets(data, TRAIN)
    xx, yy = sets(data, CHECK)
    target, wt = objective(y)
    print("examples", x.shape, "positives", target.mean().item(), flush=True)
    net = build()
    opt = torch.optim.AdamW(net.parameters(), lr=0.006, weight_decay=0.0007)
    for step in range(steps):
        ix = torch.randint(len(x), (1024,))
        lr = 0.006 * (0.06 + 0.47 * (1.0 + np.cos(np.pi * step / steps)))
        opt.param_groups[0]["lr"] = float(lr)
        logits = net(x[ix]).flatten()
        loss = nn.functional.binary_cross_entropy_with_logits(logits, target[ix], weight=wt[ix])
        opt.zero_grad(set_to_none=True)
        loss.backward()
        opt.step()
        if step % 1000 == 0 or step == steps - 1:
            with torch.no_grad():
                z = net(xx).flatten()
                peak, wide, last, level, delta, change, kind, _phase = yy.T
                groups = {
                    "fixed": (kind == 1) & (peak > 60) & (delta > 50),
                    "change": (kind == 1) & (peak > 60) & (change > 50),
                    "blink": (kind == 1) & (last > 60) & (wide < 20),
                    "shift": (kind == 2) & (peak > 60) & (delta > 50),
                    "world": (kind == 0) & (level > 28),
                }
                print(
                    step,
                    round(loss.item(), 4),
                    {
                        k: [round((z[mask] > v).float().mean().item(), 4) for v in (0, 2, 4, 6)]
                        for k, mask in groups.items()
                    },
                    flush=True,
                )
                if step == steps - 1:
                    adjusted = z - torch.from_numpy(border_penalty(xx.numpy()))
                    rates = {
                        k: round((adjusted[mask] > 2).float().mean().item(), 4)
                        for k, mask in groups.items()
                    }
                    print("guarded > 2", rates)
    with output.open("xb") as f:
        np.savez(f, **{k: v.detach().numpy() for k, v in net.state_dict().items()})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    fit(args.data, args.output)
