"""Distinguish phase-dependent shading from real, very slow movement.

All twelve panels have a textured surround for phase registration. The
reference is evaluated at output pixel centres. Only the first three
panels contain unwanted shading in the low-resolution observations.
"""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from camera_samples import JITTER
from phase_motion import EXTRA_SIZES, FIELDS, FRAMES, SIZES, measure
from surface_chart import PANEL, render

REGIONS = (
    "highlight_3",
    "highlight_6",
    "highlight_10",
    "pan_036",
    "pan_086",
    "pan_180",
    "edge",
    "wire",
    "pattern",
    "pulse",
    "rise",
    "colour",
)
# Different directions, starting phases, noise samples and dimensions
# for diagnosis, a second check, and a final set after choosing the rule.
CASES = {
    138: SIZES,
    92: EXTRA_SIZES,
    277: EXTRA_SIZES,
    1731: EXTRA_SIZES,
    1497: EXTRA_SIZES,
}
LABELS = "".join(
    f"{i} {i % 4} {JITTER[i % 4, 0]} {JITTER[i % 4, 1]}\n" for i in range(FRAMES)
)


def signal(index, t, a, b, base, rng, seed, truth):
    """Luma in byte levels, except for the last panel which changes red and blue."""

    def shine(s):
        return 92 * np.cos(0.052 * s) + 5 * np.sin(0.41 * s + 0.14 * b)

    if index < 3:
        value = base + 0.66 * shine(a)
        if not truth:
            # The phase bias sums to zero. The exposure noise is independent.
            bias = (1.0, -0.42, 0.22, -0.8)[(t + seed) % 4]
            value += (3.0, 6.0, 10.0)[index] * bias
            value += rng.normal(0, (0.33, 0.87, 1.3)[index], value.shape)
        return value
    if index < 6:
        travel = (t - 20, max(t - 18, 0), max(t - 19, 0))[index - 3]
        speed = (0.036, 0.086, 0.18)[index - 3]
        return base + 0.78 * shine(a - travel * speed)
    if index == 6:
        return base + 48 * np.tanh((a - 0.14 * (t - 18)) / 2.35)
    if index == 7:
        return base + 87 * np.exp(-0.36 * (a - 0.21 * (t - 18)) ** 2)
    if index == 8:
        return (
            base
            + 7 * np.cos(0.69 * (a - 0.13 * (t - 18)) + 0.25 * b)
            + 11 * np.sin(0.48 * a + 0.31 * b + 0.042 * t)
        )
    if index == 9:
        return (
            base + 0.51 * shine(a) + 9.5 * np.sin(2 * np.pi * t / 3.96 + seed * 0.472)
        )
    if index == 10:
        return base + 0.52 * shine(a) + min(16, max(0, t - 19)) * 0.32
    return (base + 0.25 * shine(a))[..., None] + np.sin((a - 0.23 * t) * 0.18)[
        ..., None
    ] * np.array([30.0, 0.0, -19.0])


def draw(size, t, seed, *, truth=False):
    if (
        seed not in CASES
        or size not in ((PANEL,) if truth else CASES[seed])
        or not 0 <= t < FRAMES
    ):
        raise ValueError("unexpected slow motion chart")
    w, h = size
    pw, ph = PANEL
    jx, jy = (0.0, 0.0) if truth else JITTER[t % 4]
    sx = (np.arange(w, dtype="f4") + 0.5) * (pw / w)
    sy = (np.arange(h, dtype="f4") + 0.5) * (ph / h)
    u, v = sx - jx * pw / w, sy[:, None] - jy * ph / h
    frame = np.full((h, w, 4), 255, "u1")
    anchor = (
        133
        + 53 * np.sin(0.58 * u - 0.29 * v)
        + 43 * np.cos(0.42 * v + 0.57 * u)
        + 18 * np.cos(0.13 * u + 0.34 * v)
    )
    frame[..., :3] = np.rint(anchor)[..., None]
    rng = np.random.default_rng(seed * 1024 + t)
    for index in range(len(REGIONS)):
        r, c = divmod(index, 4)
        ix = np.flatnonzero(np.abs(sx - 192 * c - 96) < 86)
        iy = np.flatnonzero(np.abs(sy - 144 * r - 72) < 62)
        x, y = u[ix] - 192 * c - 96, v[iy] - 144 * r - 72
        theta = 0.19 + index * 0.71 + seed * 0.472
        a = x * np.cos(theta) + y * np.sin(theta)
        b = y * np.cos(theta) - x * np.sin(theta)
        base = 112 + 0.07 * x + 0.13 * y + 3 * np.cos(0.23 * b)
        val = signal(index, t, a, b, base, rng, seed, truth)
        if val.ndim == 2:
            val = val[..., None] + np.array([12.0, 0.0, -9.0], dtype="f4")
        frame[iy[:, None], ix, :3] = np.clip(val + 0.5, 0, 255)
    return frame


def generate(size, seed, *, truth=False):
    return np.stack([draw(size, t, seed, truth=truth) for t in range(FRAMES)])


def digest(data):
    return hashlib.sha256(data).hexdigest()


def replay(chain, size, seed, worker=None, full=False):
    source = generate(size, seed)
    reference = generate(PANEL, seed, truth=True)
    shown, packet = render(chain, source, LABELS, True, worker, full)
    return {
        "source": digest(source),
        "reference": digest(reference),
        "packet": packet,
        "output": digest(shown),
        "metrics": measure(shown, reference).tolist(),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("chain", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--worker", type=Path)
    mode.add_argument("--full", action="store_true")
    args = parser.parse_args()
    print(
        json.dumps(
            {
                "chain": digest(args.chain.read_bytes()),
                "worker": digest(args.worker.read_bytes()) if args.worker else None,
                "labels": digest(LABELS.encode()),
                "regions": REGIONS,
                "fields": FIELDS,
                "cases": {
                    f"{seed}-{w}x{h}": replay(
                        args.chain, (w, h), seed, args.worker, args.full
                    )
                    for seed, sizes in CASES.items()
                    for w, h in sizes
                },
            },
            allow_nan=False,
            separators=(",", ":"),
        )
    )


if __name__ == "__main__":
    main()
