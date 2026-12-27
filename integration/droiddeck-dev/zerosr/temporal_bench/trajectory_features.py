"""Turn recorded motion and fresh spatial predictions into short, registered sequences."""

import knots
import numpy as np
import qat
import torch
from export import RANGE
from htp import NPU5_SHAPE, NPU5_SPANS
from torch.nn import functional as F
from trajectories import L, P

N = 384


def pack(values, seed):
    # A surface leaving the image can already be at the limit of half
    # precision before the crop offset is added. Moving by a full crop
    # in either direction always fails the loss's visibility test. Only
    # bound the two reference displacements. Reject overflow elsewhere.
    reference = values[..., 16:18]
    if not reference.isfinite().all():
        raise ValueError(f"invalid reference {seed}")
    reference.clamp_(-P, P)
    packed = values.half()
    if not packed.isfinite().all():
        raise ValueError(f"invalid {seed}")
    return packed


def features(net, y, qx, qy, htp):
    # GPU path rounds to the packed correction texture. For HTP model
    # training, apply the same quantization as its last weight fit.
    x, v = max(qx, 0.25), max(qy, 0.25)
    scale = y.new_tensor([1.0, 1.0 - x**2, 1.0 - v**2, 0.0])
    if htp:
        if net.shape == NPU5_SHAPE:
            z = qat.project(net, y, scale, NPU5_SPANS, zero_hidden=True)
        elif net.shape == "3x16,3x16,3x16,b4":
            z = qat.project(net, y, scale, (0.49, 0.39, 0.36))
        else:
            raise ValueError(f"Unknown HTP activation ranges for {net.shape}")
    else:
        z = knots.project(net, y, scale)
    s = float(RANGE) / 127
    z = (z / s).round().clamp(-127, 127) * s
    return knots.taper(z, x, v)


