"""Score fixed Ace Combat overlay and world regions on a registered replay.

The regions were chosen after looking at the R5 residual. They are a
regression test for this approach, not an estimate of all games or UIs.
"""

import hashlib
from pathlib import Path

import numpy as np
from recorded import luma

REGIONS = {
    "clock": (60, 30, 205, 83),
    "radio": (1059, 54, 1218, 251),
    "subtitles": (481, 52, 824, 86),
    "altitude": (801, 321, 895, 382),
    "radar": (57, 475, 276, 693),
    "weapons": (1056, 459, 1225, 701),
    "speed": (305, 310, 539, 411),
    "reticle": (607, 328, 667, 388),
}
NAMES = (*REGIONS, "overlay", "other", "all")
FIRST = 14
CLIP = "aceapproach"
FIELDS = ("image", "change", "high", "maximum")
DIMS = (720, 1280)


def masks():
    chosen = np.zeros(DIMS, dtype="u1")
    for i, (x, y, r, t) in enumerate(REGIONS.values(), 1):
        dst = chosen[y:t, x:r]
        if dst.any() or dst.size == 0 or dst.shape != (t - y, r - x):
            raise ValueError("overlapping or out-of-view region")
        dst[:] = i
    return chosen


def score(target, display, start=FIRST):
    """Image, error on successive differences, high-pass error and worst frame RMS."""
    if (
        display.shape != target.shape
        or display.shape[1:] != (*DIMS, 4)
        or not 1 <= start < len(target)
    ):
        raise ValueError("different replay extent or missing predecessor")
    chosen = masks()
    rects = [(slice(b, t), slice(a, r)) for a, b, r, t in REGIONS.values()]
    pixels = np.array([chosen[idx].size for idx in rects])
    numbers = np.r_[pixels, pixels.sum(), chosen.size - pixels.sum(), chosen.size]

    def add(error):
        areas = [(error[idx] ** 2).sum(dtype="f8") for idx in rects]
        total = (error**2).sum(dtype="f8")
        return np.r_[areas, sum(areas), max(0.0, total - sum(areas)), total] / numbers

    prior = luma(display[start - 1]) - luma(target[start - 1])
    rows = []
    for frame, ref in zip(display[start:], target[start:], strict=True):
        error = luma(frame) - luma(ref)
        padded = np.pad(error, 1, mode="edge")
        high = error - 0.25 * (
            padded[1:-1, 2:] + padded[1:-1, :-2] + padded[2:, 1:-1] + padded[:-2, 1:-1]
        )
        rows.append(np.stack([add(error), add(error - prior), add(high)], axis=1))
        prior = error
    values = np.stack(rows)
    return np.sqrt(np.c_[values.mean(0), values[:, :, 0].max(0)])


def compare(root, shown, frames):
    target = np.memmap(Path(root) / "truth.rgba", "u1", "r", shape=(frames, *DIMS, 4))
    output = np.memmap(shown, "u1", "r", shape=target.shape)
    values = score(target, output)
    return {
        "truth": hashlib.sha256(target).hexdigest(),
        "output": hashlib.sha256(output[FIRST - 1 :]).hexdigest(),
        "scores": values.round(8).tolist(),
    }


def check_regions(entry):
    """The complete frame must be recoverable from the marked and other areas."""
    count = np.bincount(masks().ravel())
    metrics = np.array(entry["scores"], dtype=float)
    if (
        metrics.shape != (len(NAMES), len(FIELDS))
        or not np.isfinite(metrics).all()
        or (metrics < 0).any()
        or np.any(metrics[:, 0] > metrics[:, 3] + 1e-8)
    ):
        raise ValueError("invalid HUD measurements")
    for groups, weights, goal in [
        (metrics[:-3], count[1:], -3),
        (metrics[-3:-1], [count[1:].sum(), count[0]], -1),
    ]:
        pooled = np.sqrt(np.average(np.square(groups[:, :3]), axis=0, weights=weights))
        if not np.allclose(pooled, metrics[goal, :3], atol=2e-8, rtol=0):
            raise ValueError("HUD areas do not reproduce the pooled measurements")


def check_case(item, reference, clip, exe, packet, overall):
    if (
        item["input"] != reference["input"]
        or item["labels"] != reference["labels"]
        or item["truth"] != clip["truth"]
        or item["knots"] != packet
        or item["exe"] != exe
        or item["output"] != overall[-1]
    ):
        raise ValueError("different HUD replay")
    check_regions(item)
    if not np.allclose(item["scores"][-1][:2], overall[:2], atol=2e-8, rtol=0):
        raise ValueError("different overall result")


def load(path):
    import json

    import highlight_pairs

    path = Path(path)
    data = json.loads(path.read_bytes())
    trial = path.with_name("highlights-27.json")
    latest = highlight_pairs.load(trial)
    parent, _, _ = highlight_pairs.surface_pairs.load(
        path.with_name("placement-26.json"), path.parent
    )
    raw = json.loads(path.with_name("recordings-26.json").read_bytes())
    if (
        data["highlights"] != hashlib.sha256(trial.read_bytes()).hexdigest()
        or data["first"] != FIRST
        or data["clip"] != CLIP
        or tuple(data["fields"]) != FIELDS
        or list(data["regions"]) != list(REGIONS)
        or data["regions"] != {k: list(v) for k, v in REGIONS.items()}
    ):
        raise ValueError("unexpected overlay regions or parent")
    cases = data["cases"]
    if set(cases) != {"640x360", "853x480", "1278x718"}:
        raise ValueError("missing overlay scale")
    old = {
        r["size"]: r
        for r in raw["cases"]
        if r["clip"] == CLIP and r["group"] == "sweep"
    }
    matches = {
        r["size"]: (i, r) for i, r in enumerate(parent["recorded"]) if r["clip"] == CLIP
    }
    for size, modes in cases.items():
        i, ref = matches[size]
        if set(modes) != {"raw", "rgss"}:
            raise ValueError("missing overlay mode")
        for mode, trials in modes.items():
            expected = {"full", "r3-gpu", "r3-npu"}
            if mode == "rgss":
                expected.update(("r5-gpu", "r5-npu"))
            if trials.keys() != expected:
                raise ValueError("unexpected overlay routes")
            original = old[size][mode]
            info = raw["clips"][CLIP]
            exe = raw["files"]["lab13" if mode == "raw" else "lab13_known"]
            check_case(
                trials["full"], original, info, exe, None, original["scores"]["full"]
            )
            for j, arm in enumerate(("gpu", "npu")):
                prior = ref[mode]["scores"][arm]
                packet = ref[mode]["knots"] if j else None
                check_case(
                    trials["r3-" + arm],
                    ref[mode],
                    info,
                    parent["files"]["chain"],
                    packet,
                    prior,
                )
                if mode == "rgss":
                    changed = latest["replays"]["recorded"]["changes"].get(
                        str(2 * i + j), prior
                    )
                    check_case(
                        trials["r5-" + arm],
                        ref[mode],
                        info,
                        latest["files"]["chain"],
                        packet,
                        changed,
                    )
    return cases


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument("--region", choices=NAMES, default="overlay")
    args = parser.parse_args()
    print(args.region, *FIELDS)
    for size, modes in load(args.path).items():
        for mode, trials in modes.items():
            for arm, entry in trials.items():
                print(
                    size,
                    mode,
                    arm,
                    *np.round(entry["scores"][NAMES.index(args.region)], 4),
                )
