"""Audit registered stills and pans on the public validation set.

Sintel © copyright Blender Foundation | www.sintel.org | CC BY 3.0.
Pool squared errors across equally sized interiors, never over the outer
border. Count a bad decision even if it precedes the scored pictures.
"""

import argparse
import itertools
import json
import math
from pathlib import Path

import natural_motion as bench
import numpy as np
from recording_pairs import _hashes
from tracking_pairs import parent

ARMS = ("full", "gpu", "npu")
TIMES = {"rest": (12, 20), "start": (20, 24), "late": (24, 32), "pan": (20, 32)}
SIDES = (4, 3)
FLAGS = (False, True)


def schedule():
    return itertools.product(range(bench.SHEETS), SIDES, FLAGS, FLAGS)


def collect(folder, tracking, repeats):
    rows = []
    files = None
    for index, side, area, history in schedule():
        key = f"{index}-{side}-{int(area)}-{int(history)}"
        trial = json.loads((folder / (key + ".json")).read_bytes())
        if files is None:
            files = trial["files"]
        if files != trial.pop("files"):
            raise ValueError("changed binaries during replay")
        if side == 3:
            duplicate = json.loads((repeats / ("again-" + key + ".json")).read_bytes())
            for field in ("files", "case", "truth", "source"):
                if duplicate[field] != (files if field == "files" else trial[field]):
                    raise ValueError("repeat changed the model or reference")
            if duplicate["inputs"] != {
                k: v for k, v in trial["inputs"].items() if k != "replies"
            } or set(duplicate["results"]) != {"repeat"}:
                raise ValueError("repeat has a different input or ledger")
            trial["results"]["repeat"] = duplicate["results"]["repeat"]
        rows.append(trial)
    return {
        "tracking": bench.digest(tracking),
        "validation": bench.VALIDATION,
        "files": files,
        "rows": rows,
    }


def label_hash(history):
    import hashlib

    data = []
    for i in range(bench.FRAMES):
        dx, dy = bench.OFFSETS[i % 4] if history else (0, 0)
        data.append(f"{i} {i % 4} {dx} {dy}\n")
    return hashlib.sha256("".join(data).encode()).hexdigest()


def check_scores(measured, history, *, exact=False):
    phase = measured["phase"]
    if (
        type(phase) is not str
        or len(phase) != (bench.FRAMES - 7 if history else 0)
        or not set(phase) <= set("0123")
    ):
        raise ValueError("invalid phase decisions")
    _hashes(measured["picture"])
    values = np.asarray(measured["metrics"], dtype="f8")
    if values.shape != (bench.FRAMES - bench.FIRST, 6) or not np.isfinite(values).all():
        raise ValueError("wrong number of scores or missing values")
    image, change, fine, truth, dot, predicted = values.T
    if (
        np.any(image <= 0)
        or np.any(change < 0)
        or np.any(fine < 0)
        or np.any(truth <= 0)
        or np.any(predicted <= 0)
        or np.any(dot**2 > truth * predicted + 1e-7)
        or not np.allclose(fine, truth + predicted - 2 * dot, rtol=0, atol=1e-7)
    ):
        raise ValueError("inconsistent fine differences")
    still = bench.STATIC - bench.FIRST
    if (
        exact
        and not history
        and (np.any(change[:still]) or np.any(values[:still] != values[0]))
    ):
        raise ValueError("single-frame result changed at rest")
    if not np.all(truth == truth[0]):
        raise ValueError("unregistered reference pixels")
    # Delta of consecutive aligned errors cannot exceed the sum of
    # their magnitudes, or fall below the difference of their magnitudes.
    rms = np.sqrt(image)
    if np.any(np.sqrt(change[1:]) > rms[1:] + rms[:-1] + 1e-6) or np.any(
        np.sqrt(change[1:]) < np.abs(np.diff(rms)) - 1e-6
    ):
        raise ValueError("motion score outside the possible interval")
    return float(truth[0])


