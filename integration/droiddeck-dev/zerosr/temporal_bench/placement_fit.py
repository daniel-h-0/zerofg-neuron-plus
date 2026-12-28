"""Learn how much of the four-sample placement to use on a stationary patch."""

import argparse
import math
from pathlib import Path

import numpy as np
import torch
from placement_data import MODES, SCENES, TRAIN, N, P
from torch import nn
from torch.nn import functional as F

SEED = 89032
BATCH = 160
STEPS = 12500
RATE = 0.0038
MIX = (6, 4, 2, 3, 4, 4, 4)


def features(v):
    """L and P are lumas relative to the same bilinear mean, in code levels.

    Add the three basis terms with unit gains to recover the sharp
    position-weighted sample minus the bilinear mean. Zero gains recover
    the plain mean. Permuting the four observations together cannot
    change either the features or the basis.
    """
    linear, placed, w = v[..., :4], v[..., 4:8], v[..., 8:12]
    w = w / w.sum(-1, keepdim=True)
    delta = placed - linear
    shift = delta.mean(-1)
    light = (linear * w).sum(-1)
    diff = (delta * w).sum(-1) - shift
    level = linear.abs().mean(-1)
    change = delta.abs().mean(-1)
    inv = 1.0 / (1.0 + level + change)
    basis = torch.stack([shift, light, diff], -1)
    x = torch.stack(
        [
            v[..., 12],
            level * inv,
            change * inv,
            level / (level + 5.0),
            change / (change + 2.5),
            2.0 * shift.abs() * inv,
            2.0 * light.abs() * inv,
            2.0 * diff.abs() * inv,
        ],
        -1,
    )
    return x, basis


class Placement(nn.Module):
    def __init__(self):
        super().__init__()
        self.head = nn.Linear(8, 4)
        self.out = nn.Linear(4, 3)
        with torch.no_grad():
            self.head.bias.fill_(0.08)
            self.out.weight.mul_(0.13)
            self.out.bias.fill_(0.8)

    def forward(self, x):
        return self.out(F.relu(self.head(x))).clamp(-0.5, 2.25)


def guarded(patches, fitted):
    """Apply the display guards to the three gains, in 8-bit training units.

    This is the stationary reconstruction before blending with the moving
    estimate. A phase can have a different flat colour without furnishing
    any evidence for a position-dependent weight.
    """

    def smooth(a, b, x):
        t = ((x - a) / (b - a)).clamp(0.0, 1.0)
        return t.square() * (3.0 - 2.0 * t)

    linear = patches[..., :4]
    delta = patches[..., 4:8] - linear
    change = delta.abs().mean(-1)
    level = linear.abs().mean(-1)
    signal = smooth(0.06, 0.28, change / (0.007 * 255 + level))
    near = 0.75 * smooth(0.46, 0.82, patches[..., 12])
    return signal[..., None] * torch.lerp(
        fitted, torch.ones_like(fitted), near[..., None]
    )


def high(x):
    return x[..., 1:-1, 1:-1] - 0.25 * (
        x[..., 1:-1, 2:] + x[..., 1:-1, :-2] + x[..., 2:, 1:-1] + x[..., :-2, 1:-1]
    )


def rms(x):
    return (x.square().mean((-1, -2), keepdim=True) + 1.0e-5).sqrt()


def texture(display, truth):
    """Separate fine structure aligned to the target from spurious energy."""
    a = high(display)
    g = high(truth)
    gain = (a * g).mean((-1, -2), keepdim=True) / (
        g.square().mean((-1, -2), keepdim=True) + 0.02
    )
    return gain, rms(a - gain * g)


