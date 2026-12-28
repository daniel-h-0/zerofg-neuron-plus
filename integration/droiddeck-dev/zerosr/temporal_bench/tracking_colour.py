"""Check colour noise against a reference on the registered game replays.

Measure the two colour components equally. Use the same quiet-patch mask
on every route and require all three channels of the target to be quiet.
Accumulate squared error and signed correlation before taking roots.
"""

import argparse
import concurrent.futures
import hashlib
import json
import math
import os
from pathlib import Path

import numpy as np
import tracking_detail as detail
import tracking_models as models
from tracking_pairs import parent

ROLES = (
    "raw-full",
    "raw-npu13",
    "raw-single_gpu",
    "raw-single_npu_reference",
    "raw-matched_gpu",
    "raw-matched_npu",
    "rgss-auto_full",
    "rgss-full",
    "rgss-npu13",
    "rgss-r7_gpu",
    "rgss-r7_npu_reference",
    "rgss-matched_gpu",
    "rgss-matched_npu",
)
SUMS = ("error", "fine", "signed", "quiet", "grain", "grid", "change")


def components(rgb):
    """Co and Cg in the same units as structure.frame. Input is channel first."""
    r, g, b = np.asarray(rgb, dtype="f4")
    return 0.5 * (r - b), 0.25 * (2 * g - r - b)


def mask(rgb):
    return np.logical_and.reduce([detail.quiet_tiles(c) for c in rgb])


def sample(error, target, quiet, common, prev, period):
    high = detail.fine(error, 1)
    crop = detail.tiles(error)[quiet]
    diff = 0 if prev is None else detail.energy(detail.tiles(error - prev)[common])
    return (
        detail.energy(error),
        detail.energy(high),
        detail.dot(high, target),
        detail.energy(crop),
        detail.energy(detail.tiles(high)[quiet]),
        detail.lattice(crop, period),
        diff,
    )


def choose(paths):
    return {k: paths[k] for k in ("truth", *ROLES)}


def measure(case, read, truth, paths):
    """Read the reference and all outputs in lockstep, as channel-first RGB."""
    period = 2 if case["size"] == models.SIZES[0] else 3
    sums = {k: np.zeros(len(SUMS), "f8") for k in paths}
    previous = {}
    last = None
    tiles = pairs = 0
    signal = 0.0
    for i in range(models.FIRST, case["rgss"]["corrected"]):
        rgb = read(truth, i)
        quiet = mask(rgb)
        tiles += int(quiet.sum())
        common = None if last is None else quiet & last
        if common is not None:
            pairs += int(common.sum())
        last = quiet
        ref = components(rgb)
        high = [detail.fine(c, 1) for c in ref]
        signal += sum(detail.energy(a) for a in high)
        for path, acc in sums.items():
            pred = components(read(path, i))
            for j in range(2):
                delta = pred[j] - ref[j]
                acc += sample(
                    delta, high[j], quiet, common, previous.get((path, j)), period
                )
                previous[path, j] = delta
    return {
        "signal": signal,
        "tiles": tiles,
        "pairs": pairs,
        "routes": {k: v.tolist() for k, v in sums.items()},
    }


def collect(frames, paths, case, sequences):
    import cv2

    h, w = detail.dimensions(case["size"])
    truth = paths["truth"]
    hashes = {k: [] for k in paths.values()}

    def read(path, step):
        data = (frames / path / f"{step}.webp").read_bytes()
        hashes[path].append(hashlib.sha256(data).hexdigest())
        bgr = cv2.imdecode(np.frombuffer(data, "u1"), cv2.IMREAD_COLOR)
        if bgr is None or bgr.shape != (h, w, 3):
            raise ValueError("invalid game picture")
        return bgr.transpose(2, 0, 1)[::-1].astype("f4", order="C")

    stats = measure(case, read, truth, hashes.keys() - {truth})
    if {p: models.sequence(v) for p, v in hashes.items()} != sequences:
        raise ValueError("unregistered game picture")
    raw = stats["routes"]
    return {**stats, "routes": {role: raw[paths[role]] for role in ROLES}}


