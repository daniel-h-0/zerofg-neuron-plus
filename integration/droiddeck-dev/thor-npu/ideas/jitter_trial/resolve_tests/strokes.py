"""Exercise fixed thin strokes and nearby phase-dependent edges without captured content."""

import argparse
from pathlib import Path

import numpy as np

from compare import FORMATS, Replay


def stroke_cases(w, h, ow):
    # Alternate bright and dark single-pixel strokes on the left pixel of
    # a 2x2 block. Keep each stroke in place across four phases.
    # The background varies enough for motion.g to register phase support.
    x = np.arange(w)
    strokes = x % 12 == 4
    low = np.full((4, h, w, 4), 255, dtype="u1")
    low[..., :3] = np.array([94, 100, 95, 99], dtype="u1")[:, None, None, None]
    low[:, :, strokes, :3] = np.where((x[strokes] % 24 == 4)[:, None], 240, 8)
    # Add a phase-dependent edge in the neighboring block on the right.
    # Its response must preserve phase support at the same fixed stroke.
    high = low.copy()
    high[:, :, x % 12 == 6, :3] = np.array([24, 210, 150, 48], dtype="u1")[:, None, None, None]
    # Avoid exactly tied round() cases near a source-pixel boundary.
    u = (np.arange(ow) + .5) * w / ow
    keep = (np.abs(u - np.rint(u)) > .02) & (u.astype(int) % 12 == 4)
    keep &= (u > 2) & (u < w - 3)
    if not keep.any():
        raise ValueError("empty stroke selection")
    return low, high, keep


def check(runner, fmt, dims):
    w, h, ow, oh = dims
    low, high, keep = stroke_cases(w, h, ow)
    residual = np.full((oh, ow), 128, dtype="u1")
    count = 0
    for phase in range(4):
        order = (phase - np.arange(8)) % 4
        for support, cycle in enumerate((low, high)):
            motion, gate, out, _ = runner.test(cycle[order], residual, phase=phase, side=0)
            if np.any(gate[:, 0]) or not np.array_equal(motion[0], motion[1]):
                raise ValueError("unexpected camera or motion change")
            changes = np.count_nonzero(out[0, :, keep, :3] != out[1, :, keep, :3])
            if bool(changes) != bool(support):
                raise ValueError(f"{fmt} {dims} phase={phase} support={support}: {changes} changed channels")
            count += 1
    return count


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("exe", type=Path)
    ap.add_argument("standard", type=Path)
    ap.add_argument("detail", type=Path)
    ap.add_argument("--gpu", type=int, default=0)
    args = ap.parse_args()
    total = 0
    for fmt in FORMATS:
        for dims in ((64, 48, 96, 72), (63, 49, 126, 98)):
            with Replay(args.exe, args.gpu, dims, fmt, args.standard, args.detail) as runner:
                total += check(runner, fmt, dims)
    print(f"{total} fixed-stroke cases passed")


if __name__ == "__main__":
    main()
