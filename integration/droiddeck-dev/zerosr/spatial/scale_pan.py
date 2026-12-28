"""Measure a one-pixel pan and a one-texel resize on a fixed 96-square target.

Use the original luma validation split. Every exposure is registered to
the same target before scoring the central 46 x 46 region. Full is only
run at its trained sizes. There is no temporal history in this test.

Sintel © copyright Blender Foundation | www.sintel.org | CC BY 3.0.
"""

import argparse
import json
import math
from pathlib import Path

import distill
import export
import htp
import knots
import matched_luma
import numpy as np
import torch
import validation_luma as v
from torch.nn import functional as F

# Measurements cover a fixed central rectangle even at 4x.
EDGE = 25
WIDTHS = (
    24,
    27,
    31,
    32,
    33,
    36,
    40,
    45,
    47,
    48,
    49,
    51,
    55,
    59,
    63,
    64,
    65,
    67,
    72,
    78,
    84,
    91,
    94,
    95,
    96,
)
ANISO = (
    (96, 48),
    (48, 96),
    (72, 44),
    (44, 72),
    (95, 71),
    (71, 95),
    (64, 63),
    (47, 48),
    (27, 48),
    (65, 96),
)
SCALE = [(k, k) for k in WIDTHS] + list(ANISO)
SHIFTS = ((0, 0), (1, 0), (0, 1))
FIELDS = ("image2", "motion2", "fine2", "fine_residual_ref", "fine_ref2", "resize2")


def matrix(low, step, area):
    """Box overlaps on a 192-texel axis. Center uses one fine texel of width.

    At 1.5x this picks a single sample. At 2x the footprint straddles
    the two central samples equally. Keep that same footprint as centers
    move off the source lattice at odd ratios.
    """
    # All distances are exact integers in units of 1/(2*low) of a source texel.
    if not 24 <= low <= 96 or step not in (0, 1):
        raise ValueError("bad footprint")
    centers = (2 * torch.arange(low) + 1) * 192 + step * (4 * low)
    radius = 192 if area else low
    edges = torch.arange(193) * (2 * low)
    edges[-1] += 4 * low  # extend the outermost sample
    widths = (edges[None] - centers[:, None] + radius).clamp(0, 2 * radius).diff()
    if (widths.sum(-1) != 2 * radius).any() or (widths < 0).any():
        raise ValueError("bad area")
    return widths.double(), 2 * radius


def chart(w, h, area, device):

    xs, ys = [torch.arange(EDGE, 96 - EDGE, dtype=torch.float64) for _ in range(2)]
    px = []
    py = []
    left = []
    top = []
    for a, b in SHIFTS:
        x, r = matrix(w, a, area)
        y, s = matrix(h, b, area)
        px.append(((xs + 0.5 - a) * (w / 96) - 0.5).float())
        py.append(((ys + 0.5 - b) * (h / 96) - 0.5).float())
        left.append(x)
        top.append(y)
    # The products are integers small enough to accumulate exactly in float64.
    return [torch.stack(z).to(device) for z in (left, top, px, py)], r * s


def samples(raw, control):
    """For each crop produce unshifted, horizontal and vertical exposures."""
    (left, top, px, py), weight = control
    # Integer ties-to-even. Reciprocal multiplication can put a half code
    # on the wrong side of a tie on CUDA, e.g. on a 27 x 27 grid.
    total = (top @ raw.double()[:, None] @ left.mT).int()
    q = total // weight
    twice = 2 * (total - q * weight)
    up = (twice > weight) | ((twice == weight) & (q % 2 == 1))
    low = (q + up).float().flatten(0, 1) / 255.0
    return low, px.repeat(len(raw), 1), py.repeat(len(raw), 1)


def render(low, px, py, net):
    return render_levels(low, px, py, net, (100,))[100]


