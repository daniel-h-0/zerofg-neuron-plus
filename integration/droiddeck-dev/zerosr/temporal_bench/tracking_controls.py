"""Compare spatial predictions against zero corrections in the same R7 game windows.

Replay the centered and shifted recordings with the original phase tracker
and history policy. Hold sharpening at the value for that mode. The only
intervention is to supply zero at all four knots of every source pixel.
"""

import argparse
import hashlib
import json
import statistics
import tempfile
from contextlib import contextmanager
from functools import lru_cache
from pathlib import Path

import natural_controls as controls
import natural_motion as bench
import numpy as np
import recorded
import specialist_window as window
import tracking_detail as detail
import tracking_levels as levels
import tracking_models as models
from recording_pairs import _hashes
from tracking_pairs import parent


@lru_cache(maxsize=16)
def blank(size, frames):
    return controls.neutral(*window.WINDOWS[size].input_size, frames)


def references(folder, digest):
    stored = parent(folder, "tracking-detail-27.json", digest)
    registered = parent(folder, "tracking-models-27.json", stored["models"])
    cases, _, _ = models.audit(registered, folder)
    return cases, registered["panels"], stored["rows"], detail.audit(stored, folder)


def roles(mode):
    if mode not in models.MODES:
        raise ValueError("unknown sampling")
    return (
        f"{mode}-matched_gpu",
        f"{mode}-matched_npu",
        *(k for k, (m, _) in levels.ARM.items() if mode == m),
    )


def measure(case, truth, output):
    first = models.FIRST
    sums = np.zeros(len(detail.SUMS), "f8")
    previous = last = None
    image, changes = [], []
    energy = aligned = 0.0
    digest = hashlib.sha256()
    digest.update(output[first - 1])
    prev = recorded.luma(output[first - 1]) - recorded.luma(truth[first - 1])
    for ref, pred in zip(truth[first:], output[first:], strict=True):
        digest.update(pred)
        y = recorded.luma(ref)
        current = recorded.luma(pred)
        signal = recorded.fine(y)
        energy += detail.energy(signal)
        aligned += (signal * recorded.fine(current)).sum(dtype="f8")
        image.append(np.square(current - y).mean(dtype="f8"))
        mask = detail.quiet_tiles(y)
        pair = mask if last is None else last & mask
        previous, row = detail.sample(
            y,
            current,
            detail.fine(y, 1),
            detail.fine(y, 2),
            mask,
            pair,
            previous,
        )
        sums += row
        changes.append(np.square(previous - prev).mean(dtype="f8"))
        last, prev = mask, previous
    motion = recorded.estimated_change(truth[first - 1 :], output[first - 1 :], first)
    if motion["correspondence"] != case["motion"]:
        raise ValueError("motion estimates changed")
    return {
        "output": digest.hexdigest(),
        "sums": sums.tolist(),
        "motion": motion["correspondence"],
        "error": [
            float(np.sqrt(np.mean(image))),
            float(np.sqrt(np.mean(changes))),
            motion["rms"],
            float(aligned / energy),
        ],
    }


@contextmanager
def playback(exe, folder, case, mode):
    win = window.WINDOWS[case["size"]]
    root = folder / case["size"] / mode
    frames = case[mode]["corrected"]
    shape = (frames, *detail.dimensions(case["size"]), 4)
    truth = folder / "truth.rgba"
    source = root / "in.rgba"
    jitter = mode == "rgss"
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp).resolve()
        (d / "labels").write_bytes((root / "labels.txt").read_bytes())
        with source.open("rb") as src, (d / "input").open("wb") as dest:
            if window.convert(win, src, dest) != frames:
                raise ValueError("unexpected input length")
        with (d / "replies").open("wb") as dest:
            reply = controls.neutral(*win.input_size, frames, dest)
        phase = bench.run(exe, d, win.side, jitter, "worker", count=frames)
        with (d / "output").open("rb") as src, (d / "crop").open("wb") as dest:
            if window.convert(win, src, dest, extract=True) != frames:
                raise ValueError("unexpected display length")
        metadata = {
            "chain": bench.digest(exe),
            "input": bench.digest(source),
            "padded": bench.digest(d / "input"),
            "labels": bench.digest(d / "labels"),
            "truth": bench.digest(truth),
            "sharp": 20 if jitter else 0,
            "reply": reply,
            "phase": phase,
        }
        yield metadata, truth, d / "crop", shape


