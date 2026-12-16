"""Replay a fixed-step RGBA8 reference with the ordinary and clocked estimators.

The time unit describes a controlled reference timeline, never measured FPS.
Only endpoint images and pair durations are passed to the renderer.
"""
import argparse
import csv
import hashlib
import io
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

import numpy as np

if __package__:
    from .clip_quality import digest, require
else:
    from clip_quality import digest, require


def schedule(label):
    """Return the output factor, input frame indices and withheld indices."""
    if label == "mixed":
        factor, steps = 2, [2, 4, 2, 4, 2, 4, 2, 2]
    else:
        require(label in ("2", "4"), "unknown schedule")
        factor = int(label)
        steps = [factor] * (22 // factor)
    indices = [0]
    hidden = []
    for step in steps:
        hidden.extend(indices[-1] + p*step//factor for p in range(1, factor))
        indices.append(indices[-1] + step)
    return factor, indices, hidden


def decisions(text, durations):
    rows = csv.DictReader(io.StringIO(text))
    require(rows.fieldnames == ["pair", "elapsed_ns", "projected", "cut", "accelerated"],
            "unexpected clock log")
    result = []
    for i, duration in enumerate(durations):
        row = next(rows, None)
        require(row and None not in row and None not in row.values(), "incomplete pair")
        values = {k: int(v) for k, v in row.items()}
        require(values["pair"] == i and values["elapsed_ns"] == duration, "interval mismatch")
        require(all(values[k] in (0, 1) for k in ("projected", "cut", "accelerated")), "flag")
        result.append(values)
        if values["accelerated"]:
            require(i >= 2 and all(r["projected"] and not r["cut"] for r in result[-3:]),
                    "insufficient camera history")
    require(next(rows, None) is None, "extra pair")
    return result


def compare(exe, source, label, height=720):
    factor, indices, hidden = schedule(label)
    require(height in (720, 1080), "unsupported resolution")
    shape = (height, height*16//9, 4)
    size = int(np.prod(shape))
    require(source.stat().st_size % size == 0, "partial frame")
    # Fix the hashed input window across all schedules.
    frames = np.fromfile(source, dtype=np.uint8, count=24*size)
    require(frames.size == 24*size, "need 24 frames")
    frames = frames.reshape(24, *shape)
    endpoints = frames[indices].tobytes()
    durations = [(b-a)*10_000_000 for a, b in zip(indices, indices[1:])]
    build = digest(exe)

    def run(mode, times=None):
        args = [str(exe.resolve()), "clocked" if times else "generate", str(factor), str(mode)]
        if times:
            args.append(str(times))
        cmd = subprocess.run(args, input=endpoints, capture_output=True, check=True)
        require(len(cmd.stdout) == len(hidden)*size, "wrong output length")
        return cmd.stdout, cmd.stderr

    previous, _ = run(68)
    plain, _ = run(69)
    require(plain == previous, "mode 69 differs without a clock")
    del plain
    with TemporaryDirectory() as temp:
        times = Path(temp)/"intervals.txt"
        times.write_text("".join(f"{dt}\n" for dt in durations), encoding="ascii")
        current, log = run(69, times)
    trace = decisions(log.decode("ascii"), durations)
    require(digest(exe) == build, "renderer changed during replay")

    def score(rgb, target):
        error = np.abs(rgb.astype(np.int16) - target)
        return [int(error.sum()), int((error.max(axis=2) >= 64).sum())]

    a, b = (np.frombuffer(buf, dtype=np.uint8).reshape(-1, *shape) for buf in (previous, current))
    slots = []
    for i, t in enumerate(hidden):
        left, right, target = a[i, ..., :3], b[i, ..., :3], frames[t, ..., :3]
        pair = i // (factor-1)
        changed = int((left != right).any(axis=2).sum())
        require(not changed or trace[pair]["accelerated"], "change outside correction")
        slots.append(dict(pair=pair, frame=t, changed=changed, before=score(left, target),
                          after=score(right, target)))

    def sha(value):
        return hashlib.sha256(value).hexdigest()

    return dict(renderer=build, height=height, schedule=label, input=sha(frames),
                endpoints=indices, endpoint_sha256=sha(endpoints), mode68=sha(previous),
                unclocked69=sha(previous), clocked69=sha(current), trace=trace, slots=slots)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("input", type=Path)
    parser.add_argument("--schedule", choices=("2", "4", "mixed"), required=True)
    parser.add_argument("--height", type=int, choices=(720, 1080), default=720)
    args = parser.parse_args()
    print(json.dumps(compare(args.exe, args.input, args.schedule, args.height), indent=2))
