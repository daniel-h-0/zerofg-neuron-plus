"""Pair individual patches of the original eight-draw camera replays.

Inputs are the native bursts (<clip>/in.rgba) and the lossless gallery
frames (<clip>/<size>/<profile>/15.webp through 22.webp). The output
contains only measurements. Validate each set of tile energies against
the independently archived R3 totals before comparing locations.
"""

import argparse
import hashlib
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import camera_pairs as camera
import camera_samples as samples
import numpy as np
import surface_pairs
import surface_tiles as tiles

PROBES = (("quiet", "high"), ("phase", "grid"), ("phase", "change"), ("flat", "high"))


def digest(value):
    return hashlib.sha256(np.ascontiguousarray(value)).hexdigest()


def masks(frames, first, output=(1920, 1080)):
    """Apply the same tests with a second, larger input footprint."""
    luma = samples.luma(frames)
    groups = tiles.screens(tiles.projection(luma, first, output))
    inner = tiles.projection(luma, first, output, surround=True)
    wider = np.zeros_like(groups)
    wider[:, 1:-1, 1:-1] = tiles.screens(inner)
    return groups, groups & wider


def images(folder, profile):
    from PIL import Image

    if profile.startswith("after-"):
        profile = profile.removeprefix("after-").replace("-", "-r3-")
    for frame in range(15, 23):
        with Image.open(folder / profile / f"{frame}.webp") as image:
            yield np.asarray(image.convert("RGB"))


def check_scores(scores, groups, totals):
    if scores.shape != (groups.shape[1], len(tiles.FIELDS)):
        raise ValueError("different tile coverage")
    if not np.isfinite(scores).all() or (scores < 0).any():
        raise ValueError("invalid energy")
    observed = np.stack([scores[group].sum(0) for group in groups])
    if not np.allclose(observed, totals, rtol=1e-10, atol=1e-6):
        raise ValueError("tile energies disagree with the complete replay")


def selection(row, info, bursts):
    name = row["clip"]
    size = row["size"]
    w, h = map(int, size.split("x"))
    data = np.memmap(bursts / name / "in.rgba", dtype="u1", mode="r")
    if digest(data) != info["archive"]:
        raise ValueError("unexpected native recording")
    start = info["at"] + 15
    left, top = (1280 - w) // 2, (720 - h) // 2
    source = data.reshape(-1, 720, 1280, 4)[
        start : start + 8, top : top + h, left : left + w
    ]
    groups, inside = masks(source, (info["initial"] + start) % 4)
    if (
        digest(source) != row["surface_source"]
        or digest(groups) != row["surface_mask"]
        or groups.sum((1, 2)).tolist() != row["counts"]
    ):
        raise ValueError("different native tiles")
    return groups, inside


def replay(row, info, bursts, root):
    name, size = row["clip"], row["size"]
    w, h = map(int, size.split("x"))
    groups, inside = selection(row, info, bursts)
    select = groups.any(0)
    full = groups[:, select]
    scores = {}
    for profile, totals in row["totals"].items():
        result = tiles.observations(images(root / name / size, profile), groups, (w, h))
        check_scores(result, full, totals)
        scores[profile] = result
    return (
        name,
        full,
        inside[:, select],
        np.argwhere(select)[:, ::-1] * tiles.TILE,
        scores,
    )


def compare(candidate, control, clips, xy):
    """Compare RMS within each tile, preserving exact ties and both tails."""
    if not len(clips) or not (candidate.shape == control.shape == clips.shape):
        raise ValueError("expected paired locations")
    delta = np.sqrt(candidate) - np.sqrt(control)
    worst = int(delta.argmax())
    # RMS pools all squared observations first. Differences are calculated
    # on individual tiles. A negative difference means less variation.
    return {
        "lower": int((delta < 0).sum()),
        "equal": int((delta == 0).sum()),
        "higher": int((delta > 0).sum()),
        "over_0.1": int((delta > 0.1).sum()),
        "over_0.25": int((delta > 0.25).sum()),
        "p05_median_p95": np.percentile(delta, [5, 50, 95]).round(6).tolist(),
        "rms": np.sqrt([control.mean(), candidate.mean()]).round(6).tolist(),
        "largest_delta": {
            "clip": str(clips[worst]),
            "xy": xy[worst].tolist(),
            "rms": np.sqrt([control[worst], candidate[worst]]).round(6).tolist(),
        },
    }


def summarize(rows, routes=surface_pairs.ROUTES):
    xy = np.concatenate([r[3] for r in rows])
    clips = np.concatenate([np.repeat(r[0], len(r[3])) for r in rows])
    scores = {k: np.concatenate([r[4][k] for r in rows]) for k in rows[0][4]}
    result = {}
    for column, subset in enumerate(("all", "surround"), start=1):
        masks = np.concatenate([r[column] for r in rows], axis=1)
        for group, field in PROBES:
            selected = masks[tiles.GROUPS.index(group)]
            index = tiles.FIELDS.index(field)
            pairs = {}
            for run in routes:
                mode = run.split("-")[0]
                ours = scores["after-" + run][selected, index]
                for ref in (mode + "-full", run):
                    pairs[run + "/" + ref] = compare(
                        ours,
                        scores[ref][selected, index],
                        clips[selected],
                        xy[selected],
                    )
            result[f"{subset}-{group}-{field}"] = {
                "count": int(selected.sum()),
                "clips": len(np.unique(clips[selected])),
                "pairs": pairs,
            }
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bursts", type=Path)
    parser.add_argument("frames", type=Path)
    parser.add_argument("--jobs", type=int, default=1)
    args = parser.parse_args()
    path = camera.EVIDENCE / "placement-26.json"
    reference, _, _ = surface_pairs.load(path)
    inputs = json.loads((path.parent / "camera-26.json").read_bytes())["inputs"]

    def one(row):
        return replay(row, inputs[row["clip"]], args.bursts, args.frames)

    output = {}
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for size in camera.SIZES:
            cases = [r for r in reference["camera"] if r["size"] == size]
            output[size] = summarize(list(pool.map(one, cases)))
    report = {
        "placement": hashlib.sha256(path.read_bytes()).hexdigest(),
        "sizes": output,
    }
    print(json.dumps(report, allow_nan=False, sort_keys=True, separators=(",", ":")))


if __name__ == "__main__":
    main()