def render_levels(low, px, py, net, levels):
    """Use one inference for all decode strengths at zero sharpening."""
    w, h = low.shape[2], low.shape[1]
    if w == h == 96:
        # Native runs bypass scaling altogether. Avoid reporting floating
        # point roundoff in bilinear sampling as image or motion error.
        batch = torch.arange(len(low), device=low.device)
        y = low[batch[:, None, None], py.long()[:, :, None], px.long()[:, None]]
        native = (y * 255).round().reshape(-1, len(SHIFTS), *y.shape[-2:])
        return dict.fromkeys(levels, native)
    qx, qy = w / 96, h / 96
    x, y = low.new_tensor(qx), low.new_tensor(qy)
    if net is None:
        delta = low.new_zeros((len(low), py.shape[1], px.shape[1]))
    else:
        delta = distill.correction(
            net,
            low,
            px,
            py,
            x,
            y,
            0.0 * x,
            htp.NPU5_SPANS if net.shape == htp.NPU5_SHAPE else None,
        )
    taps = knots._samples(low[:, None], px, py, None)[:, 0]
    power = (taps[:, 1:] - taps[:, :1]).square().sum(1)
    guide = power / (power + 0.002)

    def smooth(t):
        u = t.clamp(0.0, 1.0) if torch.is_tensor(t) else min(1.0, max(0.0, t))
        return u * u * (3.0 - 2.0 * u)

    flat = 1.0 - smooth((qx * qy - 0.50) / 0.44)
    images = {}
    for pct in levels:
        strength = pct / 100.0
        z = delta if pct == 100 else delta * strength
        quiet = (1.0 - smooth((guide + 6.0 * z.abs() - 0.035) / 0.355)) * flat
        gain = knots.ramp_gain(taps[:, None], z, guide) * (1.0 - quiet)
        fade = quiet if pct >= 100 else quiet * strength
        out = knots._resolve(low, px, py, taps, z * gain, fade).clamp(0.0, 1.0)
        images[pct] = out.reshape(-1, len(SHIFTS), *out.shape[-2:]) * 255.0
    return images


def high(x):
    return x[..., 1:-1, 1:-1] - 0.25 * (
        x[..., 1:-1, :-2] + x[..., 1:-1, 2:] + x[..., :-2, 1:-1] + x[..., 2:, 1:-1]
    )


def row(pred, ref, last):
    """Return additive powers and cross-products, averaged over pixels."""
    r = pred - ref[:, None]
    move = pred[:, 1:] - pred[:, :1]
    signal = high(ref)
    freq = high(pred) - signal[:, None]

    def energy(x):
        return x.square().mean((1, 2, 3), dtype=torch.float64)

    resize = energy(pred - last) if last is not None else energy(pred * 0.0)
    return torch.stack(
        [
            energy(r),
            energy(move),
            energy(freq),
            (freq * signal[:, None]).mean((1, 2, 3), dtype=torch.float64),
            energy(signal[:, None]),
            resize,
        ],
        1,
    )


def scores(w):
    r, m, f, proj, signal, change = w
    return np.array(
        [
            -10.0 * math.log10(r / 255.0**2) if r else math.inf,
            math.sqrt(m),
            math.sqrt(f),
            100.0 * (1.0 + proj / signal) if signal else math.nan,
            math.sqrt(max(0.0, f - proj * proj / signal)) if signal else math.sqrt(f),
            math.sqrt(change) if change is not None else math.nan,
        ]
    )


def check(raw, net):
    device = raw.device
    src = raw[:, None]
    n = len(SHIFTS)
    for side in [3, 4]:
        width = 192 // side
        source, _ = v.train_sintel.prepare(src, side)
        for area in (False, True):
            x, p, q = samples(raw, chart(width, width, area, device))
            c = 2 * area
            assert torch.equal(x[::n], source[:, c].float() / 255.0)
            assert torch.equal(p[::n], q[::n])
            out = render(x, p, q, net)
            spans = htp.NPU5_SPANS if net.shape == htp.NPU5_SHAPE else None
            # Keep the same batch shape through both convolutions. A smaller
            # batch can change accumulation order at a half-code boundary.
            # The reference uses one axis, so compare only centered samples.
            full = v.display(net, x, p, x.new_tensor(2.0 / side), spans)[::n]
            torch.testing.assert_close(out[:, 0], full * 255.0, rtol=1.0e-5, atol=0.001)
    x, p, q = samples(raw, chart(96, 96, True, device))
    truth = F.avg_pool2d(raw[:, None].float(), 2).round()[:, :, EDGE:-EDGE, EDGE:-EDGE]
    torch.testing.assert_close(
        render(x, p, q, None), truth.expand(-1, 3, -1, -1), atol=0.003, rtol=0.0
    )


def specialist(low, full):
    """Use an existing Full head at its native ratio on the same moving inputs."""
    axis = (
        (torch.arange(96, device=low.device) + 0.5) * (low.shape[-1] / 96.0) - 0.5
    ).expand(len(low), -1)
    taps = knots._samples(low[:, None], axis, axis, None)[:, 0]
    correction = matched_luma.split_full(full, low)[1]
    step = 0.46 / 127
    z = (correction / step).round().clamp(-128, 127) * step
    image = v.resolve(low, axis, taps, z).reshape(-1, len(SHIFTS), 96, 96)
    return 255.0 * torch.stack(
        [
            image[:, i, EDGE - dy : 96 - EDGE - dy, EDGE - dx : 96 - EDGE - dx]
            for i, (dx, dy) in enumerate(SHIFTS)
        ],
        1,
    )


