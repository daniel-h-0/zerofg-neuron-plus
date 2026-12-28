"""Count one-pixel steps from quarter to native scale on each axis at 1080p.

Use kernel_steps.cpp, compiled against a single weight header. The grid includes
native and narrow or tall shapes. This probes the CPU's weight preparation, even
where a presentation path would bypass inference. No GPU or HTP work is done.
"""

import argparse
import hashlib
import json
import time
from pathlib import Path

import kernel_steps as kernels
import numpy as np


def lines(x, y, axis):
    if axis not in {"width", "height"} or len(x) < 2 or len(y) < 2:
        raise ValueError("invalid rectangle")
    for extent, limit in ((x, kernels.steps.W), (y, kernels.steps.H)):
        if extent.step != 1 or extent[0] < limit // 4 or extent[-1] > limit:
            raise ValueError("outside quarter to full scale")
    if axis == "width":
        for h in y:
            yield [(w, h) for w in x]
    else:
        for w in x:
            yield [(w, h) for h in y]


def axis_stats(exe, pct, x, y, axis, *, chunks=8):
    if chunks < 1:
        raise ValueError("need at least one scan line")
    n = 0
    counts = np.zeros((4, 5), dtype=np.int64)
    totals = np.zeros((4, 2))
    maxima = np.full((4, 3), -1.0)
    pairs = [[None] * 3 for _ in range(4)]
    scans = iter(lines(x, y, axis))
    while True:
        part = {}
        for i in range(chunks):
            row = next(scans, None)
            if row is None:
                break
            part[i] = row
        if not part:
            break
        data = kernels.collect(exe, pct, part)
        n += len(data)
        vals = data[:, :, :2].astype(np.int64)
        counts[:, :2] += vals.sum(0)
        counts[:, 2:4] += (vals > 0).sum(0)
        counts[:, 4] += (data[:, :, 3] > 0).sum(0)
        totals += data[:, :, 3:].sum(0)
        weight = np.stack(
            [data[:, :, 0], data[:, :, 2], np.sqrt(data[:, :, 3] / data[:, :, 4])], -1
        )
        indices = weight.argmax(0)
        for layer, measure in np.ndindex(4, 3):
            j = indices[layer, measure]
            value = weight[j, layer, measure]
            if value > maxima[layer, measure]:
                maxima[layer, measure] = value
                if value > 0:
                    k, col = divmod(int(j), len(part[0]) - 1)
                    pairs[layer][measure] = [list(v) for v in part[k][col : col + 2]]
    expected = len(x) * len(y) - (len(y) if axis == "width" else len(x))
    if n != expected:
        raise ValueError("incomplete domain")
    out = []
    for i, name in enumerate(["first", "second", "third", "head"]):
        changes, scales, affected, scale_steps, moved = counts[i].tolist()
        peak, absolute, fraction = maxima[i].tolist()
        out.append(
            {
                "kernel": name,
                "steps": n,
                "changed": affected,
                "count": changes,
                "scale_steps": scale_steps,
                "scale_count": scales,
                "physical_steps": moved,
                "max": int(peak),
                "max_pair": pairs[i][0],
                "max_weight_change": absolute,
                "weight_pair": pairs[i][1],
                "max_rms_fraction": fraction,
                "rms_pair": pairs[i][2],
                "rms_fraction": float(np.sqrt(totals[i, 0] / totals[i, 1])),
            }
        )
    return out


def run(exe, header, pct=0):
    if type(pct) is not int or not 0 <= pct <= 100:
        raise ValueError("sharpening must be in [0,100]")

    def pins():
        return [hashlib.sha256(p.read_bytes()).hexdigest() for p in (exe, header)]

    probe, model = pins()
    kernels.verify(exe, header)
    w, h = kernels.steps.W, kernels.steps.H
    x, y = range(w // 4, w + 1), range(h // 4, h + 1)
    result = {
        "probe": probe,
        "header": model,
        "output": [w, h],
        "minimum": [x[0], y[0]],
        "sharp": pct,
        "sizes": len(x) * len(y),
    }
    for axis in ["width", "height"]:
        result[axis] = axis_stats(exe, pct, x, y, axis)
    if [probe, model] != pins():
        raise ValueError("probe or header changed during run")
    return result


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("probe", type=Path)
    p.add_argument("header", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--sharp", type=int, default=0)
    a = p.parse_args()
    if a.output.exists():
        raise FileExistsError(a.output)
    start = time.monotonic()
    report = run(a.probe.resolve(), a.header, a.sharp)
    with a.output.open("x") as f:
        json.dump(report, f, allow_nan=False, indent=2)
        f.write("\n")
    for axis in ["width", "height"]:
        for row in report[axis]:
            print(
                axis,
                row["kernel"],
                row["steps"],
                row["changed"],
                row["count"],
                row["max"],
                row["max_pair"],
                f"{row['rms_fraction']:.7g}",
            )
    print("elapsed", round(time.monotonic() - start, 1))
