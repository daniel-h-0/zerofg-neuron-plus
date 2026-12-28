"""How much of Lab 13 Full's correction can the four shared knots represent?

This is a per-image fit to the teacher's predictions. No target pixels enter
the projection. Both controls use R8. Neither predicts runtime or student cost.
Sintel © copyright Blender Foundation | www.sintel.org | CC BY 3.0.
"""

import argparse
import json
from pathlib import Path

import matched_luma as matched
import numpy as np
import torch
import validation_luma as bench
from torch.nn import functional as F

SOURCE = bench.ROOT / "measurements/evidence/spatial/matched-luma-27.json"


def dense(full, low):
    """Full's unrounded correction on every translation of the input lattice.

    The 3:2 head normally steps two texels at a time. Use stride one to
    evaluate all four origins. Each column then supplies offsets -1/6,
    1/2 and 7/6. Regroup them as 1/6, 1/2 and 5/6 within each input cell.
    The 2:1 head's two offsets are -1/4 and 1/4. In both cases skip the
    first source cell and the final two, so no extra head padding is needed.
    """
    m = full.phases
    if (
        (full.side, m) not in ((3, 3), (4, 2))
        or low.ndim != 3
        or low.shape[-2] != low.shape[-1]
    ):
        raise ValueError("expected square luma batches and a Full specialist")
    n = low.shape[-1] - 3
    z = low[:, None]
    for index, kernel in enumerate(full.kernels()):
        if index:
            z = F.prelu(z, full.slope[index - 1].flatten())
        z = F.conv2d(F.pad(z, (1,) * 4, "replicate"), kernel)
    v = z.reshape(len(low), m, m, *z.shape[-2:])
    k = 3 - m
    cells = torch.stack(
        [
            v[:, m - 1 - j, m - 1 - i, k + j : k + j + n, k + i : k + i + n]
            for j in range(m)
            for i in range(m)
        ],
        1,
    )
    return F.pixel_shuffle(cells, m)[:, 0]


