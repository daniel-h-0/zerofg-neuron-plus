"""Which integer layer changes in the same seven resize sweeps?"""

import argparse
import hashlib
import io
import json
import subprocess
from pathlib import Path

import htp
import numpy as np
import scale_steps as steps


def verify(exe, header):
    model = htp.read(header)
    if model["shape"] != htp.NPU5_SHAPE or model["last"].shape != (6, 4, 16):
        raise ValueError("expected six terms and 32 input filters")
    data = [model[f"w.{i}"].transpose(0, 3, 4, 2, 1) for i in range(3)]
    data.append(model["last"].transpose(0, 2, 1))
    data.extend(model[f"slope.{i}"] for i in range(3))
    if subprocess.check_output([exe, "--tables"]) != b"".join(
        t.tobytes() for t in data
    ):
        raise ValueError("probe and supplied weight header differ")


def collect(exe, pct, sweeps):
    if not sweeps or any(len(sizes) < 2 for sizes in sweeps.values()):
        raise ValueError("each sweep needs two or more input sizes")
    lines = []
    for sizes in sweeps.values():
        for j, (w, h) in enumerate(sizes):
            lines.append(f"{w} {h} {steps.W} {steps.H} {pct} {int(j == 0)}\n")
    raw = subprocess.check_output([exe], input="".join(lines).encode())
    a = np.loadtxt(io.BytesIO(raw), ndmin=2)
    if (
        a.shape != (len(lines) - len(sweeps), 20)
        or not np.isfinite(a).all()
        or (a < 0).any()
    ):
        raise ValueError("invalid kernel probe output")
    x = a.reshape(len(a), 4, 5)
    dims = np.array([800, 4608, 2304, 64])
    widths = np.array([32, 16, 16, 4])
    if ((x[:, :, 0] > dims) | (x[:, :, 1] > widths)).any():
        raise ValueError("wrong network")
    measures = x[:, :, :2]
    if (measures != np.floor(measures)).any() or (x[:, :, 4] <= 0).any():
        raise ValueError("invalid counts or reference energy")
    if ((x[:, :, 2] > 0) & ~(measures > 0).any(axis=2)).any():
        raise ValueError("unchanged filters must have zero movement")
    if not np.array_equal(x[:, :, 2] > 0, x[:, :, 3] > 0):
        raise ValueError("inconsistent peak and squared changes")
    return x


def summary(x):
    """Pool squared physical weights. Counts are per coefficient, per step."""
    result = []
    for i, k in enumerate(("first", "second", "third", "head")):
        codes, scales, high, energy, mass = x[:, i].T
        result.append(
            {
                "kernel": k,
                "steps": len(x),
                "changed": int((codes > 0).sum()),
                "count": int(codes.sum()),
                "max": int(codes.max()),
                "scale_steps": int((scales > 0).sum()),
                "scale_count": int(scales.sum()),
                "max_weight_change": float(high.max()),
                "rms_fraction": float(np.sqrt(energy.sum() / mass.sum())),
            }
        )
    return result


def run(exe, header, sweeps):
    verify(exe, header)
    rows = {
        "header": hashlib.sha256(header.read_bytes()).hexdigest(),
        "probe": hashlib.sha256(exe.read_bytes()).hexdigest(),
        "sweeps": {},
    }
    for pct in (0, 10, 100):
        x = collect(exe, pct, sweeps)
        result = {"all": summary(x)}
        i = 0
        for name, line in sweeps.items():
            j = i + len(line) - 1
            result[name] = summary(x[i:j])
            i = j
        rows["sweeps"][str(pct)] = result
    return rows


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("probe", type=Path)
    p.add_argument("header", type=Path)
    p.add_argument("output", type=Path)
    a = p.parse_args()
    result = run(a.probe.resolve(), a.header, steps.intervals())
    with a.output.open("x") as out:
        json.dump(result, out, allow_nan=False, indent=2)
        out.write("\n")
    print(
        "Sharp %  Kernel    Steps    Steps with changes    Codes changed    Relative RMS"
    )
    for key, obj in result["sweeps"].items():
        for k in obj["all"]:
            print(
                f"{key:>7}  {k['kernel']:<8} {k['steps']:6} {k['changed']:21} {k['count']:16} {k['rms_fraction']:15.6g}"
            )
