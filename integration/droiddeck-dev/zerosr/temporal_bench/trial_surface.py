"""Inspect texture and unwanted high frequencies on the fixed camera bank.

Inspect two complete cycles ending on the displayed draw. Keep only
interior 12 x 12 tiles. Every route sees the same masks from the clean
target, independent of candidate, projection, footprint and sampling.
"""

import argparse
from pathlib import Path

import numpy as np
from surface_tiles import TILE, grid

LENGTH = 8
GROUPS = ("quiet", "texture", "other")
FIELDS = (
    "fine2",  # estimated luma high pass power
    "ref2",  # true luma high pass power
    "dot",  # retained reference contrast times true power
    "unexplained2",  # energy beyond a local attenuation of the reference
    "missing2",  # lost reference power along the reference direction
    "grid2",  # energy projected onto the input lattice
    "ref_grid2",
    "excess2",  # positive difference of lattice amplitudes, squared
    "grid_err2",  # grid component of signed reconstruction error
    "color2",  # error of high pass red minus blue
    "change2",  # change of luma error at fixed screen coordinates
    "q99",  # 99th percentile of eight-draw excess RMS
    "persistent",  # number of tiles over 0.25 on at least six draws
)


def movie(file, output, frames, frame):
    w, h = output
    if (
        file.stat().st_size != w * h * frames * 4
        or frame >= frames
        or frame + 1 < LENGTH
    ):
        raise ValueError("wrong movie length or sample")
    return np.memmap(file, "u1", "r", shape=(frames, h, w, 4))[
        frame + 1 - LENGTH : frame + 1
    ]


