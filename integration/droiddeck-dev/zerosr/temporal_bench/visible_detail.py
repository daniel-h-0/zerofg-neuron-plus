"""Measure visible fine contrast and persistent grids on registered game frames.

For each reference contrast band, retain enough sums for pooled fine contrast,
the component aligned to the target and the remainder. Also look for the same
quiet tile exceeding the grid threshold on four consecutive display frames.
"""

import argparse
import json
import math
import os
from collections import deque
from concurrent.futures import ProcessPoolExecutor
from functools import partial
from pathlib import Path

import numpy as np
import tracking_detail as td
import tracking_models as models
from tracking_pairs import parent

BANDS = ("quiet", "middle", "detail")
ROLES = (
    "raw-full",
    "raw-matched_gpu",
    "raw-single_gpu",
    "raw-single_npu_reference",
    "raw-npu_reference",
    "rgss-full",
    "rgss-auto_full",
    "rgss-matched_gpu",
    "rgss-r7_gpu",
    "rgss-r7_npu_reference",
    "rgss-npu_reference",
)
HISTORY = 4
EXCESS = 0.25
THRESHOLD = 0.5


def bands(reference):
    return np.searchsorted([td.RANGE, 32], td.tile_ranges(reference))


def high(img):
    return td.tiles(td.fine(img, 1)).reshape(-1, td.TILE**2)


def energy(a, b):
    return np.einsum("ij,ij->i", a, b, dtype="f8") / a.shape[1]


def frame_stats(mask, ref, out):
    """Sums over tiles. Separate contrast, aligned or otherwise, from error."""
    r, y, ry = energy(ref, ref), energy(out, out), energy(ref, out)
    excess = np.sqrt(y) > np.sqrt(r) + THRESHOLD
    return np.stack(
        [
            np.bincount(mask.ravel(), weights=t, minlength=len(BANDS))
            for t in (np.ones(len(r)), r, y, ry, excess)
        ],
        axis=1,
    )


def metrics(values):
    n, r, y, ry, excess = values
    if not (
        n > 0
        and r > 0
        and y >= 0
        and abs(ry) <= math.sqrt(r * y) + 1e-7
        and 0 <= excess <= n
    ):
        raise ValueError("invalid tile energies or counts")

    def rms(s):
        return math.sqrt(max(s, 0.0) / n)

    return {
        "ref": rms(r),
        "out": rms(y),
        "aligned": 100 * ry / r,
        "other": rms(y - ry * ry / r),
        "error": rms(r + y - 2 * ry),
        "excess": 100 * excess / n,
    }


def phases(image, mask, period):
    return td.phase_residual(td.tiles(image)[mask], period).reshape(-1, period**2)


class History:
    """Four quiet frames at the same screen address. No tracking or phase warping."""

    def __init__(self):
        self.last = deque(maxlen=HISTORY)
        self.windows = self.errors = self.excess = 0
        self.total = 0.0
        self.peak = None

    def add(self, frame, mask, ref, out):
        diff = out - ref
        error = energy(diff, diff)
        self.total += error.sum()
        extra = np.sqrt(energy(out, out)) - np.sqrt(energy(ref, ref))
        x = np.full((*mask.shape, 2), -np.inf)
        x[mask, 0] = error
        x[mask, 1] = extra
        self.last.append(x)
        if len(self.last) < HISTORY:
            return
        low = np.minimum.reduce(self.last)
        active = np.isfinite(low[:, :, 0])
        self.windows += int(active.sum())
        self.errors += int((low[:, :, 0] > THRESHOLD**2).sum())
        self.excess += int((low[:, :, 1] > EXCESS).sum())
        if active.any():
            y, x = np.unravel_index(low[:, :, 1].argmax(), mask.shape)
            value = float(low[y, x, 1])
            if self.peak is None or self.peak[0] < value:
                self.peak = [value, frame, int(y), int(x)]

    def result(self):
        return {
            "windows": self.windows,
            "grid": float(self.total),
            "errors": self.errors,
            "excess": self.excess,
            "peak": self.peak,
        }


def measure(case, read, truth, paths):
    """Read the reference and all outputs in lockstep, as luma arrays."""
    period = 2 if case["size"] == models.SIZES[0] else 3
    sums = {p: np.zeros((len(BANDS), 5)) for p in paths}
    history = {p: History() for p in paths}
    for i in range(models.FIRST, case["rgss"]["corrected"]):
        ref = read(truth, i)
        mask = bands(ref)
        quiet = mask == 0
        a, g = high(ref), phases(ref, quiet, period)
        for p in paths:
            out = read(p, i)
            sums[p] += frame_stats(mask, a, high(out))
            history[p].add(i, quiet, g, phases(out, quiet, period))
    return {p: {"bands": sums[p].tolist(), **history[p].result()} for p in paths}


