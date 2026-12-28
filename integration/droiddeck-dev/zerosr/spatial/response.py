"""Separate contrast, spatial modulation and distortion on known sinusoidal patterns.

Every output pixel has the same prescribed response to a full phase cycle.
Evaluate the spatial models alone, using the same R8 display and no sharpening.
Full's two specialists supply controls only at their own sizes.
"""

import argparse
import hashlib
import itertools
import json
import math
from pathlib import Path

import matched_luma
import numpy as np
import torch
import validation_luma as bench

SIZE = 72
EDGE = 12
PHASES = 12
WIDTHS = (35, 36, 37, 47, 48, 49)
SPECIALISTS = {36: 4, 48: 3}
FREQUENCY = (0.09, 0.16, 0.243, 0.303, 0.379, 0.425, 0.482, 0.547, 0.602, 0.683)
DIRECTION = ((1, 0), (0, 1), (1, 0.5), (0.5, -1), (1, 1), (1, -1))
PEAK = (4, 22, 88)
SOURCES = ("point", "area")
FIELDS = ("gain", "mismatch", "variation", "remaining", "error", "output")


def fields(spec, width):
    """Build independent samples of the same continuous surface on both lattices.

    A box of width w multiplies a tone of frequency f by sinc(w*f).
    The point sample is the limit at w=0. Integrate target pixels exactly.
    Use float64 on CPU for identical byte inputs on both compute routes.
    """
    f, peak, exposure, dx, dy = torch.tensor(spec, dtype=torch.float64).T
    fx, fy = f * dx, f * dy
    q = width / SIZE
    phase = (torch.arange(PHASES, dtype=torch.float64) + 0.21837) / PHASES

    def amplitude(span):
        a = peak * torch.sinc(fx * span) * torch.sinc(fy * span)
        return a[:, None, None, None]

    def raster(n, step):
        v = (torch.arange(n, dtype=torch.float64) + 0.5) * step - 0.5
        x, y = fx[:, None] * v, fy[:, None] * v
        angle = x[:, None, :] + y[:, :, None]
        return (angle[:, None] + phase[None, :, None, None]) * (2 * math.pi)

    theta = raster(SIZE, q)[:, :, EDGE:-EDGE, EDGE:-EDGE]
    low = 127.5 + amplitude(exposure) * raster(width, 1.0).cos()
    return low.round().byte().flatten(0, 1), theta.cos(), theta.sin(), amplitude(q)


def statistics(rendered, cos, sin, amplitude):
    """Return mean amplitude ratio and powers divided by the target power.

    First isolate the fundamental at every location using the twelve phases.
    The spatial mean is one complex number. Deviation from it captures changes
    in contrast or phase with position. The remainder includes DC shifts and
    harmonics outside this pair. Accumulate over the full cycle before pooling.
    """

    def power(x):
        return x.square().mean((1, 2, 3))

    raw = rendered.reshape(-1, PHASES, SIZE, SIZE)
    y = (raw[:, :, EDGE:-EDGE, EDGE:-EDGE].double() * 255.0 - 127.5) / amplitude
    re, im = ((2 * basis * y).mean(1, True) for basis in (cos, sin))
    r, i = (v.mean((-1, -2), True) for v in (re, im))
    mismatch = power(r - 1) + power(i)
    variation = power(re - r) + power(im - i)
    remaining = 2 * power(y - re * cos - im * sin)
    error = 2 * power(y - cos)
    output = 2 * power(y)
    if not torch.allclose(
        mismatch + variation + remaining, error, rtol=1e-9, atol=1e-10
    ):
        raise ValueError("phase decomposition does not recover error power")
    return torch.stack([r.flatten(), mismatch, variation, remaining, error, output], -1)


