"""Measure structured noise separately from the camera prediction score.

Choose *all* masks from the same eight source images before comparing
any methods. Non-overlapping 12 x 12 tiles contain complete periods at
both 1.5x and 2x. At other ratios use the projected input grid directly.
Intensity units are YCoCg luma on the original 0 to 255 scale.
"""

import numpy as np
from camera_samples import JITTER

TILE = 12
GROUPS = ("quiet", "phase", "flat")
FIELDS = ("high", "grid", "change", "red_blue", "cycle")


def projection(src, first, output=(1920, 1080), *, surround=False):
    """Detrend eight source luma frames per phase at fixed output tile centres.

    With surround=True include two extra input pixels on each side and
    return only the inner tiles. Never pad an edge into a smooth surface.
    """
    if not isinstance(first, (int, np.integer)) or first not in range(4):
        raise ValueError("unknown starting phase")
    frames, h, w = src.shape
    ow, oh = output
    if (
        frames != 8
        or min(ow, oh) < TILE
        or ow % TILE
        or oh % TILE
        or min(w / ow, h / oh) < 0.5
        or max(w / ow, h / oh) > 1.0
        or min(w, h) < 24
        or not np.isfinite(src).all()
    ):
        raise ValueError("expected two phase cycles and 12-pixel tiles at 1-2x")

    # Hold the source sample set fixed across methods and draws. The
    # rectilinear support contains as many independent pixels as fit.
    def locations(n, side):
        k = int(TILE * n / side)
        centres = (np.arange(side // TILE) + 0.5) * TILE * (n / side) - 0.5
        ix = (
            np.rint(centres - (k - 1) / 2.0).astype(int)[:, None]
            + np.arange(k)[None, :]
        )
        if ix.min() < 0 or ix.max() >= n:
            raise ValueError("tile outside source")
        if surround:
            # Preserve the original origin even at half-integer centres.
            return ix[1:-1, :1] + np.arange(-2, k + 2)
        return ix

    ix = locations(w, ow)
    iy = locations(h, oh)
    t = src[:, iy[:, None, :, None], ix[None, :, None, :]].astype("f4")
    mean = t.mean(axis=(-1, -2))
    amplitude = t.max((-2, -1)) - t.min((-2, -1))

    def basis(n):
        return np.arange(n, dtype="f4") - (n - 1) * 0.5

    x = basis(ix.shape[1])
    y = basis(iy.shape[1])[:, None]
    t -= mean[..., None, None]
    u = (t * x).mean((-1, -2)) / (x * x).mean()
    v = (t * y).mean((-1, -2)) / (y * y).mean()
    # Convert the plane intercepts back to the centre projection
    # before testing for repeated differences between phases.
    step = JITTER[(np.arange(8) + first) % 4]
    center = mean + step[:, 0, None, None] * u + step[:, 1, None, None] * v
    t -= u[..., None, None] * x + v[..., None, None] * y
    rms = np.sqrt((t * t).mean(axis=(0, 3, 4)))
    texture = np.sqrt(
        (
            (t[:, ..., :-1, 1:] - t[:, ..., :-1, :-1]) ** 2
            + (t[:, ..., 1:, :-1] - t[:, ..., :-1, :-1]) ** 2
        ).mean((0, 3, 4))
        * 0.5
    )
    slope = np.sqrt((u * u + v * v).mean(0))
    cycle = np.sqrt(((center[4:] - center[:4]) ** 2).mean(0))
    repeat = (center[:4] + center[4:]) * 0.5
    spread = repeat.max(0) - repeat.min(0)
    return np.stack([rms, texture, slope, cycle, spread, amplitude.mean(0)], -1)


def screens(fields):
    """Define comparison groups using input appearance alone.

    Quiet regions contain some fine variation. Phase regions differ more
    between phases than between cycles. Flat is a sensitivity control.
    The groups need not be disjoint.
    """
    rms, text, slope, cycle, spread, amplitude = fields.transpose(2, 0, 1)
    quiet = (
        (rms < 3.5)
        & (text > 0.65)
        & (text < 5.0)
        & (slope < 1.2)
        & (cycle < 1.5)
        & (spread < 2.0)
    )
    biased = (
        (spread > 4.0)
        & (cycle < 0.70 + spread * 0.08)
        & (rms < 6.0)
        & (text < 7.0)
        & (slope < 7.0)
    )
    neutral = (amplitude < 3.0) & (cycle < 1.0) & (spread < 1.0)
    return np.stack([quiet, biased, neutral])


def columns(n, full, tile=TILE):
    # A fractional grid can have a non-integer number of cycles in a
    # tile. Remove DC first, then construct an
    # orthonormal basis. At 2x the sine column vanishes.
    z = np.arange(tile, dtype="f8") * (2 * np.pi * n / full)
    b = np.stack((np.cos(z), np.sin(z)), 1)
    b -= b.mean(0)
    u, s, _ = np.linalg.svd(b, full_matrices=False)
    return np.column_stack([z * 0 + 1.0 / np.sqrt(tile), u[:, s > 1.0e-6]]).astype("f4")


def grid(tile, size, output=(1920, 1080)):
    """Mean square near the fundamental source grid (including diagonals), DC removed."""
    if tile.shape[-2:] != (TILE, TILE):
        raise ValueError("bad tile")
    p, q = (columns(x, y) for x, y in zip(size, output, strict=True))
    f = (q.T @ tile @ p).astype("f8")
    f[..., 0, 0] = 0
    return (f * f).sum(axis=(-2, -1)) / (TILE * TILE)


def inspection(crop):
    """Eight RGB crops at 1.5x, including frame 5 from the two reported views.

    Group the high-pass residual by x and y modulo three. Trim the right
    and bottom to whole periods after removing the one-pixel border.
    Unlike grid(), this local diagnostic retains the mean residual.
    """
    a = np.asarray(crop, dtype="f4")
    if (
        a.ndim != 4
        or a.shape[0] != 8
        or a.shape[3] != 3
        or min(a.shape[1:3]) < 5
        or not np.isfinite(a).all()
        or a.min() < 0
        or a.max() > 255
    ):
        raise ValueError("expected eight RGB crops in byte units")

    def high(v):
        return v[:, 1:-1, 1:-1] - 0.25 * (
            v[:, 1:-1, :-2] + v[:, 1:-1, 2:] + v[:, :-2, 1:-1] + v[:, 2:, 1:-1]
        )

    def rms(v):
        return float(np.sqrt(np.mean(v * v, dtype="f8")))

    red, green, blue = a.transpose(3, 0, 1, 2)
    y = 0.25 * red + 0.5 * green + 0.25 * blue
    detail = high(y)
    h, w = (n // 3 for n in detail.shape[1:])
    cells = detail[:, : 3 * h, : 3 * w].reshape(8, h, 3, w, 3).mean((1, 3))
    return [
        rms(detail),
        rms(cells),
        rms(high(red - blue)),
        rms(np.diff(y, axis=0)),
        rms(detail[4]),
        rms(cells[4]),
    ]


def observations(frames, mask, size):
    """Mean squares in row-major order over the union of the source masks."""
    if mask.ndim != 3 or mask.shape[0] != len(GROUPS) or mask.dtype != bool:
        raise ValueError("expected boolean source masks")
    select = mask.any(0)
    y = []
    u = []
    v = []
    h, w = mask.shape[1] * TILE, mask.shape[2] * TILE
    for frame in frames:
        if frame.ndim != 3 or frame.shape[2] < 3 or frame.shape[:2] != (h, w):
            raise ValueError("mask extent")

        def tiles(a, h=h, w=w):
            return a.reshape(h // TILE, TILE, w // TILE, TILE).transpose(0, 2, 1, 3)[
                select
            ]

        def high(a):
            d = a[1:-1, 1:-1] - 0.25 * (
                a[:-2, 1:-1] + a[2:, 1:-1] + a[1:-1, :-2] + a[1:-1, 2:]
            )
            return tiles(np.pad(d, 1))

        light = (
            np.float32(0.25) * frame[..., 0]
            + np.float32(0.5) * frame[..., 1]
            + np.float32(0.25) * frame[..., 2]
        )
        a = light.astype("f4")
        y.append(tiles(a))
        u.append(high(a))
        v.append(high(frame[..., 0].astype("f4") - frame[..., 2]))
    if len(y) != 8:
        raise ValueError("incomplete cycle")
    t = np.stack(y)
    p = np.stack(u)
    c = np.stack(v)

    def mse(x):
        return np.mean(x * x, axis=(0, 2, 3), dtype="f8")

    return np.stack(
        [
            mse(p),
            grid(p, size, (w, h)).mean(0),
            mse(np.diff(t, axis=0)),
            mse(c),
            mse(t[4:] - t[:4]),
        ],
        -1,
    )


def measure(frames, mask, size):
    """Pool by count before taking roots. An empty group contributes zero."""
    scores = observations(frames, mask, size)
    f = mask[:, mask.any(0)]
    return [[int(i.sum()), *np.sum(scores[i], axis=0).round(7).tolist()] for i in f]
