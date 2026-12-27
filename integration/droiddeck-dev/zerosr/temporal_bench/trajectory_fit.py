"""Learn a causal luma and history filter from short unrolled trajectories."""

import argparse
import math
import time
from pathlib import Path

import numpy as np
import torch
from torch import nn
from torch.nn import functional as F
from trajectories import CLIPS, L, P


def clip(v):
    return v.clamp(0, 1)


def lerp(a, b, t):
    return a + (b - a) * t


def smoothstep(lo, hi, x):
    t = clip((x - lo) / (hi - lo))
    return t * t * (3 - 2 * t)


def detail_weight(width, residual, energy, speed2, area):
    # Same output as the continuous path in jsr_acc.frag.
    detail = torch.maximum(smoothstep(.023, .060, width + .4 * residual.abs()),
                           smoothstep(.18, .75, energy + 2 * residual.abs()))
    return lerp(torch.maximum(detail, smoothstep(1., 4., speed2)), 1., smoothstep(.42, .67, area))


def visible_sample(previous, flow, mask):
    """Normalize over matching truth taps only. No gradient enters the labels."""
    b, t, h, w = previous.shape
    dx, dy = flow.unbind(-1)
    px = dx + torch.arange(w, device=flow.device)
    py = dy + torch.arange(h, device=flow.device)[:, None]
    left, top = px.floor(), py.floor()
    u, v = px - left, py - top
    values = previous.flatten(-2)
    total, mass = 0., 0.
    mask = mask.long()
    for k, coeff in enumerate(((1-u)*(1-v), u*(1-v), (1-u)*v, u*v)):
        xx, yy = left.long() + k % 2, top.long() + k // 2
        good = (xx >= 0) & (yy >= 0) & (xx < w) & (yy < h) & (((mask >> k) & 1) != 0)
        weight = good * coeff
        index = (yy*w + xx).clamp(0, w*h - 1).flatten(-2)
        total = total + weight * values.gather(-1, index).reshape(b, t, h, w)
        mass = mass + weight
    return total / mass.clamp_min(1.e-6), mass > 0