def collect(frames, job):
    import cv2

    cv2.setNumThreads(1)
    key, case, sources, hashes = job
    shape = td.dimensions(case["size"])
    paths = {sources[r] for r in ROLES}
    truth = sources["truth"]
    digests = {p: [] for p in paths | {truth}}

    def read(p, i):
        return td.load(frames / p / f"{i}.webp", shape, digests[p])

    result = measure(case, read, truth, paths)
    for p, items in digests.items():
        if models.sequence(items) != hashes[p]:
            raise ValueError(f"changed sequence {p}")
    print(key, flush=True)
    return key, {r: result[sources[r]] for r in ROLES}


def build(folder, frames):
    source = folder / "tracking-detail-27.json"
    bank = parent(
        folder, "tracking-models-27.json", json.loads(source.read_bytes())["models"]
    )
    cases, paths, _ = models.audit(bank, folder)
    jobs = [
        (k, c, paths[k], {p: bank["frames"][p] for p in paths[k].values()})
        for k, c in cases.items()
    ]
    with ProcessPoolExecutor(max_workers=int(os.getenv("THOR_JOBS", "1"))) as pool:
        rows = dict(pool.map(partial(collect, frames), jobs))
    return {"detail": models.digest(source), "rows": rows}


def validate(case, stats, base, item, registered):
    """Check the counts, reference energy, grid, grain and four-frame peak."""
    stop = case["rgss"]["corrected"]
    ny, nx = ((d - 4) // td.TILE for d in td.dimensions(case["size"]))
    key = "grid2" if case["size"] == models.SIZES[0] else "grid3"
    count = ny * nx * (stop - models.FIRST)
    a = np.asarray(item["bands"])
    if (
        a.shape != (len(BANDS), 5)
        or a.dtype.kind not in "fiu"
        or not np.isfinite(a).all()
        or not np.array_equal(a[:, :2], np.asarray(base["bands"])[:, :2])
        or not np.equal(a[:, [0, 4]] % 1, 0).all()
        or a[:, 0].sum() != count
        or a[0, 0] != stats["quiet"]
    ):
        raise ValueError("invalid band counts or reference")
    quiet, _, _ = map(metrics, a)
    if not math.isclose(
        quiet["error"], registered["grain"], abs_tol=1e-9
    ) or not math.isclose(item["grid"] / a[0, 0], registered[key] ** 2, abs_tol=1e-10):
        raise ValueError("grain or grid disagrees with registered frames")
    n = item["windows"]
    if (
        type(n) is not int
        or not 0
        < n
        <= min(
            ny * nx * (stop - models.FIRST - HISTORY + 1),
            stats["pairs"],
        )
        or n != base["windows"]
        or any(
            type(item[f]) is not int or not 0 <= item[f] <= n
            for f in ("errors", "excess")
        )
    ):
        raise ValueError("invalid four-frame counts")
    peak, f, y, x = item["peak"]
    if (
        not math.isfinite(peak)
        or ((peak > EXCESS) != (item["excess"] > 0))
        or not all(type(i) is int for i in (f, y, x))
        or not (models.FIRST + HISTORY - 1 <= f < stop and 0 <= y < ny and 0 <= x < nx)
    ):
        raise ValueError("invalid peak grid location")


def audit(data, folder):
    detail = parent(folder, "tracking-detail-27.json", data["detail"])
    scores = td.audit(detail, folder)
    bank = parent(folder, "tracking-models-27.json", detail["models"])
    cases, paths, _ = models.audit(bank, folder)
    rows = data["rows"]
    if set(rows) != set(cases):
        raise ValueError("incomplete observations")
    for k, case in cases.items():
        row = rows[k]
        if set(row) != set(ROLES):
            raise ValueError(f"incomplete routes {k}")
        base = row[ROLES[0]]
        seen = {}
        for role, item in row.items():
            if seen.setdefault(paths[k][role], item) != item:
                raise ValueError("different measurements on identical frames")
            validate(case, detail["rows"][k], base, item, scores[k][role])
    return rows


def report(rows, size):
    clips = [k for k in rows if k.endswith("-" + size)]
    for role in ROLES:
        items = [rows[k][role] for k in clips]
        for label, values in zip(
            BANDS, np.sum([t["bands"] for t in items], axis=0), strict=True
        ):
            print(
                size, role, label, *(f"{k}={v:.4f}" for k, v in metrics(values).items())
            )
        key = max(clips, key=lambda k: rows[k][role]["peak"][0])
        print(
            size,
            role,
            "grid",
            *(
                f"{k}={sum(t[k] for t in items)}"
                for k in ("windows", "errors", "excess")
            ),
            key,
            *rows[key][role]["peak"],
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument(
        "--frames", type=Path, help="recompute from the lossless display archive"
    )
    args = parser.parse_args()
    root = args.path.parent
    if args.frames:
        if args.path.exists():
            parser.error("choose an unused output path")
        data = build(root, args.frames)
        audit(data, root)
        with args.path.open("x") as dest:
            print(json.dumps(data, separators=(",", ":"), allow_nan=False), file=dest)
    rows = audit(json.loads(args.path.read_bytes()), root)
    for size in models.SIZES:
        report(rows, size)


if __name__ == "__main__":
    main()
