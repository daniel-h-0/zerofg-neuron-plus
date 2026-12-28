"""Local periodic errors, fine residuals and aligned contrast on registered game windows.

A two-pixel difference alone misses alternating rows and columns. Check
against the saved two-pixel scores and measure one-pixel differences too.
Use a reference mask for all routes. Keep signed correlations and sums of
squares until after pooling every scored frame of a recording.
"""

import argparse
import concurrent.futures
import hashlib
import json
import math
import os
import statistics
from pathlib import Path

import numpy as np
import tracking_models as models
from tracking_pairs import parent

TILE = 12
RANGE = 12
SUMS = (
    "error",
    "fine",
    "aligned",
    "wide",
    "wide_aligned",
    "quiet_error",
    "quiet_fine",
    "two",
    "three",
    "change",
)


def dot(a, b):
    return float(np.einsum("i,i->", a.ravel(), b.ravel(), dtype="f8"))


def energy(a):
    return dot(a, a)


def fine(y, step):
    """The same axial difference as recorded.fine, with adjustable distance."""
    m = np.pad(y, step, mode="edge")
    k = 2 * step
    interior = slice(step, -step)
    return y - 0.25 * (
        m[:-k, interior] + m[k:, interior] + m[interior, :-k] + m[interior, k:]
    )


def tiles(y):
    """Leave at least a two-pixel halo around the complete central tiles."""
    h, w = y.shape
    ny, nx = (h - 4) // TILE, (w - 4) // TILE
    t, l = (h - ny * TILE) // 2, (w - nx * TILE) // 2
    crop = y[t : t + ny * TILE, l : l + nx * TILE]
    return crop.reshape(ny, TILE, nx, TILE).transpose(0, 2, 1, 3)


def tile_ranges(reference):
    """Range in the tile *and* the halo, never selected by the route."""
    h, w = reference.shape
    ny, nx = tiles(reference).shape[:2]
    t, l = (h - ny * TILE) // 2, (w - nx * TILE) // 2
    crop = reference[t - 2 : t + ny * TILE + 2, l - 2 : l + nx * TILE + 2]
    blocks = np.lib.stride_tricks.sliding_window_view(crop, (TILE + 4, TILE + 4))[
        ::TILE, ::TILE
    ]
    return np.ptp(blocks, axis=(2, 3))


def quiet_tiles(reference):
    return tile_ranges(reference) <= RANGE


def phase_residual(patches, period):
    """Signed phase means after removing a plane, one matrix per tile.

    The first and last strips span whole periods, so a true periodic signal
    cancels out of the slope estimate. A constant or affine error should not
    produce a grid. Phase means of random errors can also be nonzero.
    """
    if period not in (2, 3) or patches.shape[1:] != (TILE, TILE):
        raise ValueError("expected 12 by 12 tiles and a period of two or three")
    p = period
    n = TILE // p
    phases = patches.reshape(len(patches), n, p, n, p).mean(axis=(1, 3), dtype="f8")
    # Six pixels cover both periods. For example, a row with period
    # three must not contribute a slope to the two-pixel estimate.
    half = TILE // 2
    dx = (patches[:, :, half:] - patches[:, :, :half]).mean(
        axis=(1, 2), dtype="f8"
    ) / half
    dy = (patches[:, half:, :] - patches[:, :half, :]).mean(
        axis=(1, 2), dtype="f8"
    ) / half
    indices = np.arange(p) - (p - 1) * 0.5
    residual = phases - phases.mean(axis=(1, 2), keepdims=True)
    residual -= dx[:, None, None] * indices + dy[:, None, None] * indices[:, None]
    return residual


def lattice(patches, period):
    """Energy of the detrended grid, expressed per input pixel."""
    residual = phase_residual(patches, period)
    # Preserve both multiplications in the original display ledger. Folding
    # them into one changes the last bit of a few period-two measurements.
    n = TILE // period
    return energy(residual) * n * n


