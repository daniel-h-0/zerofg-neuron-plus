"""Change the luma correction and the first clamp independently on Full's validation set.

Sintel © copyright Blender Foundation | www.sintel.org | CC BY 3.0.
Float evaluation. The byte control quantizes the specialist head, not its hidden layers.
"""

import argparse
import json
from pathlib import Path

import numpy as np
import torch
import validation_luma as bench
from torch.nn import functional as F

SOURCE = bench.ROOT / "measurements/evidence/spatial/validation-ramp-27.json"
SHEET = 192
BATCH = 32
WINDOW = 84


def split_full(full, low):
    """Remove the fixed reconstruction *before* the display range clamp."""
    x = low[:, None]
    padded = F.pad(x, (2,) * 4, "replicate")
    if full.side == 3:
        padded = F.pixel_unshuffle(padded, 2)
    base = F.pixel_shuffle(F.conv2d(padded, full.basis), full.phases)[:, 0]
    raw = full.render(x, borders=True)[:, 0]
    return raw.clamp(0, 1), raw - base


def predict(low, q, coord, full, models, *, sweep=False):
    axis = coord.expand(len(low), -1)
    taps = bench.knots._samples(low[:, None], axis, axis, None)[:, 0]
    native, residual = split_full(full, low)
    yield "original", native
    # Grid15 and Grid20 store one signed correction per output pixel
    # in R8_UNORM. The continuous heads quantize before interpolation.
    step = 0.46 / 127
    changes = {
        "zero": torch.zeros_like(residual),
        "full_float": residual,
        "full_byte": (residual / step).round().clamp(-128, 127) * step,
    }
    for route, (model, _) in models.items():
        spans = bench.distill.NPU5_SPANS if route.removeprefix("trial_") == "npu" else None
        changes[route] = bench.distill.correction(
            model, low, axis, axis, q, q, torch.zeros_like(q), spans
        )
    for label, delta in changes.items():
        yield label, bench.resolve(low, axis, taps, delta)
        if sweep and label == "zero":
            # At strength zero the compositor also restores cubic on quiet
            # patches. Keep this distinct from sending four neutral bytes.
            yield "disabled", bench.resolve(low, axis, taps, delta, strength=0.0)
        if sweep and label in models:
            for pct in (50, 75, 125):
                level = pct / 100.0
                yield f"{label}_{pct}", bench.resolve(
                    low, axis, taps, delta * level, strength=level
                )
        if label != "full_float":
            yield (
                label + "_open",
                bench.resolve(low, axis, taps, delta, skip_first_clamp=True),
            )


def compare_weights(files, control):
    if set(control) != {"full", "gpu", "npu"} or any(
        files.get(k) != v for k, v in control.items()
    ):
        raise ValueError("weights differ from the R8 comparison")
    if files.keys() != control.keys() and (
        files.keys() - control.keys() != {"trial_gpu", "trial_npu"}
        or len(set(files.values())) != len(files)
    ):
        raise ValueError("supply two distinct trial networks")


@torch.inference_mode()
def evaluate(host, side, models, device, anchor, *, sweep=False):
    src, ref = bench.train_sintel.prepare(torch.from_numpy(host).to(device), side)
    full, path = bench.legacy(side, device)
    files = {
        "full": bench.digest(path),
        **{k: bench.digest(p) for k, (_, p) in models.items()},
    }
    compare_weights(files, anchor["weights"])
    q = torch.tensor(2.0 / side, device=device)
    coord = (torch.arange(96, device=device) + 0.5) * q - 0.5
    scores, sheets = {}, {}
    for channel, name in enumerate(bench.SAMPLES):
        totals = {}
        for start in range(0, len(src), BATCH):
            group = start // SHEET
            low = src[start : start + BATCH, channel].float() / 255.0
            truth = ref[start : start + BATCH, 0].float() / 255.0
            for label, pred in predict(low, q, coord, full, models, sweep=sweep):
                if label not in totals:
                    totals[label] = torch.zeros(
                        9, 7, dtype=torch.float64, device=device
                    )
                totals[label][group] += bench.statistics(pred, truth)
        for label, data in totals.items():
            scores.setdefault(label, []).append(
                bench.scores(data.sum(0), len(src) * WINDOW**2)
            )
            sheets.setdefault(label, []).append(data.cpu().tolist())
        print(
            side / 2.0,
            name,
            *(f"{k} {table[-1][0]:.4f}" for k, table in scores.items()),
            flush=True,
        )
    for label, control in (("original", "full"), ("gpu", "gpu"), ("npu", "npu")):
        np.testing.assert_allclose(
            scores[label], anchor["rows"][control], rtol=0.0, atol=0.0003
        )
    return {"weights": files, "rows": scores, "sums": sheets}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bank", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--device", default="cpu")
    parser.add_argument(
        "--trial", type=Path, help="additional root containing both trial headers"
    )
    parser.add_argument(
        "--decode-sweep", action="store_true", help="also vary decode strength at 0%% sharpening"
    )
    args = parser.parse_args()
    anchor = json.loads(SOURCE.read_bytes())
    bank = bench.sintel.load(args.bank, "val")
    if (
        bank.shape != (9 * SHEET, 1, 192, 192)
        or bench.sintel.SPLITS["val"][3] != anchor["validation"]
        or list(bench.SAMPLES) != anchor["samples"]
        or list(bench.FIELDS) != anchor["fields"]
    ):
        raise ValueError("unexpected validation data or score definitions")
    torch.backends.cuda.matmul.allow_tf32 = False
    torch.backends.cudnn.allow_tf32 = False
    models = {k: bench.current(args.device, k == "npu") for k in ("gpu", "npu")}
    if args.trial:
        for route in ("gpu", "npu"):
            models["trial_" + route] = bench.current(
                args.device, route == "npu", root=args.trial
            )
    result = {
        "parent": bench.digest(SOURCE),
        "samples": bench.SAMPLES,
        "fields": bench.FIELDS,
        "totals": [
            "error2",
            "abs",
            "edge_abs",
            "edges",
            "truth2",
            "dot",
            "prediction2",
        ],
        "pixels_per_sheet": SHEET * WINDOW**2,
        "scales": {
            str(side): evaluate(
                bank, side, models, args.device, anchor["scales"][str(side)],
                sweep=args.decode_sweep,
            )
            for side in bench.CHECK
        },
    }
    with args.output.open("x") as f:
        print(json.dumps(result, allow_nan=False, separators=(",", ":")), file=f)


if __name__ == "__main__":
    main()
