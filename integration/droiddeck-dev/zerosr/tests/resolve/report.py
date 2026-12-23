"""Prepare private test cases for --report and summarize raw paired GPU timestamps."""

import argparse
from pathlib import Path
import re

import numpy as np

from compare import RGSS, header, rolling_cases


def prepare(destination, history, motion, height, rounds, history_start, rolling=False):
    """History is one RGSS quartet in phase order. Motion is unjittered replay data."""
    w, h = height * 16 // 9, height
    side = 4 if height == 540 else 3
    dims = (w, h, 1920, 1080)
    # Deterministic bytes exercise the residual read. They are not game network output.
    residual = np.arange(1920 * 1080, dtype=np.uint8).tobytes()

    def frames(root, count):
        data = []
        for i in range(count):
            raw = (root / f"in_{i:02d}.rgba").read_bytes()
            if len(raw) != w * h * 4:
                raise ValueError(f"unexpected payload size at frame {i}, expected RGBA8 {w}x{h}")
            data.append(raw)
        return data[::-1]  # H0 is newest.

    controls = dict(phase=3, pattern=RGSS, rounds=rounds, side=side)
    with destination.open("xb") as out:
        still = frames(history, 4)
        # Rotate the repeated cycle so H0 always contains RGSS phase 3.
        still = still[history_start:] + still[:history_start]
        out.write(header(dims, **controls))
        out.writelines(still * 2)
        out.write(residual)
        out.write(header(dims, phase=3, rounds=rounds, repeat=True, side=0))
        out.write(header(dims, **controls))
        out.writelines(frames(motion, 8))
        out.write(residual)
        out.write(header(dims, **controls, repeat=True, cam=(2, 2.1)))
        out.write(header(dims, **controls, repeat=True, locked=False))
        if rolling:
            out.write(header(dims, **controls, repeat=True, cold=True))


WALK = (127, 71, 192, 108)


def walk(destination):
    """Replay a linked odd-sized sequence. Timing here is immaterial."""
    with destination.open("xb") as out:
        for _, frames, residual, kw in rolling_cases(*WALK, "rgba"):
            out.write(header(WALK, rounds=2, **kw))
            out.write(frames.tobytes())
            out.write(residual.tobytes())


LABELS = ("periodic", "periodic-no-residual", "motion", "motion-no-camera-gate", "spatial")


def summary(log, allow_output_changes, rolling=False, walk=False):
    text = log.read_text(encoding="utf-8")
    items = re.findall(r"^case=(\d+) locked=(\d+) side=(\d+) gate=(\d+)/(\d+) differences=(\d+) peak=(\d+)\s+us=([^\n]+)", text, re.M)
    labels = (*LABELS, "motion-cold") if rolling else LABELS
    expected = 64 if walk else len(labels)
    if len(items) != expected or not re.search(rf"^completed={expected}\s*$", text, re.M):
        raise ValueError("incomplete GPU replay log")
    if walk:
        for i, (item, sample) in enumerate(zip(items, rolling_cases(*WALK, "rgba"), strict=True)):
            case, locked, side, ga, gb, diff, peak, _ = item
            controls = sample[-1]
            if ((int(case), int(locked), int(side)) != (i, controls["locked"], controls["side"])
                    or ga != gb or int(diff) or int(peak)):
                raise ValueError(f"unexpected rolling output at frame {i}")
        print(f"{expected} linked sequence checks passed")
        return
    print("case                 old_us new_us old_p95 new_p95 paired_% changed_channels peak")
    bad_gate = changed = False
    for i, (case, locked, side, ga, gb, diff, peak, ticks) in enumerate(items):
        if (int(case) != i or int(locked) != int(i != 4) or
                int(side) not in ((0,) if i == 1 else (3, 4))):
            raise ValueError("unexpected fixture sequence")
        bad_gate |= ga != gb
        changed |= int(diff) != 0 or int(peak) != 0
        pairs = np.array([[float(x) for x in t.split(",")] for t in ticks.split()])[8:-1]
        # ABBA order. Drop the initial eight rounds and the readback round.
        if len(pairs) < 12 or pairs.shape[1:] != (2,) or not (np.isfinite(pairs) & (pairs > 0)).all():
            raise ValueError("invalid GPU timestamps")
        med = np.median(pairs, axis=0)
        p95 = np.percentile(pairs, 95, axis=0)
        change = 100 * (np.median(pairs[:, 1] / pairs[:, 0]) - 1)
        print(f"{labels[i]:22} {med[0]:6.2f} {med[1]:6.2f} {p95[0]:7.2f} {p95[1]:7.2f}"
              f" {change:+7.2f} {diff:>16} {peak:>4}")
    if bad_gate:
        raise ValueError("camera gate mismatch")
    if changed and not allow_output_changes:
        raise ValueError("output mismatch")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="action", required=True)
    prep = sub.add_parser("prepare")
    prep.add_argument("destination", type=Path)
    prep.add_argument("history", type=Path)
    prep.add_argument("motion", type=Path)
    prep.add_argument("--height", type=int, choices=(540, 720), default=720)
    prep.add_argument("--rounds", type=int, choices=range(21, 129), default=52, metavar="21..128")
    prep.add_argument("--history-start", type=int, choices=range(4), default=0,
                      help="RGSS phase of the first historical frame")
    prep.add_argument("--rolling", action="store_true", help="append a cold-start control")
    sequence = sub.add_parser("walk")
    sequence.add_argument("destination", type=Path)
    report = sub.add_parser("summary")
    report.add_argument("log", type=Path)
    path = report.add_mutually_exclusive_group()
    path.add_argument("--allow-output-changes", action="store_true",
                      help="quality experiments only, keep camera checks enabled")
    path.add_argument("--rolling", action="store_true", help="include the cold-start control")
    path.add_argument("--walk", action="store_true", help="check consecutive rolling submissions")
    args = vars(ap.parse_args())
    {"prepare": prepare, "walk": walk, "summary": summary}[args.pop("action")](**args)