def sample(truth, prediction, one, two, mask, pair, previous):
    error = prediction - truth
    f, w = fine(error, 1), fine(error, 2)
    patches = tiles(error)[mask]
    diff = 0.0
    if previous is not None:
        diff = energy(tiles(error)[pair] - tiles(previous)[pair])
    return error, (
        energy(error),
        energy(f),
        dot(f, one),
        energy(w),
        dot(w, two),
        energy(patches),
        energy(tiles(f)[mask]),
        lattice(patches, 2),
        lattice(patches, 3),
        diff,
    )


def load(path, shape, hashes):
    import cv2

    data = path.read_bytes()
    hashes.append(hashlib.sha256(data).hexdigest())
    bgr = cv2.imdecode(np.frombuffer(data, np.uint8), cv2.IMREAD_COLOR)
    if bgr is None or bgr.shape != (*shape, 3):
        raise ValueError(f"wrong picture at {path}")
    return 0.25 * (bgr[..., 0].astype("f4") + bgr[..., 2]) + 0.5 * bgr[..., 1]


def dimensions(size):
    return (720, dict(zip(models.SIZES, (1280, 1278), strict=True))[size])


def collect(frames, paths, case, digests):
    shape = dimensions(case["size"])
    truth = paths["truth"]
    unique = sorted(set(paths.values()) - {truth})
    hashes = {path: [] for path in [truth, *unique]}
    sums = {path: np.zeros(len(SUMS), dtype="f8") for path in unique}
    previous = {}
    last = None
    q = pairs = 0
    short = wide = 0.0
    for i in range(models.FIRST, case["rgss"]["corrected"]):

        def decode(path, i=i):
            return load(frames / path / f"{i}.webp", shape, hashes[path])

        ref = decode(truth)
        mask = quiet_tiles(ref)
        pair = mask if last is None else mask & last
        q += int(mask.sum())
        if last is not None:
            pairs += int(pair.sum())
        last = mask
        one, two = fine(ref, 1), fine(ref, 2)
        short += energy(one)
        wide += energy(two)
        for path in unique:
            previous[path], values = sample(
                ref, decode(path), one, two, mask, pair, previous.get(path)
            )
            sums[path] += values
    checks = {p: models.sequence(h) for p, h in hashes.items()}
    if checks != {p: digests[p] for p in checks}:
        raise ValueError("display sequence changed")
    return {
        "quiet": q,
        "pairs": pairs,
        "fine": short,
        "wide": wide,
        "routes": {r: sums[p].tolist() for r, p in paths.items() if r != "truth"},
    }


def reduce_stats(case, stats, role):
    count = case["rgss"]["corrected"] - models.FIRST
    pixels = math.prod(dimensions(case["size"])) * count
    q, paired = (stats[k] * TILE**2 for k in ("quiet", "pairs"))
    values = dict(zip(SUMS, stats["routes"][role], strict=True))
    signal = stats["fine"]
    if (
        not all(map(math.isfinite, values.values()))
        or min(signal, stats["wide"], q, paired) <= 0
    ):
        raise ValueError("missing reference energy or quiet samples")
    projection = values["aligned"] / signal
    other = values["fine"] - projection**2 * signal
    if (
        other < -1e-6
        or values["fine"] < values["quiet_fine"]
        or values["error"] < values["quiet_error"]
    ):
        raise ValueError("inconsistent error energies")
    return {
        "image": math.sqrt(values["error"] / pixels),
        "contrast": 1 + projection,
        "wide": 1 + values["wide_aligned"] / stats["wide"],
        "fine": math.sqrt(values["fine"] / pixels),
        "other": math.sqrt(max(0.0, other) / pixels),
        "residual": math.sqrt(values["quiet_error"] / q),
        "grain": math.sqrt(values["quiet_fine"] / q),
        "grid2": math.sqrt(values["two"] / q),
        "grid3": math.sqrt(values["three"] / q),
        "change": math.sqrt(values["change"] / paired),
    }