class Projection:
    """A separable least squares fit, with one matrix per shape."""

    def __init__(self, side, width, device):
        if side not in (3, 4) or width < 8 or (side == 3 and width % 2):
            raise ValueError("invalid specialist or input width")
        self.side = side
        self.q = 2.0 / side
        self.phases = 3 if side == 3 else 2
        self.width = width
        self.cells = width - 3
        m, n = self.phases, self.cells
        i = torch.arange(n * m)
        f = (i % m + 0.5).double() / m
        t = 4 * f * (1 - f)
        x = torch.zeros(n * m, 2 * n + 1, dtype=torch.float64)
        for j, row in enumerate((1 - f - 0.5 * t, t, f - 0.5 * t)):
            x[i, 2 * (i // m) + j] = row
        # At 2x there is one more unknown than sample on each axis.
        # Regularize that solve. Keep 3:2 an ordinary least squares fit.
        self.ridge = 0.0 if side == 3 else 0.001
        gram = x.T @ x + self.ridge * torch.eye(x.shape[1], dtype=x.dtype)
        self.matrix = x.float().to(device)
        self.inverse = torch.linalg.solve(gram, x.T).float().to(device)
        # A knot shared by two cells must be encoded only once.
        parity = torch.arange(2 * n + 1, device=device) % 2
        taper = bench.knots.taper(torch.ones(1, 4, 1, 1, device=device), self.q, self.q)
        self.step = taper.flatten()[parity[:, None] * 2 + parity] * (
            float(bench.export.RANGE) / 127.0
        )

    def fit(self, samples):
        if samples.shape[-2:] != (self.matrix.shape[0],) * 2:
            raise ValueError("incomplete phase lattice")
        return self.inverse @ samples @ self.inverse.T

    def quantize(self, nodes):
        return (nodes / self.step + 0.5).floor().clamp(-127, 127) * self.step

    def reconstruct(self, nodes):
        return self.matrix @ nodes @ self.matrix.T

    def aligned(self, samples):
        """Return the central square and its index in Full's ordinary output."""
        stride = 2 if self.side == 3 else 1
        start = (self.phases + 1) // stride
        aligned = samples[:, ::stride, ::stride]
        pos = slice(start, start + aligned.shape[-1])
        return aligned, pos


@torch.inference_mode()
def evaluate(images, side, device, control):
    src, ref = bench.train_sintel.prepare(torch.from_numpy(images).to(device), side)
    net, path = bench.legacy(side, device)
    digest = bench.digest(path)
    if digest != control["weights"]["full"]:
        raise ValueError("different Full weights")
    projection = Projection(side, src.shape[-1], device)
    q = src.new_tensor(projection.q, dtype=torch.float32)
    coord = (torch.arange(96, device=device) + 0.5) * q - 0.5
    scores, sheets, deltas = {}, {}, []
    for channel, exposure in enumerate(bench.SAMPLES):
        totals = {}
        errors = torch.zeros(9, 4, dtype=torch.float64, device=device)
        for start in range(0, len(src), matched.BATCH):
            group = start // matched.SHEET
            low = src[start : start + matched.BATCH, channel].float() / 255.0
            raw = dense(net, low)
            nodes = projection.fit(raw)
            plain = projection.reconstruct(nodes)
            packed = projection.reconstruct(projection.quantize(nodes))
            teacher, pos = projection.aligned(raw)
            if pos.start > 6 or pos.stop < 90:
                raise ValueError("projection omits scored samples")
            _, original = matched.split_full(net, low)
            torch.testing.assert_close(
                teacher, original[:, pos, pos], atol=2.0e-6, rtol=0.002
            )
            step = 0.46 / 127
            variants = {
                "full_float": original,
                "full_byte": (original / step).round().clamp(-128, 127) * step,
            }
            for key, field in (("fit_float", plain), ("fit_byte", packed)):
                delta = torch.zeros_like(original)
                delta[:, pos, pos] = projection.aligned(field)[0]
                variants[key] = delta
            # Only now expose the original targets to the scorer.
            truth = ref[start : start + len(low), 0].float() / 255.0
            axis = coord.expand(len(low), -1)
            taps = bench.knots._samples(low[:, None], axis, axis, None)[:, 0]
            for name, delta in variants.items():
                result = bench.resolve(low, axis, taps, delta)
                if name not in totals:
                    totals[name] = torch.zeros(9, 7, dtype=torch.float64, device=device)
                totals[name][group] += bench.statistics(result, truth)
            differences = (
                original,
                variants["full_byte"] - original,
                variants["fit_float"] - original,
                variants["fit_byte"] - original,
            )
            errors[group] += torch.stack(
                [
                    v[:, 6:-6, 6:-6].square().sum(dtype=torch.float64)
                    for v in differences
                ]
            )
        for label, totals_by_sheet in totals.items():
            scores.setdefault(label, []).append(
                bench.scores(totals_by_sheet.sum(0), len(src) * matched.WINDOW**2)
            )
            sheets.setdefault(label, []).append(totals_by_sheet.cpu().tolist())
        deltas.append(errors.cpu().tolist())
        print(
            side / 2.0,
            exposure,
            *(f"{k} {rows[-1][0]:.5f}" for k, rows in scores.items()),
            flush=True,
        )
    for label in ("full_byte", "full_float"):
        np.testing.assert_allclose(
            scores[label], control["rows"][label], rtol=0.0, atol=0.0003
        )
    return {
        "full": digest,
        "ridge": projection.ridge,
        "rows": scores,
        "sums": sheets,
        "residual2": deltas,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bank", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--device", choices=("cpu", "cuda"), default="cpu")
    args = parser.parse_args()
    if args.output.exists():
        parser.error("use a fresh output file")
    torch.set_num_threads(1)
    torch.backends.cuda.matmul.allow_tf32 = False
    torch.backends.cudnn.allow_tf32 = False
    control = json.loads(SOURCE.read_bytes())
    bank = bench.sintel.load(args.bank, "val")
    if (
        bank.shape != (9 * matched.SHEET, 1, 192, 192)
        or matched.SHEET % matched.BATCH
        or list(bench.SAMPLES) != control["samples"]
        or list(bench.FIELDS) != control["fields"]
        or matched.WINDOW != 84
    ):
        raise ValueError("unexpected bank, batch or metric definition")
    result = {
        "parent": bench.digest(SOURCE),
        "validation": bench.sintel.SPLITS["val"][3],
        "residual_fields": ["full", "rounding", "projection", "projected_rounding"],
        "scales": {
            str(side): evaluate(bank, side, args.device, control["scales"][str(side)])
            for side in (3, 4)
        },
    }
    with args.output.open("x", encoding="utf-8") as f:
        print(json.dumps(result, separators=(",", ":"), allow_nan=False), file=f)


if __name__ == "__main__":
    main()
