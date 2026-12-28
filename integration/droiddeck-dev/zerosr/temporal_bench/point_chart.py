"""Measure preserved small lights, trails and delayed extinction in a known scene.

A frame has 180 signed spots on uniform surfaces, with a textured surround
for phase registration. Rows change the lens width. Columns change motion.
The sampling positions vary independently of the choice of reconstruction.
Measure both point-sampled and area-averaged truth at the output.
"""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from camera_samples import JITTER, luma
from surface_chart import PANEL, render

FRAMES = 40
START = 12
SIGMA = (0.39, 0.68, 1.18)
MOTION = ("fixed", "drift", "travel", "blink")
AMPLITUDE = (18, 36, 76, 116, 41)
# Stop, remain dark, then resume. Never score a loop boundary.
OFF = (16, 29)
ON = (20, 34)
NOISE = {44771: 0.0, 31307: 0.65, 62831: 1.4, 90497: 0.0, 56493: 0.87, 22961: 2.1}
SIZES = ((512, 288), (384, 216), (454, 255), (632, 357))
FIELDS = (
    "pixel",
    "box",
    "change",
    "peak",
    "extra",
    "miss",
    "off1",
    "off2",
    "off3",
    "on1",
)
# Integrate a Gaussian over [-.5,.5] per axis. The smallest sigma is 0.39.
ABSCISSA, WEIGHT = np.polynomial.legendre.leggauss(8)


def psf(u, width, average):
    if not average:
        return np.exp(-0.5 * (u / width) ** 2)
    return sum(
        0.5 * w * np.exp(-0.5 * ((u + 0.5 * d) / width) ** 2)
        for d, w in zip(ABSCISSA, WEIGHT)
    )


def spots(seed):
    if seed not in NOISE:
        raise ValueError("unknown spot layout")
    rng = np.random.default_rng(seed)
    # 3 widths x 4 movements x 3 rows x 5 columns.
    shape = (len(SIGMA), len(MOTION), 3, 5)
    base = 128.0
    sign = rng.choice(np.array([-1.0, 1.0]), shape)
    angle = rng.random(shape) * 2 * np.pi
    phase = rng.random(shape) * 2 * np.pi
    centre = rng.random((*shape, 2)) - 0.5
    speed = np.array([0.0, 0.38, 1.75, 0.13])[None, :, None, None]
    # Smooth paths, bounded independently of speed.
    path = 4.1 * np.sin(
        np.arange(FRAMES)[:, None, None, None, None] * speed / 4.1 + phase
    )
    strength = sign * np.array(AMPLITUDE)
    live = np.broadcast_to(strength, (FRAMES, *shape)).copy()
    for f, t in zip(OFF, ON):
        live[f:t, :, 3] = 0.0
    return (
        base,
        sign,
        live,
        path * np.cos(angle) + centre[..., 0],
        path * np.sin(angle) + centre[..., 1],
    )


def projection(t, temporal):
    return JITTER[t % 4] if temporal else (0, 0)


def ledger(temporal):
    return "".join(
        f"{t} {t % 4} {x} {y}\n"
        for t in range(FRAMES)
        for x, y in (projection(t, temporal),)
    )