def centres(raw, seed):
    """Follow scene surfaces back through the reference. No such input reaches the net."""
    rng = np.random.default_rng(seed)
    _, h, w = raw["ids"].shape
    starts = np.where(np.convolve(raw["valid"], np.ones(L), "valid") == L)[0]
    if len(starts) == 0:
        raise ValueError(f"no lock {seed}")
    end = rng.choice(starts + L - 1, N * 3)
    x = rng.integers(P // 2, w - P // 2, len(end))
    y = rng.integers(P // 2, h - P // 2, len(end))
    # Avoid large featureless sky patches. No class information in inference.
    keep = (
        rng.random(len(x))
        + 0.65 * (raw["ids"][end, y, x] != 0)
        + 0.12 * (raw["ids"][end, y, x] >= 2)
    )
    idx = np.argsort(keep)[-N:]
    rng.shuffle(idx)
    end, x, y = end[idx], x[idx], y[idx]
    a = []
    for k in range(L):
        u = end - k
        a.append(np.stack([u, x, y], 1))
        dx, dy = raw["truth"][u, y, x].astype("f4").T
        x = np.clip(np.rint(x + dx), P // 2, w - P // 2).astype(int)
        y = np.clip(np.rint(y + dy), P // 2, h - P // 2).astype(int)
    return np.stack(a[::-1], 1)


def donor_mask(classes, instances, coverage, frame, x, y, flow):
    """Truth-only bilinear tap mask, ordered TL, TR, BL, BR.

    Clipped samples, another object of the same class, and changes to the
    coverage of the overlay have no correspondence. Require the nearest
    texel as well, as in score.cpp. Keep all per-frame supervision.
    """
    _, height, width = classes.shape
    px, py = x + flow[..., 0], y + flow[..., 1]
    left, top = px.floor().long(), py.floor().long()
    cls = classes[frame, y, x]
    obj = instances[frame, y, x]
    alpha = coverage[frame, y, x].long()
    mask = torch.zeros_like(left)
    for k in range(4):
        u, v = left + k % 2, top + k // 2
        inside = (frame > 0) & (u >= 0) & (v >= 0) & (u < width) & (v < height)
        index = (frame - 1, v.clamp(0, height - 1), u.clamp(0, width - 1))
        same = (classes[index] == cls) & (instances[index] == obj)
        same &= (coverage[index].long() - alpha).abs() <= 1
        mask |= (inside & same).long() << k
    near = (px - left >= .5).long() + 2 * (py - top >= .5).long()
    return mask * ((mask >> near) & 1)


def colour_terms(taps, bend):
    """The five current-picture terms used after the temporal controller."""
    steps = taps[:, :, 1:] - taps[:, :, :1]
    axis = steps.new_tensor([.2126, .7152, .0722])[None, :, None, None]
    luminance = (steps * axis.unsqueeze(2)).sum(1, keepdim=True)
    cov = (steps * luminance).sum(2)
    energy = (cov * axis).sum(1)
    guide = cov / (energy[:, None] + .002)

    def tint(rgb):
        r, g, b = rgb.unbind(1)
        return .5 * (r - b), .5 * g - .25 * (r + b)

    return torch.stack([energy / (energy + .002), *tint(guide), *tint(bend)], -1)


@torch.no_grad()
def extract(raw, seed, nets, device):
    _, oh, ow = raw["ids"].shape
    ih, iw = raw["rgb"].shape[1:3]
    if len(nets) != 2:
        raise ValueError("expected GPU and HTP weights")
    f, x, y = torch.tensor(centres(raw, seed), device=device).unbind(-1)
    u = torch.arange(P, device=device)
    grid = torch.stack(torch.meshgrid(u, u, indexing="xy"), -1)
    orig = torch.stack([x, y], -1) - P // 2
    pos = orig[:, :, None, None, :] + grid
    xx, yy = pos.unbind(-1)
    idx = f[:, :, None, None]

    def get(k):
        return torch.as_tensor(np.ascontiguousarray(raw[k]), device=device)

    qx, qy = iw / ow, ih / oh
    q = grid.new_tensor([qx, qy], dtype=torch.float32)
    src = (pos + 0.5) * q - 0.5
    i, j = ((src + 0.5) * 0.5).long().unbind(-1)
    # Current and preceding crops have different origins. Predictions use
    # scene motion from the compositor. Ground truth is only for the loss.
    flow = get("flow")[idx, j, i].float()
    box = get("box")[idx, j, i].float() / 255
    delta = (orig - orig.roll(1, 1))[:, :, None, None]
    read = delta + flow
    displacement = get("truth")[idx, yy, xx].float()
    true = displacement + delta
    # The integer surface IDs fit in a signed word. Torch cannot index
    # arbitrary uint32 arrays on every supported backend.
    # Compute support at the same rounded coordinate that the loss reads.
    # A half step near an integer can otherwise refer to a different cell.
    stored = true.clamp(-P, P).half().float() - delta
    mask = donor_mask(get("ids"), get("instances").int(), get("coverage"), idx, xx, yy, stored)
    gt = (get("gt")[idx, yy, xx].float() * q.new_tensor([0.299, 0.587, 0.114])).sum(
        -1
    ) / 255
    label = get("offset")[f][:, :, None, None]
    # A zero count identifies a non-jittered overlay.
    p = src + label * (box[..., 3:] > 0)
    low = src[:, :, P // 2, P // 2].round().long() - P // 2 - 5
    v = torch.arange(P + 10, device=device)
    tile = low[:, :, None, None] + torch.stack(torch.meshgrid(v, v, indexing="xy"), -1)
    ix, iy = tile.unbind(-1)
    a = (
        get("rgb")[idx, iy.clamp(0, ih - 1), ix.clamp(0, iw - 1)].flatten(0, 1).float()
        / 255
    )
    a = a.permute(0, 3, 1, 2).contiguous(memory_format=torch.channels_last)
    s = (p - low[:, :, None, None]).flatten(0, 1)
    g = (s + 0.5) * (2 / (P + 10)) - 1
    o = q.new_tensor([[0, 0], [-1, 0], [1, 0], [0, -1], [0, 1]]) * (2 / (P + 10))
    taps = F.grid_sample(
        a,
        (g[:, None] + o[:, None, None]).flatten(1, 2),
        align_corners=False,
        padding_mode="border",
    ).reshape(-1, 3, 5, P, P)
    c = taps[:, :, 0]
    r, green, b = c.unbind(1)
    yc = 0.25 * (r + 2 * green + b)
    chroma = torch.stack([0.5 * (r - b), green - yc], -1)
    dx = c - 0.5 * (taps[:, :, 1] + taps[:, :, 2])
    dy = c - 0.5 * (taps[:, :, 3] + taps[:, :, 4])
    f = s - s.floor()
    qt = f * (1 - f)
    bend = dx * qt[:, None, :, :, 0] + dy * qt[:, None, :, :, 1]
    bend = bend.clamp(taps.amin(2) - c, taps.amax(2) - c)
    bend_y = 0.25 * (bend[:, 0] + 2 * bend[:, 1] + bend[:, 2])
    lap = 0.125 * ((dx + dy) * q.new_tensor([1, 2, 1])[None, :, None, None]).sum(1)
    # For half of the trajectories predict with each of the two available models.
    n2 = len(a) // 2
    inp = (a * q.new_tensor([0.2126, 0.7152, 0.0722])[None, :, None, None]).sum(1)
    z = torch.cat(
        [
            features(net, inp[k * n2 : (k + 1) * n2], qx, qy, k == 1)
            for k, net in enumerate(nets)
        ]
    )
    u, v = (
        (p.clamp(min=0).minimum(q.new_tensor([iw - 1, ih - 1])) - low[:, :, None, None])
        .flatten(0, 1)
        .unbind(-1)
    )
    ix, iy = u.long(), v.long()
    n = torch.arange(len(a), device=device)[:, None, None]
    tex = z.permute(0, 2, 3, 1)
    tl, tr, bl, br = (
        tex[n, iy, ix],
        tex[n, iy, ix + 1],
        tex[n, iy + 1, ix],
        tex[n, iy + 1, ix + 1],
    )
    res = knots.quadratic(tl, tr, bl, br, u.frac(), v.frac())
    sq = f.minimum(1 - f).square().sum(-1)
    # trajectory_fit.py unpacks these channels in the same order.
    hist = torch.stack(
        [yc, *chroma.unbind(-1), bend_y, lap, res, qt.sum(-1), sq], -1
    ).reshape(N, L, P, P, -1)
    area = torch.full_like(gt, qx * qy)
    # The resolve already samples these four neighbours. Keep only
    # functions of them and the estimated flow in the network inputs.
    taps_y = (taps[:, 0] + 2 * taps[:, 1] + taps[:, 2]) * 0.25
    _, west, east, north, south = taps_y.unbind(1)
    gradient = torch.stack([east - west, south - north], -1) * 0.5
    edge = gradient.abs().sum(-1)
    bias = (gradient * (f - 0.5)).sum(-1).abs()
    asymmetry = 0.5 * (west + east - north - south).abs()
    drift = (gradient * flow.flatten(0, 1)).sum(-1).abs()
    local = torch.stack([edge, bias, asymmetry, drift], -1).reshape(N, L, P, P, 4)
    guide = colour_terms(taps, bend).reshape(N, L, P, P, 5)
    values = torch.cat(
        [hist, box, flow, read, true, area[..., None], gt[..., None], local, guide, mask[..., None]], -1
    )
    # Choose the same number of examples from each processor.
    return (
        pack(values, seed)
        .reshape(2, N // 2, L, P, P, -1)[:, :128]
        .flatten(0, 1)
        .cpu()
        .numpy()
    )