def render(exe, folder, case, mode):
    with playback(exe, folder, case, mode) as (metadata, truth, display, shape):
        reference = np.memmap(truth, "u1", "r").reshape(shape)
        shown = np.memmap(display, "u1", "r").reshape(shape)
        return {**metadata, **measure(case, reference, shown)}


def validate(trial, case, mode, stats, current):
    if (
        any(
            trial[k] != current[k]
            for k in ("chain", "input", "labels", "truth", "phase")
        )
        or trial["padded"] != case[mode]["padded"]
        or trial["motion"] != case["motion"]
        or type(trial["sharp"]) is not int
        or trial["sharp"] != (20 if mode == "rgss" else 0)
        or trial["reply"] != blank(case["size"], case[mode]["corrected"])
    ):
        raise ValueError("different rendering, motion sites, sharpening or replies")
    _hashes(trial["output"])
    if trial["output"] == current["output"]:
        raise ValueError("unchanged display after removing the network")
    sums = trial["sums"]
    if len(sums) != len(detail.SUMS) or not all(
        type(v) in (float, int) and np.isfinite(v) for v in sums
    ):
        raise ValueError("invalid display energies")
    return levels.reduce_trial(case, stats, mode, trial)


def audit(data, folder):
    cases, panels, stats, saved = references(folder, data["detail"])
    if set(cases) != set(data["clips"]):
        raise ValueError("incomplete control windows")
    rows = {}
    seen = {x["output"] for panel in panels.values() for x in panel.values()}
    for key, case in cases.items():
        if set(data["clips"][key]) != set(models.MODES):
            raise ValueError("missing sampling mode")
        result = rows[key] = {}
        for mode in models.MODES:
            trial = data["clips"][key][mode]
            if trial["output"] in seen:
                raise ValueError("repeated output")
            seen.add(trial["output"])
            tags = roles(mode)
            zero = validate(trial, case, mode, stats[key], panels[key][tags[-2]])
            for tag in tags:
                ref = panels[key][tag]
                if ref["phase"] != trial["phase"]:
                    raise ValueError("different phase choices")
                values = dict(saved[key][tag], motion=ref["error"][2])
                result[tag] = levels.compare(values, zero, case["size"])
    return rows


def report(rows):
    print("size role", *levels.REPORT, "lower_image lower_motion")
    for size in models.SIZES:
        for mode in models.MODES:
            for role in roles(mode):
                values = [r[role] for k, r in rows.items() if k.endswith("-" + size)]
                means = [statistics.mean(v) for v in zip(*values, strict=True)]
                wins = [sum(v[i] < 0 for v in values) for i in (0, 1)]
                print(size, role, *[round(x, 3) for x in means], *wins)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ledger", type=Path)
    parser.add_argument(
        "--render", type=Path, nargs=3, metavar=("R7", "ROOT20", "ROOT15")
    )
    a = parser.parse_args()
    folder = a.ledger.parent
    if a.render:
        import cv2

        cv2.setNumThreads(1)
        cv2.ocl.setUseOpenCL(False)
        chain, *roots = a.render
        digest = bench.digest(folder / "tracking-detail-27.json")
        cases, _, _, _ = references(folder, digest)
        source = dict(zip(models.SIZES, roots, strict=True))
        clips = {}
        for key, case in cases.items():
            path = source[case["size"]] / case["clip"]
            clips[key] = {m: render(chain, path, case, m) for m in models.MODES}
            print(key, flush=True)
        data = {"detail": digest, "clips": clips}
    else:
        data = json.loads(a.ledger.read_bytes())
    rows = audit(data, folder)
    if a.render:
        with a.ledger.open("x") as f:
            print(json.dumps(data, allow_nan=False, separators=(",", ":")), file=f)
    report(rows)


if __name__ == "__main__":
    main()