class Temporal(nn.Module):
    """Unroll the filter in jsr_acc.frag, including an 8-bit history between steps."""

    def __init__(self, hid, features=24, outputs=4):
        if outputs not in (4, 8):
            raise ValueError("expected four or eight gains")
        super().__init__()
        self.register_buffer(
            "scale", torch.tensor([255.0, 255.0, 255.0, 510.0])[None, :, None, None], persistent=False
        )
        self.register_buffer(
            "offset", torch.tensor([0.0, -128.0, -128.0, -128.0])[None, :, None, None], persistent=False
        )
        self.mix = nn.Sequential(nn.Linear(features, hid), nn.ReLU(), nn.Linear(hid, outputs))
        with torch.no_grad():
            self.mix[2].weight.mul_(0.08)
            self.mix[2].bias.zero_()

    def initialize(self, old):
        """An eight-output refit may start with the original four gates."""
        state = {k: torch.from_numpy(old[k]) for k in self.state_dict()}
        if self.mix[2].out_features == 8 and state["mix.2.bias"].shape == (4,):
            for name in ("mix.2.weight", "mix.2.bias"):
                v = state[name]
                state[name] = torch.cat([v, torch.zeros_like(v)])
        self.load_state_dict(state)

    def step(self, source, history):
        # Channels 0–13, 18 and 20–23 are available to the shader. 14–15 account
        # for moving crops. True displacement and the target in 16–17 and
        # 19 appear only in the objective. Current-picture colour in 24–28
        # needs no extra network inputs. Channel 29 is for the loss alone.
        current = source.shape[1] == 30
        yc, u, v, bend, lap, res, q, sq, lo, hi, hue, box, fx, fy = source[:, :14].unbind(1)
        area = source[:, 18]
        m, old_u, old_v, was = history.unbind(1)
        fracx = fx - fx.floor()
        fracy = fy - fy.floor()
        qh = fracx * (1 - fracx) + fracy * (1 - fracy)
        f2 = (fx**2 + fy**2).clamp_max(90)
        # The count includes this observation. Half a UNORM8 step keeps an
        # invalid history at zero after the motion pass packs its count.
        count = (box * 16 - 0.762).relu()
        trust = count / (count + 0.75)
        width = hi - lo
        scale = 1 / (width + 0.045)
        hp = qh * was
        d = m + hp
        chroma = (old_u - u).abs() + (old_v - v).abs()
        cut = (d - d.clamp(lo, hi)).abs()
        uvbreak = ((old_u - u).abs() - hue).relu() + ((old_v - v).abs() - hue).relu()
        support = clip(4 * count) * clip(1.12 - 5.5 * cut - 3.85 * uvbreak)
        detail = 1.
        if current:
            energy, along_u, along_v, bent_u, bent_v = source[:, 24:29].unbind(1)
            detail = detail_weight(width, res, energy, f2, area)
            res = res * detail
        local = yc + bend + res
        range2 = width * 2
        # Silence history features if the match fails. The two current-image
        # gains are still trainable from geometry, contrast and phase.
        edge, bias, asymmetry, drift = source[:, 20:24].unbind(1)
        inputs = torch.stack(
            [
                trust,
                clip(f2 * 3),
                clip(f2 * 0.012),
                qh * 2,
                area,
                q * 2,
                sq * 2,
                range2,
                (d - yc).abs() * scale * support,
                (d - local).abs() * scale * support,
                (d - yc - bend).abs() * scale * support,
                res.abs() * scale,
                lap.abs() * scale,
                bend.abs() * scale,
                was.abs() * scale * support,
                chroma * scale * support,
                edge * scale,
                bias * scale,
                asymmetry * scale,
                drift * scale,
                (was - 2.25 * area * lap).abs() * scale * support,
                (d - local).abs()
                * support
                / (0.008 + 0.10 * width + 0.36 * lap.abs() + (bend + res).abs()),
                (d - yc - was).abs() * scale * support,
                (m - local).abs() * scale * support,
            ],
            -1,
        )
        out = self.mix(inputs[..., : self.mix[0].in_features].clamp_max(2))
        if current:
            out = out * detail[..., None]
        hist, slope, network, boost = out[..., :4].unbind(-1)
        a = (0.09 + trust * 0.66 + hist * 0.20).clamp(0, 0.845) * support
        b = yc + bend * (1 + slope * 0.38).clamp(0.12, 1.72) + res * (1 + network * 0.35).clamp(0.1, 1.7)
        if current:
            b = b - (1 - detail) * (.35 * bend)
        b = b.clamp(torch.minimum(lo, yc) - 0.026, torch.maximum(hi, yc) + 0.026)
        prev = (m + hp + was * (boost * 0.24).clamp(-0.25, 0.7)).clamp(lo, hi)
        # As a phase set repeats, speed ceases to be a useful cue.
        # Bound feedback separately and asymptotically integrate placed samples.
        still = clip((count - 1.35) * 0.6) * clip(1.0 - 12.0 * f2) * support
        w = 1.0 - sq * 1.26
        update = (w / (w + count)) * (1.0 - 0.78 * clip((count - 2.0) / 6.0))
        stable = yc + 0.82 * was * q / area.clamp_min(0.125) + 0.17 * (bend + res)
        a = lerp(a, 1 - update, still)
        prev = lerp(prev, m, still)
        b = lerp(b, stable, still)
        luma = lerp(b, prev, a)
        co = u + (old_u - u).clamp(-hue, hue) * a
        cg = v + (old_v - v).clamp(-hue, hue) * a
        available = (1 - still) * support
        gain = 2.25
        if self.mix[2].out_features == 8:
            display, old_gain, new_gain, stored_gain = out[..., 4:].unbind(-1)
            gain = gain + (0.58 * stored_gain).clamp(-1.15, 1.25) * available
        curve = lerp(gain * lap * area, was, a)
        # Predict the displayed 20% slider setting. The renderer alone
        # blends the four unfiltered phases on settled surfaces, after
        # computing this prediction. Neither operation feeds back.
        shown = luma + 0.10 * a * was * (1 - 0.91 * area * still)
        keep = torch.stack([luma, co, cg, curve], 1)
        # Refresh the display from the single-frame estimate. Only stored_gain
        # may change the values sampled on the next step.
        if self.mix[2].out_features == 8:
            available = available * detail
            direct = (0.22 + 0.22 * display).clamp(-0.15, 0.93) * available
            edge = (0.16 * old_gain).clamp(-0.4, 0.48) * was
            edge += (0.16 * new_gain).clamp(-0.44, 0.52) * (lap * area)
            shown = lerp(shown, local, direct) + available * edge.clamp(-0.035, 0.035)
            colour = direct.relu()
            co = lerp(co, u, colour)
            cg = lerp(cg, v, colour)
        if current:
            # Guide the displayed colour while leaving the stored tint alone.
            confidence = clip(3.8 * (along_u.abs() + along_v.abs()))
            wc = .52 * (1 - a)
            saturation = clip(7 * (u.abs() + v.abs()) + .18)

            def amount(along, bent, old, now):
                cubic = wc * bent
                guided = (shown - yc - wc * bend) * along + energy * (cubic - (old - now))
                return saturation * .97 * lerp(cubic, guided, confidence).clamp(-.05, .05)

            du, dv = amount(along_u, bent_u, co, u), amount(along_v, bent_v, cg, v)
            co, cg = co + du, cg + dv
            shown = shown - .1 * (1 - detail) * lap - .60 * (.1404 * du + .4304 * dv)
        # YCoCg to the score's luma: .299 R + .587 G + .114 B.
        return keep, shown + co * 0.185 + cg * 0.174

    def forward(self, seq, grid, noise):
        _, t, h, _, _ = seq.shape
        data = seq.permute(1, 0, 4, 2, 3).contiguous()
        # Reproject from a moving crop. Mask borders so one trajectory
        # cannot borrow a history sample outside its previous window.
        pts = grid + 2.0 / h * seq[..., 14:16]
        supported = pts.abs().amax(-1) < (1 - 1 / h)
        hist = torch.zeros_like(data[0, :, :4])
        result = []
        for k in range(t):
            f = data[k]
            f = f.clone()
            if k:
                hist = F.grid_sample(hist, pts[:, k], align_corners=False, padding_mode="border")
                f[:, 11] *= supported[:, k]
            else:
                f[:, 11] = 0
            hist, y = self.step(f, hist)
            # Quantization-aware gradients, one phase of independent dither per pixel.
            scaled = hist * self.scale
            low = self.offset
            stored = ((scaled + noise[:, k]).floor() - low).clamp(0, 255) + low
            hist = hist + (stored - scaled).detach() / self.scale
            result.append(y)
        return torch.stack(result, 1)