def check_row(case, paths, stats, trials):
    count = case["rgss"]["corrected"] - models.FIRST
    ny, nx = ((v - 4) // TILE for v in dimensions(case["size"]))
    total = ny * nx * count
    if not all(type(stats[k]) is int for k in ("quiet", "pairs")) or not (
        0 < stats["pairs"] <= min(total - ny * nx, stats["quiet"])
        and stats["quiet"] <= total
    ):
        raise ValueError("invalid quiet tile counts")
    if set(stats["routes"]) != set(paths) - {"truth"}:
        raise ValueError("incomplete route set")
    scores = {}
    known = {}
    for role, raw in stats["routes"].items():
        if known.setdefault(paths[role], raw) != raw:
            raise ValueError("different scores on reused pictures")
        mode, arm = role.split("-", 1)
        actual = reduce_stats(case, stats, role)
        if role in trials:
            image, _, _, wide = trials[role]["error"]
        else:
            image, wide = (case[mode]["scores"][arm][i] for i in (0, 5))
        if not math.isclose(actual["image"], image, abs_tol=1e-7) or not math.isclose(
            actual["wide"], wide, abs_tol=1e-7
        ):
            raise ValueError(f"does not reproduce registered scores for {role}")
        scores[role] = actual
    return scores


def audit(data, folder):
    models_data = parent(folder, "tracking-models-27.json", data["models"])
    cases, paths, _ = models.audit(models_data, folder)
    if set(cases) != set(data["rows"]):
        raise ValueError("incomplete recording set")
    return {
        k: check_row(case, paths[k], data["rows"][k], models_data["panels"][k])
        for k, case in cases.items()
    }


def averages(rows, size, role):
    measures = [s[role] for k, s in rows.items() if k.endswith("-" + size)]
    if len(measures) != 12:
        raise ValueError("expected twelve windows per scale")
    return {k: statistics.mean(m[k] for m in measures) for k in measures[0]}


def build(folder, frames, cache, jobs):
    import cv2

    cv2.setNumThreads(1)
    source = folder / "tracking-models-27.json"
    bank = json.loads(source.read_bytes())
    cases, paths, _ = models.audit(bank, folder)
    cache.mkdir(exist_ok=True, parents=True)

    def one(k):
        seq = {p: bank["frames"][p] for p in paths[k].values()}
        file = cache / (k + ".json")
        if file.exists():
            saved = json.loads(file.read_bytes())
            if seq != saved["sequences"] or paths[k] != saved["paths"]:
                raise ValueError("different picture set under this cache key")
            row = saved["stats"]
        else:
            row = collect(frames, paths[k], cases[k], seq)
        check_row(cases[k], paths[k], row, bank["panels"][k])
        if not file.exists():
            temp = file.with_suffix(".part")
            temp.write_text(
                json.dumps(
                    {"stats": row, "sequences": seq, "paths": paths[k]}, allow_nan=False
                )
            )
            temp.replace(file)
        print(k, row["quiet"], row["pairs"], flush=True)
        return k, row

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        rows = dict(pool.map(one, cases))
    return {"models": models.digest(source), "rows": rows}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument(
        "--frames", type=Path, help="compute from registered lossless pictures"
    )
    parser.add_argument(
        "--cache", type=Path, help="staging directory for completed recordings"
    )
    args = parser.parse_args()
    folder = args.path.parent
    if args.frames:
        if not args.cache:
            parser.error("--frames requires --cache")
        data = build(folder, args.frames, args.cache, int(os.getenv("THOR_JOBS", "1")))
        audit(data, folder)
        with args.path.open("x", encoding="utf-8") as out:
            print(json.dumps(data, separators=(",", ":"), allow_nan=False), file=out)
    rows = audit(json.loads(args.path.read_bytes()), folder)
    for size in models.SIZES:
        for role in sorted(next(iter(rows.values()))):
            metrics = averages(rows, size, role)
            print(size, role, *(f"{k}={v:.4f}" for k, v in metrics.items()))


if __name__ == "__main__":
    main()
