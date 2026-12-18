"""Compare eight probe warm-up midpoints with odd frames from a 120 Hz reference."""
import argparse
from pathlib import Path

import numpy as np


def rgb(path):
    return np.memmap(path, mode="r", dtype=np.uint8).reshape(-1, 1080, 1920, 4)[..., :3]


def score(reference, estimates):
    def mse(a, b):
        return np.mean((a.astype(np.float32) - b) ** 2, dtype=np.float64)
    if len(reference) < 17 or any(len(x) != 8 for x in estimates):
        raise ValueError("need 17+ reference frames and eight generated frames per candidate")
    errors = []
    for i in range(8):
        a, target, b = reference[2*i:2*i+3]
        blend = (a.astype(np.float32) + b) / 2
        errors.append([mse(a, target), mse(blend, target),
                       *(mse(x[i], target) for x in estimates)])
    return 10 * np.log10(255**2 / np.mean(errors, axis=0))


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("reference", type=Path)
    ap.add_argument("candidates", type=Path, nargs="+")
    args = ap.parse_args()
    labels = ["hold-1080", "blend-1080", *(p.stem for p in args.candidates)]
    for name, value in zip(labels, score(rgb(args.reference), list(map(rgb, args.candidates)))):
        print(f"{name}: {value:.3f} dB")