def blur(x):
    shp = x.shape
    # Two overlapping 2 by 2 averages give the same separable
    # (1, 2, 1) / 4 kernel as the full-resolution score.
    a = F.avg_pool2d(x.reshape(-1, 1, *shp[-2:]), 2, 1, 1)
    return F.avg_pool2d(a, 2, 1).view(shp)


def loss(net, x, grid, noise, args):
    y = net(x, grid, noise)
    gt = x[..., 19]
    e = y - gt
    b, t, h, w = e.shape
    # Reserve the first three steps to warm up, and exclude patch borders.
    window = (slice(None), slice(3, None), slice(2, -2), slice(2, -2))
    err = e[window]
    local = gt[window]
    rng = local.amax((1, 2, 3), keepdim=True) - local.amin((1, 2, 3), keepdim=True)
    weight = (0.33 / (0.09 + rng)).clamp(0.44, 2.3)
    # Balance hard texture against nearly resolved moving patches by
    # measuring how much error a single projection actually has.
    direct = x[..., 0] + x[..., 3] + x[..., 5] + 0.185 * x[..., 1] + 0.174 * x[..., 2]
    difficulty = (direct[window] - local).square().mean((1, 2, 3), keepdim=True).sqrt()
    relative = (0.023 / (difficulty + 0.003)).clamp(0.22, 4.2)
    weight = weight ** (1.0 - args.relative) * relative ** (1.6 * args.relative)
    # Two kinds of error are measured on the same trajectory. The first
    # is per-pixel. The second follows the true surface between frames.
    truthxy = grid + 2.0 / h * x[..., 16:18]
    dm = blur(e)
    accepted = truthxy.abs().amax(-1) < 1.0 - 3 / h
    if x.shape[-1] == 30:
        old, seen = visible_sample(dm.roll(1, 1), x[..., 16:18], x[..., 29])
        accepted &= seen
    else:
        old = F.grid_sample(
            dm.roll(1, 1).reshape(-1, 1, h, w),
            truthxy.reshape(-1, h, w, 2),
            align_corners=False,
            padding_mode="border",
        ).reshape(b, t, h, w)
    flick = ((dm - old) * accepted)[window]
    # Also score changes at full resolution inside the moving crop.
    # This catches phase-dependent errors the motion metric smooths away.
    change = (e - e.roll(1, 1))[window]
    hi_gt = (gt - blur(blur(gt)))[window]
    hi_diff = (e - blur(dm))[window]
    # Penalize missing detail correlated with the reference. Rewarding
    # contrast alone would also pay the filter to hallucinate texture.
    goal = 0.72 * hi_gt.square().mean((-1, -2), keepdim=True)
    present = ((hi_gt + hi_diff) * hi_gt).mean((-1, -2), keepdim=True)
    shortage = (1.0 - present / (goal + 0.00012)).clamp(0.0, 1.0).detach()
    term = (
        err**2
        + 0.012 * err.abs()
        + args.motion * (flick.square() + 0.005 * flick.abs())
        + args.change * change.square()
        + args.high * hi_diff.square()
        - args.detail * (0.61 + shortage) * hi_diff * hi_gt
    )
    # When a single placed sample already reconstructs the target well,
    # a temporal gain should earn its cost in each patch.
    excess = (
        err.square().mean((-1, -2), keepdim=True)
        - (direct[window] - local).square().mean((-1, -2), keepdim=True)
    ).relu()
    v = ((term + args.excess * excess) * weight).mean() * 1000
    return v, torch.stack(
        [
            v,
            err.square().mean().sqrt() * 255,
            flick.square().mean().sqrt() * 255,
            (hi_diff * hi_gt).mean() / hi_gt.square().mean().clamp_min(1e-12) + 1,
        ]
    )