def render(low, full, models):
    q = low.new_tensor(low.shape[-1] / SIZE)
    coord = (torch.arange(SIZE, device=low.device) + 0.5) * q - 0.5
    axis = coord.expand(len(low), -1)
    taps = bench.knots._samples(low[:, None], axis, axis, None)[:, 0]
    yield "zero", bench.resolve(low, axis, taps, torch.zeros_like(taps[:, 0]))
    if full is not None:
        _, correction = matched_luma.split_full(full, low)
        step = 0.46 / 127
        delta = (correction / step).round().clamp(-128, 127) * step
        yield "full", bench.resolve(low, axis, taps, delta)
    for label, model in models.items():
        spans = bench.htp.NPU5_SPANS if model.shape == bench.htp.NPU5_SHAPE else None
        yield label, bench.display(model, low, axis, q, spans)


@torch.inference_mode()
def evaluate(width, models, device):
    full = None
    data = {}
    if width in SPECIALISTS:
        full, path = bench.legacy(SPECIALISTS[width], device)
        data["specialist"] = bench.digest(path)
    # Each row has equal weight for horizontal, vertical and both diagonal signs.
    rows = list(itertools.product(FREQUENCY, PEAK, range(len(SOURCES))))
    digest = hashlib.sha256()
    result = {}
    for row in rows:
        x, *ref = fields([(*row, *d) for d in DIRECTION], width)
        digest.update(x.numpy().tobytes())
        ref = [t.to(device) for t in ref]
        for name, y in render(x.to(device).float() / 255.0, full, models):
            score = statistics(y, *ref).mean(0).cpu().numpy()
            result.setdefault(name, []).append(score.round(10).tolist())
    return dict(data, input=digest.hexdigest(), rows=result)


def report(table, peak=88):
    f, a, source = np.array(table["conditions"]).T
    print(
        "width source band route gain% normalized-RMS% [mismatch variation remainder total]"
    )
    for width, case in table["results"].items():
        for i, sampling in enumerate(table["sources"]):
            for label, low, high in (
                ("broad", 0, 0.25),
                ("fine", 0.25, 0.5),
                ("alias", 0.5, 1),
            ):
                mask = (a == peak) & (source == i) & (f >= low) & (f < high)
                for tag, rows in case["rows"].items():
                    value = np.asarray(rows)[mask].mean(0)
                    print(
                        width,
                        sampling,
                        label,
                        tag,
                        round(100 * value[0], 2),
                        *np.round(100 * np.sqrt(value[1:5]), 2),
                    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--device", default="cpu", choices=["cuda", "cpu"])
    parser.add_argument("--peak", type=int, choices=PEAK, default=88)
    parser.add_argument("--show", action="store_true")
    parser.add_argument("--gpu", type=Path, help="alternate standard GPU weight header")
    parser.add_argument("--npu", type=Path, help="alternate standard NPU weight header")
    args = parser.parse_args()
    if args.show:
        if args.gpu or args.npu:
            parser.error("--show uses saved results")
        report(json.loads(args.output.read_bytes()), args.peak)
        return
    if args.output.exists():
        parser.error("use a new file or --show")
    torch.set_num_threads(1)
    files = {}
    models = {}
    for name in ("gpu", "npu"):
        path = getattr(args, name)
        if path is None:
            model, path = bench.current(args.device, name == "npu")
        else:
            weights = (bench.htp if name == "npu" else bench.export).read(path)
            model = bench.distill.load(weights, args.device)
        files[name] = bench.digest(path)
        models[name] = model
    result = {
        "size": SIZE,
        "edge": EDGE,
        "phases": PHASES,
        "directions": DIRECTION,
        "sources": SOURCES,
        "fields": FIELDS,
        "weights": files,
        "conditions": list(itertools.product(FREQUENCY, PEAK, range(len(SOURCES)))),
        "results": {},
    }
    for width in WIDTHS:
        result["results"][str(width)] = evaluate(width, models, args.device)
        print("checked", width, flush=True)
    with args.output.open("x", encoding="utf-8") as f:
        json.dump(result, f, allow_nan=False, separators=(",", ":"))
    report(result, args.peak)


if __name__ == "__main__":
    main()