def load_models(a):
    nets = {"zero": None}
    files = {}
    for name in ("gpu", "npu"):
        file = getattr(a, name)
        if file is None:
            model, file = v.current(a.device, name == "npu")
        else:
            weights = (htp if name == "npu" else export).read(file)
            model = distill.load(weights, a.device)
        nets[name] = model
        files[name] = v.digest(file)
    teachers = {}
    for side in (3, 4):
        full, file = v.legacy(side, a.device)
        width = 192 // side
        teachers[width] = full
        files[f"full{width}"] = v.digest(file)
    return nets, teachers, files


def score_case(source, targets, nets, teachers, batch, area, device, *, sweep=False):
    # Keep only the preceding size of one batch, even with the strength sweep.
    controls = []
    previous = None
    for w, h in SCALE:
        paired = w == h and previous == w - 1
        controls.append((w, h, paired, chart(w, h, area, device)))
        previous = w if w == h else None
    stats = {(w, h): {} for w, h in SCALE}
    for raw, ref in zip(source.split(batch), targets.split(batch), strict=True):
        last = {}
        for w, h, adjacent, prep in controls:
            x, px, py = samples(raw, prep)
            cell = stats[w, h]
            current = {}
            for name, model in nets.items():
                levels = (100,)
                if sweep:
                    levels = (100, 0) if model is None else (100, 50, 75, 125)
                for pct, out in render_levels(x, px, py, model, levels).items():
                    tag = (
                        name
                        if pct == 100
                        else ("disabled" if pct == 0 else f"{name}_{pct}")
                    )
                    prev = last[tag] if adjacent else None
                    cell.setdefault(tag, []).append(row(out, ref, prev))
                    if w == h and (w + 1, w + 1) in stats:
                        current[tag] = out
            if w == h and w in teachers:
                cell.setdefault("full", []).append(
                    row(specialist(x, teachers[w]), ref, None)
                )
            last = current
    for w, h, adjacent, _ in controls:
        results = {}
        for name, parts in stats[w, h].items():
            pooled = torch.cat(parts).mean(0).cpu().numpy()
            if not np.isfinite(pooled).all():
                raise ValueError("non-finite scores")
            results[name] = pooled.tolist()
            if not adjacent or name == "full":
                results[name][-1] = None
        yield {"width": w, "height": h, "adjacent": adjacent, "energy": results}


@torch.inference_mode()
def run(a):
    torch.set_num_threads(1)
    if a.device == "cuda":
        torch.backends.cuda.matmul.allow_tf32 = False
        torch.backends.cudnn.allow_tf32 = False
    bank = v.sintel.load(a.bank, "val")
    raw = torch.from_numpy(bank[:: a.stride, 0].copy()).to(a.device)
    nets, teachers, files = load_models(a)
    for net in nets.values():
        if net is not None:
            check(raw[:4], net)
    ref = F.avg_pool2d(raw[:, None].float(), 2).round()[:, 0, EDGE:-EDGE, EDGE:-EDGE]
    result = {
        "weights": files,
        "edge": EDGE,
        "shifts": SHIFTS,
        "fields": FIELDS,
        "stride": a.stride,
        "count": len(raw),
        "validation": v.sintel.SPLITS["val"][3],
        "sweeps": {},
    }
    sweep = getattr(a, "decode_sweep", False)
    for sampling in ("center", "area"):
        table = []
        for case in score_case(
            raw, ref, nets, teachers, a.batch, sampling == "area", a.device, sweep=sweep
        ):
            if not table and sampling == "center":
                print("source width height PSNR", *case["energy"], "[Full]")
            table.append(case)
            print(
                sampling,
                case["width"],
                case["height"],
                *(round(scores(s)[0], 4) for s in case["energy"].values()),
                flush=True,
            )
        result["sweeps"][sampling] = table
    with a.output.open("x", encoding="utf-8") as f:
        json.dump(result, f, allow_nan=False, separators=(",", ":"))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("bank", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--gpu", type=Path, help="alternate GPU header")
    p.add_argument("--npu", type=Path, help="alternate NPU header")
    p.add_argument("--device", choices=("cpu", "cuda"), default="cpu")
    p.add_argument(
        "--stride", type=int, default=1, help="quick check on every nth crop"
    )
    p.add_argument("--batch", type=int, default=16)
    p.add_argument(
        "--decode-sweep",
        action="store_true",
        help="also vary decode strength at 0%% sharpening",
    )
    a = p.parse_args()
    if min(a.stride, a.batch) < 1 or a.output.exists():
        p.error("use positive steps and a new output file")
    run(a)