def audit(data, folder):
    tracking = parent(folder, "tracking-27.json", data["tracking"])
    sparse = parent(folder, "sparse-26.json", tracking["sparse"])
    panel = parent(folder, "panel-placement-26.json", sparse["padded"])
    expected = {
        "current": tracking["files"]["chain"],
        "worker": panel["binaries"]["kernels"],
        "full": panel["binaries"]["release"],
    }
    if data["validation"] != bench.VALIDATION or data["files"] != expected:
        raise ValueError("different validation patches or models")
    refs = {}
    inputs = set()
    replies = set()
    seen = {}
    traces = {}
    for row, case in zip(data["rows"], schedule(), strict=True):
        number, side, _, jitter = case
        if row["case"] != list(case) or list(map(type, row["case"])) != [
            int,
            int,
            bool,
            bool,
        ]:
            raise ValueError("missing, repeated or reordered run")
        roles = (*ARMS, "repeat") if side == 3 else ARMS
        if set(row["results"]) != set(roles):
            raise ValueError("missing route")
        src = row["inputs"]
        _hashes(row["source"], row["truth"], *src.values())
        if (
            set(src) != {"input", "replies", "labels"}
            or src["labels"] != label_hash(jitter)
            or src["input"] in inputs
            or src["replies"] in replies
        ):
            raise ValueError("inconsistent picture, label or response stream")
        inputs.add(src["input"])
        replies.add(src["replies"])
        for role in roles:
            trial = row["results"][role]
            level = check_scores(trial, jitter, exact=role in ("gpu", "npu"))
            key = (row["source"], row["truth"], level)
            if key != refs.setdefault(number, key):
                raise ValueError("different reference")
            identity = (src["input"], trial["metrics"])
            if seen.setdefault(trial["picture"], identity) != identity:
                raise ValueError("same picture digest with different scores")
            if (
                role in ("gpu", "npu")
                and traces.setdefault(case, trial["phase"]) != trial["phase"]
            ):
                raise ValueError("unexpected route-dependent votes")
    for i in (0, 1):
        if len({r[i] for r in refs.values()}) != bench.SHEETS:
            raise ValueError("reused scene")
    return data["rows"]


def group(rows, side, area, history, arm, period):
    if (
        side not in SIDES
        or (arm not in ARMS and (side, arm) != (3, "repeat"))
        or period not in TIMES
    ):
        raise ValueError("unknown setting")
    matching = [
        r["results"][arm] for r in rows if r["case"][1:] == [side, area, history]
    ]
    return pool(matching, period)


def pool(matching, period):
    """Same registered sites, equally weighted across sheets and frames."""
    start, end = TIMES[period]
    if len(matching) != bench.SHEETS:
        raise ValueError("incomplete motion test")
    samples = np.array([r["metrics"] for r in matching])[
        :, start - bench.FIRST : end - bench.FIRST
    ]
    mean = samples.mean(axis=(0, 1))
    error, change, residual, ref, dot, pred = mean
    return {
        "psnr": 10 * math.log10(255**2 / error),
        "image": math.sqrt(error),
        "motion": math.sqrt(change),
        "fine": math.sqrt(residual),
        "contrast": float(dot / ref),
        "other": math.sqrt(max(0.0, pred - dot * dot / ref)),
        "wrong": sum(
            sum(v != "0" for v in r["phase"][start - 7 : end - 7]) for r in matching
        ),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("--collect", type=Path, nargs=2, metavar=("PRIMARY", "REPEATS"))
    a = parser.parse_args()
    if a.collect:
        data = collect(
            a.collect[0], a.report.with_name("tracking-27.json"), a.collect[1]
        )
    else:
        data = json.loads(a.report.read_bytes())
    rows = audit(data, a.report.parent)
    if a.collect:
        with a.report.open("x") as f:
            print(json.dumps(data, separators=(",", ":"), allow_nan=False), file=f)
    for side, area, history, arm in itertools.product(SIDES, FLAGS, FLAGS, ARMS):
        print(
            side / 2,
            "area" if area else "center",
            "history" if history else "single",
            arm,
        )
        for t in TIMES:
            print(
                " ",
                t,
                " ".join(
                    f"{k}={v:.4f}"
                    for k, v in group(rows, side, area, history, arm, t).items()
                ),
            )


if __name__ == "__main__":
    main()
