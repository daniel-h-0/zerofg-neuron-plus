"""Independent image checks on already aligned, hash-verified readback tails."""

import argparse
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np


def frame(target, shown):
    """Full-size SSIM on luma, and squared colour error separate from brightness."""
    if target.shape != shown.shape or target.ndim != 3 or target.shape[2] != 4:
        raise ValueError("expected equal RGBA frames")
    if min(target.shape[:2]) < 11 or target.dtype != np.uint8 or shown.dtype != np.uint8:
        raise ValueError("expected 8-bit samples and at least one complete 11x11 window")

    def local(x):
        # Valid windows only. Double precision avoids cancellation on
        # almost flat, bright surfaces when subtracting the squared mean.
        return cv2.GaussianBlur(x, (11, 11), 1.5)[5:-5, 5:-5]

    def components(rgba):
        r, g, b = (plane.astype("f8") for plane in cv2.split(rgba)[:3])
        return 0.299 * r + 0.587 * g + 0.114 * b, (r - b) / 2, (2 * g - r - b) / 4

    x, co, cg = components(target)
    y, u, v = components(shown)
    colour = (np.square(co - u).mean() + np.square(cg - v).mean()) / 2
    a, b = local(x), local(y)
    vx, vy = local(x * x) - a * a, local(y * y) - b * b
    cov = local(x * y) - a * b
    c1, c2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    levels = (2 * a * b + c1) / (a * a + b * b + c1)
    contrast = (2 * cov + c2) / (vx + vy + c2)
    return float((levels * contrast).mean()), float(colour)


def score(reference, capture, width, height, *, first=14, truth_sha256, tail_sha256):
    """Match the two files to the source and output hashes from a phase/ID audit."""
    if first < 1 or min(width, height) < 11:
        raise ValueError("invalid frame range or dimensions")

    def verified(path, expected):
        with path.open("rb") as f:
            if hashlib.file_digest(f, "sha256").hexdigest() != expected:
                raise ValueError(f"hash mismatch for {path}")
        return np.memmap(path, "u1", "r").reshape(-1, height, width, 4)

    truth = verified(reference, truth_sha256)
    tail = verified(capture, tail_sha256)
    # The predecessor is required by the motion checks. Scoring it here
    # would overweight the first image and compare different frame sets.
    if len(truth) <= first or len(tail) != len(truth) - first + 1:
        raise ValueError("need source first-1 through the final source, including the NPU drain")
    values = [frame(x, y) for x, y in zip(truth[first:], tail[1:], strict=True)]
    mean, colour = np.mean(values, axis=0)
    return {"frames": len(values), "ssim": float(mean), "chroma_rms": float(np.sqrt(colour))}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("reference", type=Path)
    p.add_argument("capture", type=Path)
    p.add_argument("width", type=int)
    p.add_argument("height", type=int)
    p.add_argument("--first", type=int, default=14)
    p.add_argument("--truth-sha256", required=True)
    p.add_argument("--tail-sha256", required=True)
    cv2.setNumThreads(1)
    print(json.dumps(score(**vars(p.parse_args()))))