def dataset(root, count, device):
    # Keep old 24-channel samples reproducible. Never mix schemas within a fit.
    first = np.load(root / "000.npy", mmap_mode="r")
    if first.ndim != 5 or first.shape[-1] not in (24, 30):
        raise ValueError("unexpected trajectories in first file")
    shape = (256, L, P, P, first.shape[-1])
    data = torch.empty((count, *shape), dtype=torch.float16, device=device)
    for i in range(count):
        file = root / f"{i:03}.npy"
        a = np.load(file, mmap_mode="c")
        if a.shape != shape or a.dtype != np.float16:
            raise ValueError(f"unexpected trajectories in {file}")
        if not np.isfinite(a).all():
            raise ValueError(f"nonfinite trajectories in {file}")
        data[i].copy_(torch.from_numpy(a))
    return data.flatten(0, 1)


def train(a):
    torch.manual_seed(a.seed)
    torch.set_num_threads(1)
    device = a.device
    x = dataset(a.data, a.count, "cpu")
    sample = torch.empty((a.batch, *x.shape[1:]), dtype=x.dtype, device=device)
    bank = torch.empty_like(sample, device="cpu", pin_memory=device == "cuda")
    cpu_rng = torch.Generator().manual_seed(a.seed + 144)

    def fetch():
        # Gather only this batch on the host. The graph sees a fixed address.
        torch.index_select(x, 0, torch.randint(len(x), (a.batch,), generator=cpu_rng), out=bank)
        sample.copy_(bank)

    fetch()
    print(device, a.count, x.shape, flush=True)
    t, h, w, _ = x.shape[1:]
    u = (torch.arange(h, device=device) + 0.5) * 2 / h - 1
    grid = torch.stack(torch.meshgrid(u, u, indexing="xy"), -1)
    net = Temporal(a.hidden, a.features, a.outputs)
    if a.start:
        with np.load(a.start) as old:
            net.initialize(old)
    net = net.to(device)
    opt = torch.optim.AdamW(net.parameters(), lr=a.lr, fused=device == "cuda", weight_decay=0.003)

    def iterate():
        batch = sample.float()
        noise = torch.rand((a.batch, t, 1, h, w), device=device)
        opt.zero_grad(set_to_none=True)
        val, stats = loss(net, batch, grid, noise, a)
        val.backward()
        return stats.detach()

    if device == "cuda":
        # The unrolled training step has many small kernels. Capture the
        # forward and backward passes only. Optimizer state and the
        # learning-rate schedule still advance exactly once per update.
        side = torch.cuda.Stream()
        side.wait_stream(torch.cuda.current_stream())
        with torch.cuda.stream(side):
            for _ in range(4):
                stats = iterate()
        torch.cuda.current_stream().wait_stream(side)
        g = torch.cuda.CUDAGraph()
        with torch.cuda.graph(g):
            stats = iterate()
    total = torch.zeros(4, device=device)
    start = time.monotonic()

    def save(where):
        np.savez(where, **{k: t.detach().cpu().numpy() for k, t in net.state_dict().items()})

    last = 0
    for step in range(1, a.steps + 1):
        fetch()
        if device == "cuda":
            g.replay()
        else:
            stats = iterate()
        opt.param_groups[0]["lr"] = a.lr * (0.07 + 0.93 * (0.5 + 0.5 * math.cos(step * math.pi / a.steps)))
        torch.nn.utils.clip_grad_norm_(net.parameters(), 0.5)
        opt.step()
        total += stats
        if step in (1, 20, a.steps) or step % 500 == 0:
            avg = (total / (step - last)).cpu().numpy()
            last = step
            total.zero_()
            print(step, *[f"{v:.5f}" for v in avg], round(time.monotonic() - start, 1), flush=True)
            if not np.isfinite(avg).all():
                raise ValueError("nonfinite")
            save(a.output.with_suffix(".partial.npz"))
    save(a.output)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("data", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--start", type=Path)
    p.add_argument(
        "--device", choices=("cpu", "cuda"), default="cuda" if torch.cuda.is_available() else "cpu"
    )
    p.add_argument("--hidden", choices=(4, 8, 12), type=int, default=8)
    p.add_argument("--outputs", choices=(4, 8), type=int, default=4)
    p.add_argument("--features", choices=(16, 20, 24), type=int, default=24)
    for key, default in {
        "steps": 16700,
        "batch": 24,
        "seed": 1197,
        "lr": 0.0045,
        "detail": 1.33,
        "high": 0.55,
        "relative": 0.75,
        "excess": 0.40,
        "motion": 2.18,
        "change": 0.18,
        "count": CLIPS,
    }.items():
        p.add_argument("--" + key, type=type(default), default=default)
    a = p.parse_args()
    if min(a.count, a.steps, a.batch, a.lr) <= 0:
        p.error("count, steps, batch and learning rate must be positive")
    if not 0 <= a.relative <= 1 or min(a.change, a.excess, a.motion, a.high, a.detail) < 0:
        p.error("relative must be in [0,1] and loss weights non-negative")
    train(a)
