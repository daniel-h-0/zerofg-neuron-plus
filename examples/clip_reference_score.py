"""Score ×2 and ×4 on an audited recording with the original cadence intact.

Run python examples/clip_reference_score.py source receipt.npz
footage output.csv 69 --height 720. The fixed survey is identical for all
modes. Use --seconds 10 for centers at 5, 15, 25 seconds and so on.
Extra rows for repeated material never replace the original rows.
"""
import argparse
import csv
import hashlib
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

if __package__:
    from . import clip_midpoints as mid, clip_quality, clip_reference as reference
    from .clip_quality import digest, require
else:
    import clip_midpoints as mid
    import clip_quality
    import clip_reference as reference
    from clip_quality import digest, require


def diagnose(costs, first, second):
    # Keep numerical similarity separate from an apparent pause in motion.
    a, b = costs["abs_hold"], costs["abs_next"]
    near = "first" if 10*a < b else "second" if 10*b < a else ""
    if "uncertain" in (first["speed"], second["speed"]):
        pause = "unknown"
    elif first["median"] < .25 and second["median"] > .5:
        pause = "first"
    elif second["median"] < .25 and first["median"] > .5:
        pause = "second"
    else:
        pause = ""
    return dict(near=near, pause=pause, first_median=first["median"], second_median=second["median"])


def schedules(interval):
    # Same 48 source intervals in each case. Stride two and factor two
    # share their input endpoints and target times with the ×4 centers.
    require(interval in (0, 1, 2, 3, 4), "unsupported cadence")
    yield 1, 2
    yield 1, 4
    yield 2, 2
    if interval > 2:
        yield interval, 2


def control(a, b, target, gap, phase):
    """Use the matching phase of the crossfade, including both quarters."""
    import cv2

    require(gap in (2, 4) and 0 < phase < gap, "bad phase")
    scores = mid.baselines(a, b, target)
    if 2*phase != gap:
        x, y, truth = (cv2.cvtColor(v, cv2.COLOR_RGBA2RGB) for v in (a, b, target))
        # Integer rounding as at the midpoint, using the exact phase.
        value = (((gap-phase)*x.astype(np.uint16)+phase*y.astype(np.uint16)+gap//2)//gap).astype(np.uint8)
        err = cv2.absdiff(value, truth)
        scores["abs_blend"] = int(err.sum())
        scores["severe_blend"] = int((err.max(axis=-1) >= 64).sum())
    return scores


def evaluate(exe, modes, frames, window):
    import cv2

    require(len(frames) == window["count"] == 49 and frames.dtype == np.uint8
            and frames.ndim == 4 and frames.shape[-1] == 4, "invalid window")
    planes = [mid.plane(frame) for frame in frames]
    tracking = {}

    def track(i, j):
        if (i, j) not in tracking:
            tracking[i, j] = mid.motion(planes[i], planes[j])
        return tracking[i, j]

    start = window["start"]
    controls = {}
    for stride, gap in schedules(window["stride"]):
        source = frames[::stride]
        step = stride*gap
        for mode in modes:
            # Only each pair's two real endpoints reach the worker.
            output = clip_quality.render(exe, source, mode, gap, len(source)-1)
            require(output.shape == (48//step, gap-1, *frames.shape[1:]) and output.dtype == np.uint8,
                    "incomplete output")
            for pair, group in enumerate(output):
                i = pair*step
                k = i+step
                for n, image in enumerate(group, start=1):
                    j = i+n*stride
                    key = i, j, k
                    if key not in controls:
                        costs = control(frames[i], frames[k], frames[j], gap, n)
                        timing = diagnose(costs, track(i, j), track(j, k))
                        controls[key] = dict(**track(i, k), **costs, **timing)
                    # Convert only generated images and their actual targets.
                    err = cv2.absdiff(cv2.cvtColor(frames[j], cv2.COLOR_RGBA2RGB),
                                      cv2.cvtColor(image, cv2.COLOR_RGBA2RGB))
                    yield dict(**window, mode=mode, sample_stride=stride, factor=gap, phase=n,
                               a=start+i, target=start+j, b=start+k, **controls[key],
                               absolute=int(err.sum()), severe=int((err.max(axis=-1) >= 64).sum()),
                               output=hashlib.sha256(image).hexdigest())
            del output, group, image


def compare(video, receipt, exe, modes, height, seconds=20):
    import cv2

    cv2.setNumThreads(1)
    require(modes and len(set(modes)) == len(modes), "empty or repeated modes")
    table = reference.load(video, receipt)
    renderer = digest(exe)
    survey_hash = digest(receipt)
    for window in reference.survey(table, seconds=seconds):
        start = window["start"]
        frames = reference.excerpt(video, table, start, window["count"], height)
        rgba = hashlib.sha256(frames).hexdigest()
        for row in evaluate(exe, modes, frames, window):
            yield dict(file=str(table["sha256"]), receipt=survey_hash, height=height,
                       renderer=renderer, rgba=rgba, **row)
        del frames
        print("checked", start, window["category"], window["stride"], flush=True)
    require(renderer == digest(exe) and survey_hash == digest(receipt)
            and digest(video) == str(table["sha256"]), "inputs changed during scoring")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("receipt", type=Path)
    parser.add_argument("renderer", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("modes", nargs="+", type=int)
    parser.add_argument("--height", type=int, choices=[720, 1080], default=720)
    parser.add_argument("--seconds", type=int, default=20,
                        help="one 49-frame window centered in each complete interval (default 20 s)")
    args = parser.parse_args()
    require(not args.output.exists(), args.output)
    with TemporaryDirectory(dir=args.output.parent) as tmp:
        path = Path(tmp)/"scores.csv"
        rows = list(compare(args.source, args.receipt, args.renderer.resolve(strict=True),
                            args.modes, args.height, args.seconds))
        require(rows, "no scores")
        with path.open("x", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=list(rows[0]), lineterminator="\n")
            writer.writeheader()
            writer.writerows(rows)
        args.output.hardlink_to(path)


if __name__ == "__main__":
    main()
