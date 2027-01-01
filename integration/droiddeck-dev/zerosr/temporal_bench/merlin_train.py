"""Refit the eight-term Merlin display projection from training captures.

Use one sampled sheet from each of twelve reference pans and twelve
extra fractional motions per update. Penalize lost contrast, excess
band energy, temporal aliasing and error in low-detail regions separately.
The published fit used CUDA, TF32 matrix multiplication and fused AdamW.
"""

import argparse
import json
from pathlib import Path

import kestrel_angle as angle
import kestrel_fit as base
import merlin_probe as probe
import torch as t
from torch import nn

PLAN = probe.PLAN


def plan(group):
    return probe.sample(group * 4 if group < 12 else probe.REFERENCE + group - 12)


def load(folder, device):
    """Check the capture order, program identities and tensor digests before fitting."""
    count = probe.probe.TILES
    size = (probe.COUNT, count, 12, 16, 16, 49)
    data = t.empty(size, dtype=t.float16, device=device)
    slots = []
    source = None
    for i in range(probe.COUNT):
        record = json.loads((folder / f"{i:02}.json").read_bytes())
        pair = (record["program"], record["worker"])
        if i == 0:
            source = pair
        if source != pair or [record["sample"], record["size"]] != json.loads(
            json.dumps(probe.sample(i))
        ):
            raise ValueError(f"changed training schedule at {i}")
        sample = base.load(folder, i, record)
        data[i].copy_(base.features(sample, "cpu"))
        slots.append(i // 4 if i < probe.REFERENCE else 12 + i - probe.REFERENCE)
    return data, slots


def smooth(z):
    x = z.clamp(0.0, 1.0)
    return x * x * (3.0 - 2.0 * x)


class Basis:
    def __init__(self, device):
        self.device = device

        def vec(a):
            return t.tensor(a, device=device, dtype=t.float32)

        self.vec = vec
        f = angle.probe.profile()["fit"]
        self.l = vec(f["left"])
        self.r = vec(f["right"]).T
        self.ex = vec(angle.profile()["weights"]).T
        small = angle.band_profile()["weights"]
        self.ml = vec(small["left"]).T
        self.mr = vec(small["right"]).T

    def prep(self, data):
        x, z, g, q, y, out, _ = t.split(data, [20, 24, 1, 1, 1, 1, 1], -1)
        g, q, y, out = (a[..., 0] for a in (g, q, y, out))
        tilt = smooth((z[..., 20:22].abs().amin(-1, keepdim=True) - 0.56) / 0.16)
        bias = z[..., [0, 20, 3, 7]]
        a = x @ self.l + (x[..., 12:16] * tilt) @ self.ex[4:]
        b = z @ self.r + (bias * tilt) @ self.ex[:4]
        raw = (a * b.relu()).sum(-1)
        aperture = self.blend * (1.0 - tilt[..., 0])
        z = t.cat((z, bias[..., :2] * self.axis[..., None]), -1)
        residual = (x @ self.ml * (z @ self.mr).relu()).sum(-1)
        return x.contiguous(), z, raw, aperture, residual, g, q, y, out


class Motion(Basis):
    def __init__(self, device, indices):
        super().__init__(device)
        places = [plan(i) for i in indices]
        self.dim = len(places)
        self.ds = [q[0][1] for q in places]
        self.dx, self.dy = (
            base.adj([step[j] for step in self.ds], device) for j in (0, 1)
        )
        area = self.vec([d[0] / 1920 * d[1] / 1080 for _, d in places]).view(
            -1, 1, 1, 1, 1
        )
        self.axis = 2.0 * smooth((area - 0.42) / 0.05) - 1.0
        self.blend = smooth((area - 0.405) / 0.07)
        self.win = smooth((area - 0.396) / 0.025) * (
            1.0 - smooth((area - 0.445) / 0.021)
        )
        self.cycles = self.vec([4 if i < 12 else 8 for i in indices])

    def choose(self, index):
        b = object.__new__(Motion)
        b.__dict__.update(self.__dict__)
        b.dx = tuple(w[index] for w in self.dx)
        b.dy = tuple(w[index] for w in self.dy)
        for j in ("cycles", "win", "blend", "axis"):
            setattr(b, j, getattr(self, j)[index])
        return b

    def terms(self, x):
        v = super().prep(x)
        tilt = smooth((v[1][..., 20:22].abs().amin(-1) - 0.56) / 0.16)
        return (*v, 1.0 - tilt)

    def metrics(self, x, cor, quant):
        (_, _, _, _, _, g, q, y, out, _) = x
        a = cor.clamp(-7.0, 7.0) * g
        if quant:
            a = a + ((a + q).round() - a).detach()
        e = out - y + a
        prev = e[..., :-1, :, :]
        u = (
            prev
            + (t.roll(prev, 1, -1) - prev) * self.dx[0]
            + (t.roll(prev, -1, -1) - prev) * self.dx[1]
        )
        v = (
            u
            + (t.roll(u, 1, -2) - u) * self.dy[0]
            + (t.roll(u, -1, -2) - u) * self.dy[1]
        )

        def mse(p):
            return p[..., 1:-1, 1:-1].square().flatten(1).mean(1)

        c4 = mse(e[..., 4:, :, :] - e[..., :-4, :, :])
        c8 = mse(e[..., 8:, :, :] - e[..., :-8, :, :])
        lap = base.lap(e)
        ref = base.lap(y)
        align = (ref * lap).flatten(1).mean(1)
        energy = ref.square().flatten(1).mean(1).clamp_min(0.015)
        power = lap.square().flatten(1).mean(1)
        noise = (lap.square() / (1.0 + ref.square() / 25.0)).flatten(1).mean(1)
        return t.stack(
            [
                mse(e),
                mse(e[..., 1:, :, :] - v),
                t.where(self.cycles == 4, c4, c8),
                power,
                power - align.square() / energy,
                noise,
            ],
            1,
        ), align / energy


class Learner(nn.Module):
    def __init__(self, b):
        super().__init__()
        self.l = nn.Linear(20, 8, bias=False)
        self.r = nn.Linear(30, 8, bias=False)
        self.to(b.device)
        with t.no_grad():
            self.l.weight.mul_(0.26)
            self.r.weight.mul_(0.48)
            self.r.weight[:, 26:].zero_()
            self.l.weight[:4].copy_(b.ml.T)
            self.r.weight[:4, :26].copy_(b.mr.T)

    def forward(self, b, p):
        x, z, raw, _, _, _, _, _, _, visible = p
        extra = z[..., 25:26] * z[..., [1, 3, 4, 7]]
        terms = self.l(x) * self.r(t.cat((z, extra), -1)).relu()
        return raw + visible * t.maximum(b.blend, b.win) * terms.sum(-1)

    def pack(self):
        return {
            "rank": 8,
            "kind": 2,
            "left": self.l.weight.detach().cpu().tolist(),
            "right": self.r.weight.detach().cpu().tolist(),
        }


def train(data, slots, steps=2300):
    if steps < 1 or len(slots) != probe.COUNT or len(data) != len(slots):
        raise ValueError("incomplete training plan")
    t.manual_seed(660728)
    dev = data.device
    whole = Motion(dev, list(range(12 + len(PLAN))))
    b = whole
    vec = b.vec
    ids = t.tensor(slots, device=dev, dtype=t.int64)
    hist = len(slots) - len(PLAN)
    count = hist // 12
    classes = t.arange(12, device=dev)
    model = Learner(b)
    opt = t.optim.AdamW(
        model.parameters(), lr=0.0048, weight_decay=0.001, fused=dev.type == "cuda"
    )
    anneal = t.optim.lr_scheduler.CosineAnnealingLR(opt, steps, 0.00012)
    focus = vec(
        [2.0, 2.1, 1.1, 1.1, 2.4, 2.4, 1.1, 1.1, 0.8, 0.9, 0.65, 0.65]
        + [0.5] * len(PLAN)
    )
    target = vec(
        [0.014, 0.014, 0.0, 0.0, 0.006, 0.006, 0.0, 0.0, 0.001, 0.001, 0.0, 0.0]
        + [0.0] * len(PLAN)
    )
    w = vec([10.0, 5.0, 18.0, 5.0, 10.0, 6.0]).repeat(whole.dim, 1)
    w[[2, 3, 6, 7], 0] = 32.0
    w[[2, 3, 6, 7], 1] = 12.0
    w[[4, 5], 4] = 18.0
    w[[2, 3, 4, 5], 2] = 36.0
    w[12:, 1] = 12.0
    w[12:, 2] = 20.0
    prices = vec(
        [
            7500.0,
            7700.0,
            5000.0,
            5300.0,
            9400.0,
            9400.0,
            5800.0,
            5500.0,
            4800.0,
            4800.0,
            3800.0,
            3800.0,
        ]
        + [2400.0] * len(PLAN)
    )
    tol = vec([0.0004, 0.0003, 0.002, 0.0005, 0.0007, 0.0004])
    for i in range(steps):
        # Balance the four training sheets against the single-sheet extra velocities.
        kx = t.randint(0, count, (12,), device=dev) + classes * count
        add = t.randint(0, len(PLAN), (12,), device=dev) + hist
        ix = t.cat((kx, add))
        ind = ids[ix]
        b = whole.choose(ind)
        patches = t.randint(0, data.size(1), (len(ix), 6), device=dev)
        opt.zero_grad(set_to_none=True)
        p = b.terms(data[ix[:, None], patches].float())
        # In the last 28% of training, backpropagate through rounded output.
        quant = i >= int(0.72 * steps)
        if quant:
            q = p[6]
            q = (q + 0.2 * (2.0 * t.rand_like(q) - 1.0) + 0.5).remainder(1.0) - 0.5
            p = (*p[:6], q, *p[7:])
        ref = p[2] + p[3] * p[4]
        new = model(b, p)
        m0, c0 = b.metrics(p, ref, quant)
        m1, c1 = b.metrics(p, new, quant)
        d = (m1 - m0) / m0.clamp_min(0.05)
        delta = (c1 - c0) / (1.0 + c0).clamp_min(0.42)
        cost = ((d + 24.0 * (d + tol).relu().square()) * w[ind]).sum(1)
        cost += 680.0 * (d[:, 2] + 0.001).relu().square()
        cost += (
            prices[ind] * (target[ind] - delta).relu().square()
            + 1250.0 * (delta - target[ind] - 0.008).relu().square()
        )
        value = (cost * focus[ind]).sum() + 0.001 * (
            model.l.weight.square().sum() + model.r.weight.square().sum()
        )
        value.backward()
        t.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
        opt.step()
        anneal.step()

    return model.eval()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("captures", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument("--device", choices=("cpu", "cuda"), default="cpu")
    args = ap.parse_args()
    if args.output.exists() or args.output.is_symlink():
        raise FileExistsError(args.output)
    t.set_num_threads(1)
    if args.device == "cuda":
        t.backends.cuda.matmul.allow_tf32 = True
    model = train(*load(args.captures, t.device(args.device)))
    with args.output.open("x") as out:
        json.dump(model.pack(), out, allow_nan=False, indent=2)
        out.write("\n")


if __name__ == "__main__":
    main()
