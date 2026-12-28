"""Rerun Lab 13's Grid Full validation and match it to ZeroSR luma predictions.

Use the fixed Sintel validation bank from the ZeroSR checkout under networks/.
Sintel © copyright Blender Foundation | www.sintel.org | CC BY 3.0.
This is a float reference with quantized knots and simulated NPU arithmetic.
The actual Vulkan replay, input rounding and motion are separate tests.
"""

import argparse
import hashlib
import json
import math
import os
import sys
from pathlib import Path

import distill
import export
import htp
import knots
import numpy as np
import torch
from torch.nn import functional as F

ROOT = Path(__file__).resolve().parents[1]
_original = sys.path.copy()
sys.path.insert(0, str(os.environ.get("ZEROSR_ROOT", Path(__file__).resolve().parents[5] / "ZeroSR")))
try:
    from networks import grid, sintel, train_grid, train_sintel
finally:
    sys.path[:] = _original

CHECK = {
    4: [30.4585, 31.6524, 32.0685, 31.8774],
    3: [30.7632, 32.9535, 33.9772, 33.9864],
}
FIELDS = ("psnr", "mae", "edge_mae", "contrast", "other", "fine")
SAMPLES = ("center", "blend", "area", "bicubic")


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def legacy(side, device):
    filename = "Grid20.g20" if side == 4 else "Grid15.g15"
    file = Path(grid.__file__).parent / filename
    weights, slopes = grid.read(file, side)
    net = train_grid.Model(side, len(weights))
    with torch.no_grad():
        for w, layer in zip(weights, net.layers, strict=True):
            layer.weight.copy_(torch.from_numpy(w.copy()))
        net.slope.copy_(torch.from_numpy(np.stack(slopes).copy()).reshape_as(net.slope))
    return net.to(device), file


def current(device, npu, *, root=ROOT):
    # Read the shipped zero-DC filters. No training checkpoints are needed.
    file = root / ("npu_sr/knot_weights.h" if npu else "compositor/zsr_weights.h")
    weights = htp.read(file) if npu else export.read(file)
    if weights["shape"] != (htp.NPU5_SHAPE if npu else export.CROSS):
        raise ValueError("unexpected network layout")
    return distill.load(weights, device), file


def fine(t):
    return t[:, 1:-1, 1:-1] - 0.25 * (
        t[:, 1:-1, :-2] + t[:, 1:-1, 2:] + t[:, :-2, 1:-1] + t[:, 2:, 1:-1]
    )


def statistics(y, r):
    def win(x):
        return x[..., 6:-6, 6:-6]

    def total(x):
        return x.sum(dtype=torch.float64)

    edge = win((r - F.avg_pool2d(r[:, None], 3, 1, 1)[:, 0]).abs() > 0.05).float()
    delta = win(y - r)
    truth = fine(r)[:, 5:-5, 5:-5]
    signal = fine(y)[:, 5:-5, 5:-5]
    return torch.stack(
        (
            total(delta.square()),
            total(delta.abs()),
            total(delta.abs() * edge),
            total(edge),
            total(truth.square()),
            total(truth * signal),
            total(signal.square()),
        )
    )


def scores(total, n):
    error, mae, sharp, edges, a, b, c = total.cpu().tolist()
    align = b / a
    return [
        -10 * math.log10(error / n),
        255 * mae / n,
        255 * sharp / edges,
        align,
        255 * math.sqrt(max(0.0, c - b * align) / n),
        255 * math.sqrt(max(0.0, a - 2 * b + c) / n),
    ]


def display(model, low, axis, q, spans, *, prior=False):
    taps = knots._samples(low[:, None], axis, axis, None)[:, 0]
    delta = distill.correction(model, low, axis, axis, q, q, torch.zeros_like(q), spans)
    return resolve(low, axis, taps, delta, prior=prior)


def resolve(low, axis, taps, delta, *, prior=False, skip_first_clamp=False, strength=1.0):
    """Grayscale zsr_out.frag where input area is below .5.

    As in knots.rgb, delta already includes the decode strength. This
    separate parameter controls how much cubic boost the display removes.
    """
    contrast = (taps[:, 1:] - taps[:, :1]).square().sum(1)
    t = ((contrast / (contrast + 0.002) + 6.0 * delta.abs() - 0.035) / 0.355).clamp(
        0.0, 1.0
    )
    quiet = 1.0 - t * t * (3.0 - 2.0 * t)
    if not prior:
        delta = delta * knots.ramp_gain(
            taps[:, None], delta, contrast / (contrast + 0.002)
        )
    if skip_first_clamp:
        # Diagnostic only. Restore the part of the five-tap cubic lost
        # to the first clamp. Keep quiet attenuation and the final clamp.
        c, left, right, up, down = taps.unbind(1)
        f = axis - axis.floor()
        w = f * (1 - f)
        base = (
            c
            + w[:, None] * (c - 0.5 * (left + right))
            + w[:, :, None] * (c - 0.5 * (up + down))
        )
        delta = delta + (base - base.clamp(taps.amin(1), taps.amax(1)))
    fade = quiet if strength == 1.0 else quiet * min(1.0, max(0.0, strength))
    return knots._resolve(low, axis, axis, taps, delta * (1.0 - quiet), fade).clamp(0.0, 1.0)


@torch.inference_mode()
def evaluate(host, side, models, device, *, prior=False):
    x, y = train_sintel.prepare(torch.from_numpy(host).to(device), side)
    if (x.shape, y.shape) != ((1728, 4, 192 // side, 192 // side), (1728, 1, 96, 96)):
        raise ValueError("unexpected sample bank")
    q = torch.tensor(2.0 / side, device=device)
    coord = (torch.arange(96, device=device) + 0.5) * q - 0.5
    rows = {}
    header = {}
    for tag, (model, path) in {"full": legacy(side, device), **models}.items():
        header[tag] = digest(path)
        spans = distill.NPU5_SPANS if tag == "npu" else None
        table = []
        for channel in range(4):
            agg = 0
            for k in range(0, len(host), 32):
                block = x[k : k + 32, channel].float() / 255.0
                ref = y[k : k + 32, 0].float() / 255.0
                if tag == "full":
                    pred = model.single(block[:, None])[:, 0]
                else:
                    px = coord.expand(len(block), -1)
                    pred = display(model, block, px, q, spans, prior=prior)
                agg = agg + statistics(pred, ref)
            table.append(scores(agg, len(host) * 84 * 84))
        matrix = np.array(table)
        if tag == "full":
            np.testing.assert_allclose(
                matrix[:, 0], CHECK[side], atol=0.00027, rtol=0.0
            )
        rows[tag] = table
        print(side / 2, tag, np.round(matrix[:, 0], 5), flush=True)
    return {"weights": header, "rows": rows}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("bank", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--device", default="cpu")
    parser.add_argument("--prior", action="store_true", help="replay the R7 filter")
    args = parser.parse_args()
    torch.set_num_threads(1)
    torch.backends.cuda.matmul.allow_tf32 = False
    torch.backends.cudnn.allow_tf32 = False
    bank = sintel.load(args.bank, "val")
    models = {k: current(args.device, k == "npu") for k in ("gpu", "npu")}
    result = {
        "validation": sintel.SPLITS["val"][3],
        "samples": SAMPLES,
        "fields": FIELDS,
        "scales": {
            str(side): evaluate(bank, side, models, args.device, prior=args.prior)
            for side in CHECK
        },
    }
    if not args.prior:
        result["filter"] = "ramp"
    with args.output.open("x") as stream:
        print(json.dumps(result, allow_nan=False, separators=(",", ":")), file=stream)


if __name__ == "__main__":
    main()