def reduce_colour(row, values, pixels):
    x = dict(zip(SUMS, values, strict=True))
    if not all(
        type(v) in (int, float) and math.isfinite(v) and (v >= 0 or k == "signed")
        for k, v in x.items()
    ):
        raise ValueError("invalid colour energy")
    signal = row["signal"]
    other = x["fine"] - x["signed"] ** 2 / signal
    if (
        other < -1e-6
        or x["quiet"] > x["error"]
        or x["grain"] > x["fine"]
        or x["change"] > 4 * x["quiet"]
    ):
        raise ValueError("inconsistent colour energies")
    q = 2 * row["tiles"] * detail.TILE**2
    pair = 2 * row["pairs"] * detail.TILE**2
    return {
        "image": math.sqrt(x["error"] / (2 * pixels)),
        "contrast": 1 + x["signed"] / signal,
        "fine": math.sqrt(x["fine"] / (2 * pixels)),
        "other": math.sqrt(max(other, 0.0) / (2 * pixels)),
        "quiet": math.sqrt(x["quiet"] / q),
        "grain": math.sqrt(x["grain"] / q),
        "grid": math.sqrt(x["grid"] / q),
        "change": math.sqrt(x["change"] / pair),
    }


def check(case, paths, base, row):
    tiles, pairs = row["tiles"], row["pairs"]
    if any(type(n) is not int for n in (tiles, pairs)) or not (
        0 < pairs <= min(base["pairs"], tiles) and tiles <= base["quiet"]
    ):
        raise ValueError("colour tiles must be a subset of quiet luma tiles")
    if (
        type(row["signal"]) not in (int, float)
        or not math.isfinite(row["signal"])
        or row["signal"] <= 0
        or set(row["routes"]) != set(ROLES)
    ):
        raise ValueError("missing detail or colour route")
    n = case["rgss"]["corrected"] - models.FIRST
    pixels = n * math.prod(detail.dimensions(case["size"]))
    known = {}
    result = {}
    for role, r in row["routes"].items():
        if known.setdefault(paths[role], r) != r:
            raise ValueError("same pictures with different colour sums")
        result[role] = reduce_colour(row, r, pixels)
    return result


def inputs(folder, digest):
    base = parent(folder, "tracking-detail-27.json", digest)
    detail.audit(base, folder)
    data = parent(folder, "tracking-models-27.json", base["models"])
    cases, paths, _ = models.audit(data, folder)
    return base, cases, {k: choose(v) for k, v in paths.items()}, data["frames"]


def audit(data, folder):
    base, cases, paths, _ = inputs(folder, data["detail"])
    if set(data["rows"]) != set(cases):
        raise ValueError("incomplete colour comparisons")
    return {
        key: check(case, paths[key], base["rows"][key], data["rows"][key])
        for key, case in cases.items()
    }


def build(folder, frames, cache, jobs):
    import cv2

    cv2.setNumThreads(1)
    digest = models.digest(folder / "tracking-detail-27.json")
    base, cases, paths, hashes = inputs(folder, digest)
    cache.mkdir(exist_ok=True, parents=True)

    def one(k):
        seq = {p: hashes[p] for p in paths[k].values()}
        file = cache / (k + ".json")
        if file.exists():
            v = json.loads(file.read_bytes())
            if v["paths"] != paths[k] or v["sequences"] != seq:
                raise ValueError("different inputs under this cache key")
            row = v["row"]
        else:
            row = collect(frames, paths[k], cases[k], seq)
        check(cases[k], paths[k], base["rows"][k], row)
        if not file.exists():
            tmp = file.with_suffix(".part")
            tmp.write_text(
                json.dumps(
                    {"row": row, "paths": paths[k], "sequences": seq}, allow_nan=False
                )
            )
            tmp.replace(file)
        print(k, row["tiles"], row["pairs"], flush=True)
        return k, row

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        return {"detail": digest, "rows": dict(pool.map(one, cases))}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("path", type=Path)
    ap.add_argument("--frames", type=Path)
    ap.add_argument("--cache", type=Path)
    args = ap.parse_args()
    folder = args.path.parent
    if args.frames:
        if args.cache is None:
            ap.error("--frames requires --cache")
        data = build(folder, args.frames, args.cache, int(os.getenv("THOR_JOBS", "1")))
        audit(data, folder)
        with args.path.open("x", encoding="utf-8") as out:
            print(json.dumps(data, allow_nan=False, separators=(",", ":")), file=out)
    rows = audit(json.loads(args.path.read_bytes()), folder)
    for size in models.SIZES:
        for role in ROLES:
            metrics = detail.averages(rows, size, role)
            print(size, role, *(f"{k}={v:.5f}" for k, v in metrics.items()))


if __name__ == "__main__":
    main()