def generate(size, seed, temporal, *, reference=False, average=False):
    """Sample at the specified positions. The input here is point sampled."""
    w, h = size
    ow, oh = PANEL
    if (reference and tuple(size) != PANEL) or (average and not reference):
        raise ValueError("invalid reference scale")
    if not 1 <= w <= ow or not 1 <= h <= oh:
        raise ValueError("invalid input scale")
    base, _sign, amp, cx, cy = spots(seed)
    if reference:
        x = np.arange(32) - 15.5
        s = np.array(SIGMA)[None, :, None, None, None, None]
        a = psf(x - cx[..., None], s, average)
        b = psf(x - cy[..., None], s, average)
        return (amp[..., None, None] * a[..., None, :] * b[..., :, None]).astype("f4")
    rgba = np.full((FRAMES, h, w, 4), 255, "u1")
    noise = NOISE[seed]
    rng = np.random.default_rng(seed + 40237)
    # Use coordinates before adding the camera offset to avoid moving
    # the borders, where all the spots have negligible support.
    sx = (np.arange(w) + 0.5) * ow / w
    sy = (np.arange(h) + 0.5) * oh / h
    inx = (sx % 192 >= 16) & (sx % 192 < 176)
    iny = (sy % 144 >= 24) & (sy % 144 < 120)
    col = (sx[inx] // 192).astype(int)
    row = (sy[iny] // 144).astype(int)
    ix = ((sx[inx] % 192 - 16) // 32).astype(int)
    iy = ((sy[iny] % 144 - 24) // 32).astype(int)
    q = (row[:, None], col, iy[:, None], ix)
    sigma = np.array(SIGMA)[row, None]
    for t, pic in enumerate(rgba):
        jx, jy = projection(t, temporal)
        x = sx - jx * ow / w
        y = sy - jy * oh / h
        plane = (
            125
            + 52 * np.sin(0.58 * x - 0.29 * y[:, None])
            + 43 * np.cos(0.42 * y[:, None] + 0.57 * x)
            + 17 * np.cos(0.13 * x + 0.34 * y[:, None])
        )
        dx = x[inx] - 192 * col - 32 * (ix + 1) - cx[t][q]
        dy = (y[iny] - 144 * row - 32 * iy - 40)[:, None] - cy[t][q]
        plane[np.ix_(iny, inx)] = base + amp[t][q] * np.exp(
            -0.5 * (dx * dx + dy * dy) / sigma**2
        )
        if noise:
            plane += rng.standard_normal((h, w), dtype="f4") * noise
        pic[..., :3] = np.clip(plane + 0.5, 0, 255)[..., None]
    return rgba, ledger(temporal)


def crops(out):
    if out.shape != (FRAMES, PANEL[1], PANEL[0], 4):
        raise ValueError("invalid output")
    # Each spot has its own 32 x 32 area. Only the central 20 x 20
    # contributes to the score to avoid leakage from the surround.
    blocks = out.reshape(FRAMES, 3, 144, 4, 192, 4)[:, :, 24:120, :, 16:176]
    cells = blocks.reshape(FRAMES, 3, 3, 32, 4, 5, 32, 4).transpose(
        0, 1, 4, 2, 5, 3, 6, 7
    )
    return luma(cells)


def score(patch, seed):
    """Average each width and motion separately, retaining signed peak bias.

    Each switch-off score is the remaining peak in the spot's original
    polarity. Switch-on is the signed difference to the returning peak.
    """
    a = generate(PANEL, seed, False, reference=True)
    b = generate(PANEL, seed, False, reference=True, average=True)
    base, polarity, *_ = spots(seed)
    if a.shape != patch.shape:
        raise ValueError("unexpected observations")
    trim = (slice(None),) * 5 + (slice(6, 26),) * 2
    got = patch[trim] - base
    direct = a[trim]
    err = got - direct
    box = got - b[trim]

    def rms(v):
        return np.sqrt(np.mean(v.astype("f8") ** 2, axis=(0, 3, 4, 5, 6)))

    def peak(v):
        return np.max(polarity[None, ..., None, None] * v, axis=(-1, -2))

    def avg(v):
        return v.mean((0, 3, 4))

    delta = peak(got) - peak(direct)
    excess = np.max(polarity[None, ..., None, None] * err, (-1, -2))
    missed = np.max(-polarity[None, ..., None, None] * err, (-1, -2))
    values = [
        rms(err[START:]),
        rms(box[START:]),
        rms(np.diff(err[START:], axis=0)),
        avg(delta[START:]),
        avg(excess[START:]),
        avg(missed[START:]),
    ]
    for i in range(3):
        v = np.maximum(peak(got)[np.array(OFF) + i], 0.0)
        values.append(avg(v))
    values.append(avg(delta[list(ON)]))
    # Only the blinking targets have switch events.
    arr = np.stack(values, -1).round(6)
    return [[r[:6] if i != 3 else r for i, r in enumerate(s)] for s in arr.tolist()]


def digest(data):
    return hashlib.sha256(data).hexdigest()


def replay(chain, size, seed, temporal=True, worker=None, full=False):
    source, labels = generate(size, seed, temporal)
    out, knots = render(chain, source, labels, temporal, worker, full)
    return {
        "source": digest(source),
        "labels": digest(labels.encode()),
        "worker": knots,
        "output": digest(out),
        "scores": score(crops(out), seed),
    }


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("chain", type=Path)
    route = ap.add_mutually_exclusive_group()
    route.add_argument("--worker", type=Path)
    route.add_argument("--full", action="store_true")
    ap.add_argument("--single", action="store_true")
    ap.add_argument("--seed", type=int, default=44771, choices=NOISE.keys())
    ap.add_argument("--size", nargs=2, type=int)
    args = ap.parse_args()
    print(
        json.dumps(
            {
                "exe": digest(args.chain.read_bytes()),
                "worker": digest(args.worker.read_bytes()) if args.worker else None,
                "full": args.full,
                "temporal": not args.single,
                "seed": args.seed,
                "cases": {
                    f"{w}x{h}": replay(
                        args.chain,
                        (w, h),
                        args.seed,
                        not args.single,
                        args.worker,
                        args.full,
                    )
                    for w, h in ([args.size] if args.size else SIZES)
                },
            },
            separators=(",", ":"),
            allow_nan=False,
        )
    )