def objective(net, patches):
    x, basis = features(patches)
    p = (net(x) * basis).sum(-1)
    target, truth = patches[..., 13], patches[..., 14]
    err = p - target
    level = target.square().mean((1, 2), keepdim=True)
    soft = (1.0 + level / 16.0).pow(-0.5)

    def piece(e):
        return (((e.square() + 0.04).sqrt() + 0.34 * 0.05 * e.square()) * soft).mean()

    loss = piece(err) + 0.42 * piece(high(err))
    dc = truth - target
    gain, extra = texture(p + dc, truth)
    gain0, extra0 = texture(basis.sum(-1) + dc, truth)
    # A blur can remove noise by giving up genuine lines. Penalise both
    # that loss and new uncorrelated texture relative to unit placement.
    keep = ((gain - gain0).clamp(max=0.0).abs() * rms(high(truth)) * soft).mean()
    excess = ((extra - extra0).relu() * soft).mean()
    loss = loss + 1.69 * excess + 0.14 * keep
    return loss + 0.23 * (rms(err) * soft).mean()


def read(where, ids):
    data = np.stack([np.load(where / f"{i:03}.npy") for i in ids])
    if (
        data.shape != (len(ids), MODES, N, P, P, 15)
        or data.dtype != np.float16
        or not np.isfinite(data).all()
    ):
        raise ValueError("invalid placement dataset")
    return torch.from_numpy(data).cuda()


@torch.no_grad()
def evaluate(net, validation):
    """Development scenes are never sampled by the optimizer."""
    print("mode    fitted RMS   unit RMS   guarded RMS")
    for mode, patches in enumerate(validation):
        sse = torch.zeros(3, device=patches.device)
        for batch in patches.split(1536):
            v = batch.float()
            x, basis = features(v)
            target = v[..., 13]
            gains = net(x)
            fitted = (gains * basis).sum(-1)
            display = (guarded(v, gains) * basis).sum(-1)
            outputs = torch.stack((fitted, basis.sum(-1), display))
            sse += (outputs - target).square().sum((1, 2, 3))
        fitted, unit, display = (sse / (len(patches) * P * P)).sqrt().tolist()
        print(f"{mode:4} {fitted:12.5f} {unit:10.5f} {display:13.5f}")


def fit(directory):
    torch.set_num_threads(1)
    torch.manual_seed(SEED)
    data = read(directory, range(TRAIN)).flatten(0, 2)
    validation = (
        read(directory, range(TRAIN, SCENES)).permute(1, 0, 2, 3, 4, 5).flatten(1, 2)
    )
    model = Placement().cuda()
    lr = torch.tensor(RATE, device="cuda")
    opt = torch.optim.AdamW(
        model.parameters(), lr=lr, fused=True, capturable=True, weight_decay=0.003
    )
    mix = torch.tensor([i for i, n in enumerate(MIX) for _ in range(n)], device="cuda")

    def step():
        opt.zero_grad(set_to_none=True)
        mode = mix[torch.randint(len(mix), (BATCH,), device="cuda")]
        index = (
            torch.randint(TRAIN, (BATCH,), device="cuda") * MODES + mode
        ) * N + torch.randint(N, (BATCH,), device="cuda")
        loss = objective(model, data[index].float())
        loss.backward()
        opt.step()
        return loss

    # Warm up on a private stream before graph capture.
    stream = torch.cuda.Stream()
    stream.wait_stream(torch.cuda.current_stream())
    with torch.cuda.stream(stream):
        for _ in range(6):
            step()
    torch.cuda.current_stream().wait_stream(stream)
    graph = torch.cuda.CUDAGraph()
    with torch.cuda.graph(graph):
        result = step()
    for t in range(STEPS):
        if t % 100 == 0:
            lr.fill_(RATE * (0.09 + 0.91 * math.cos(t / STEPS * math.pi * 0.5) ** 2))
        graph.replay()
        if (t + 1) % 5000 == 0 or t + 1 == STEPS:
            if not torch.isfinite(result):
                raise ValueError("non-finite placement loss")
            print("loss", t + 1, float(result.detach()))
    evaluate(model, validation)
    return {k: v.cpu().numpy() for k, v in model.state_dict().items()}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data", type=Path)
    parser.add_argument("model", type=Path)
    args = parser.parse_args()
    np.savez(args.model, **fit(args.data))