def tiles(x):
    n, h, w = x.shape
    return (
        x.reshape(n, h // TILE, TILE, w // TILE, TILE)
        .transpose(0, 1, 3, 2, 4)[:, 1:-1, 1:-1]
        .reshape(n, -1, TILE, TILE)
    )


def high(x):
    v = x[:, 1:-1, 1:-1] - 0.25 * (
        x[:, :-2, 1:-1] + x[:, 2:, 1:-1] + x[:, 1:-1, :-2] + x[:, 1:-1, 2:]
    )
    return tiles(np.pad(v, ((0, 0), (1, 1), (1, 1))))


def bands(rgba):
    if (
        rgba.dtype != np.uint8
        or rgba.ndim != 4
        or rgba.shape[0] != LENGTH
        or rgba.shape[-1] != 4
    ):
        raise ValueError("expected eight RGBA8 draws")
    if any(k % TILE or k < 3 * TILE for k in rgba.shape[1:3]):
        raise ValueError("incomplete tile")
    # Same colour convention as surface_tiles, in code values out of 255.
    red = rgba[..., 0].astype("f4")
    blue = rgba[..., 2].astype("f4")
    y = (red + blue) * 0.25 + rgba[..., 1] * np.float32(0.5)
    return tiles(y), high(y), high(red - blue)


def avg(x):
    return x.mean((-1, -2), dtype="f8")


def mse(x):
    return avg(x * x)


def masks(y, luma, color):
    # A quiet patch must stay quiet over the whole two cycles. A textured
    # patch has at least four levels RMS of genuine fine detail on average.
    p = mse(luma)
    quiet = (
        (p.max(0) <= 1.5**2)
        & ((mse(y) - avg(y) ** 2).max(0) <= 6**2)
        & (mse(color).max(0) <= 3**2)
    )
    texture = p.mean(0) >= 4**2
    return quiet, texture, ~(quiet | texture)


class Target:
    def __init__(self, rgba):
        self.output = rgba.shape[2], rgba.shape[1]
        self.y, self.h, self.c = bands(rgba)
        self.ref = mse(self.h)
        self.mask = masks(self.y, self.h, self.c)
        self.size = None

    def project(self, size):
        if self.size != size:
            self.size = size
            self.base = grid(self.h, size, self.output)
        return self.base

    def score(self, rgba, size):
        if (rgba.shape[2], rgba.shape[1]) != self.output:
            raise ValueError("changed comparison dimensions")
        y, z, c = bands(rgba)
        # One scalar fit per tile and draw. Under-reconstruction retains
        # no spurious energy but is charged to the separate missing term.
        dot = avg(z * self.h)
        ratio = np.divide(dot, self.ref, out=np.zeros_like(dot), where=self.ref > 0)
        projection = np.clip(ratio, 0, 1)
        fitted = mse(z)
        extra = np.maximum(0.0, fitted - projection * (2 * dot - projection * self.ref))
        missing = (1.0 - projection) ** 2 * self.ref
        ref = self.project(size)
        shown = grid(z, size, self.output)
        excess = np.maximum(0.0, np.sqrt(shown) - np.sqrt(ref))
        terms = [
            fitted,
            self.ref,
            dot,
            extra,
            missing,
            shown,
            ref,
            excess**2,
            grid(z - self.h, size, self.output),
            mse(c - self.c),
            mse(np.diff(y - self.y, axis=0)),
        ]
        output = {}
        for key, mask in zip(GROUPS, self.mask, strict=True):
            count = int(mask.sum())
            values = []
            if count:
                values = [float(x[:, mask].mean()) for x in terms]
                amplitudes = excess[:, mask]
                values.append(
                    float(np.percentile(np.sqrt((amplitudes**2).mean(0)), 99))
                )
                values.append(int(((amplitudes > 0.25).sum(0) >= 6).sum()))
            output[key] = [count, *values]
        return output


def validate(data, output, routes):
    size = np.asarray(output) // TILE - 2
    n = int(size.prod())
    if set(data) != set(routes):
        raise ValueError("missing surface comparison")
    target = {}
    for route in routes:
        rows = data[route]
        if set(rows) != set(GROUPS) or sum(a[0] for a in rows.values()) != n:
            raise ValueError("wrong tile universe")
        for name, (count, *v) in rows.items():
            if (
                type(count) is not int
                or not 0 <= count <= n
                or len(v) != (len(FIELDS) if count else 0)
            ):
                raise ValueError("wrong tile count or metrics")
            original = [count]
            if count:
                if (
                    not np.isfinite(v).all()
                    or min(*v[:2], *v[3:]) < 0
                    or type(v[-1]) is not int
                    or v[-1] > count
                ):
                    raise ValueError("invalid surface metric")
                original.extend((v[1], v[6]))
                if (
                    v[2] ** 2 > v[0] * v[1] + 1.0e-7
                    or v[4] > v[1] + 1.0e-7
                    or v[7] > v[5] + 1.0e-7
                ):
                    raise ValueError("inconsistent projections")
            if target.setdefault(name, original) != original:
                raise ValueError("different clean target")
    return data


def summary(report, base):
    base.validate(report)
    print(
        "route mode input tiles fine ref unexplained missing grid truthGrid excess gridErr color change contrast% persistent tiles"
    )
    for family in GROUPS:
        print(family)
        for mode in base.EVENTS:
            for coverage in (False, True):
                rows = [r for r in report["rows"] if r["case"][2:] == [coverage, mode]]
                sample = "coverage" if coverage else "direct"
                if not all("surfaces" in r for r in rows):
                    raise ValueError("run with --surfaces to include this comparison")
                for tag in base.ROUTES:
                    items = [r["surfaces"][tag][family] for r in rows]
                    a = np.asarray([v for v in items if v[0]], "f8")
                    if not len(a):
                        continue
                    count = int(a[:, 0].sum())
                    avg = np.average(a[:, 1:-2], axis=0, weights=a[:, 0])
                    fine, ref, dot, *rest = avg
                    signal = 100 * dot / ref if ref > 0 else None
                    print(
                        tag,
                        mode,
                        sample,
                        count,
                        *np.sqrt([fine, ref, *rest]).round(5),
                        round(signal, 3) if signal is not None else "-",
                        int(a[:, -1].sum()),
                    )


if __name__ == "__main__":
    import trial_bank

    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("ledger", type=Path)
    summary(trial_bank.load(p.parse_args().ledger), trial_bank)
