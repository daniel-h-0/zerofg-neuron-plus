"""Measure the effect of missing ZeroSR corrections on a registered render.

One precomputed knot packet per source, in order. The chain gives
selected packets a wrong source ID. It still displays each picture once
and drains the last one. Check the actual correction count, phase and
full outputs. This is a quality test with no scheduling or timing model.
"""

import argparse
import hashlib
import json
import random
import subprocess
import tempfile
from pathlib import Path

from hitches import FIRST, sha, wrong_votes
from ratio import check_replay
from sr_reference import checked, planes

# Vary the offset between cameras. The two half-coverage cases differ
# only in the spacing of the replies. Match their scored counts exactly.
RATES = {
    "all": (1, 1),
    "sixteen": (15, 16),
    "eight": (7, 8),
    "four": (3, 4),
    "half": (1, 2),
    "quarter": (1, 4),
    "none": (0, 1),
}
CASES = (*RATES, "burst", "once", "scattered", "irregular")
FIELDS = ("err", "flick2", "detail", "flick")


def mask(name, camera, count):
    if name not in CASES or type(camera) is not int or camera < 0 or count <= FIRST:
        raise ValueError("unknown case or incomplete input")
    if name == "once":
        at = FIRST + (7 * camera + 5) % (count - FIRST)
        return "1" * at + "0" + "1" * (count - 1 - at)
    if name in ("scattered", "irregular"):
        # Break any correlation between a regular miss and a jitter phase.
        # Match counts both before and after the start of scoring.
        base = mask("eight" if name == "scattered" else "half", camera, count)
        rng = random.Random(24953 + 101 * camera + CASES.index(name))
        warm, scored = list(base[:FIRST]), list(base[FIRST:])
        rng.shuffle(warm)
        rng.shuffle(scored)
        return "".join(warm + scored)
    if name == "burst":
        # Two gaps per scored interval, with the same total replies as
        # half. Wrap the pattern to cover the warmup as well.
        n = count - FIRST
        k = mask("half", camera, count)[FIRST:].count("1")
        block = "1" * (k // 2) + "0" * ((n - k) // 2)
        block += "1" * (k - k // 2) + "0" * (n - k - (n - k) // 2)
        return "".join(block[(i - FIRST + camera * 5) % n] for i in range(count))
    a, b = RATES[name]
    return "".join("1" if (i + 7 * camera) % b < a else "0" for i in range(count))


def validate(lines, log, ledger, out, hits, pixels, jitter):
    n = len(ledger)
    if n <= FIRST or len(hits) != n or set(hits) - {"0", "1"}:
        raise ValueError("incorrect number or kind of reply flags")
    if any(len(row.split()) not in (5, 8) for row in lines.splitlines()):
        raise ValueError("incomplete trace")
    names = [line.split()[:2] for line in ledger]
    if (
        any(len(x) != 2 for x in names)
        or [line.split()[:2] for line in lines.splitlines()] != names
    ):
        raise ValueError("reordered or missing source")
    k = hits.count("1")
    if (
        f"Matched {k} of {n} knot replies. Timings exclude inference."
        not in log.splitlines()
        or f"Grid dispatches or matched responses: {k}" not in log.splitlines()
    ):
        raise ValueError("wrong number of matched corrections")
    locked = check_replay(n, jitter, out, pixels, lines)
    if locked != (n - 7 if jitter else 0) or (
        jitter and wrong_votes(lines, ledger, list(range(n)), count=n)
    ):
        raise ValueError("bad phase or lock count")
    return locked


def pictures(out, count, stride):
    with out.open("rb") as src:
        for _ in range(count):
            frame = src.read(stride)
            if len(frame) != stride:
                raise ValueError("truncated output")
            yield hashlib.sha256(frame).digest()
        if src.read(1):
            raise ValueError("trailing pictures")


def replay(args, name, temp):
    ledger = args.ledger.read_text().splitlines()
    n = len(ledger)
    hits = mask(name, args.camera, n)
    w, h = map(int, args.output.split("x"))
    out = temp / "shown"
    key = "acc_knots" if args.jitter else "knots"
    run = subprocess.run(
        [
            args.chain,
            args.source,
            args.ledger,
            out,
            f"size={args.size}",
            f"out={args.output}",
            "sharp=0.20" if args.jitter else "sharp=0",
            f"{key}={args.knots}",
            f"replies={hits}",
        ],
        text=True,
        capture_output=True,
        cwd=temp,
        check=True,
    )
    locked = validate(run.stdout, run.stderr, ledger, out, hits, w * h, args.jitter)
    score = json.loads(
        subprocess.check_output(
            [
                args.scorer,
                args.truth,
                out,
                f"first={FIRST}",
                f"size={args.output}",
                "frames=1",
            ],
            cwd=temp,
        )
    )
    metrics = checked(planes(args.truth), score)["all"]
    if metrics["share"] != (n - FIRST) * w * h or len(score["frames"]) != n - FIRST:
        raise ValueError("incomplete score")
    frames = [] if args.jitter else list(pictures(out, n, 4 * w * h))
    return {
        "hits": hits,
        "locked": locked,
        "scores": [metrics[k] for k in FIELDS],
        "output": sha(out),
    }, frames


def sweep(args, temp):
    rows = {}
    endpoints = {}
    for name in ("all", "none", *(k for k in CASES if k not in ("all", "none"))):
        row, frames = replay(args, name, temp)
        rows[name] = row
        if name in ("all", "none"):
            endpoints[int(name == "all")] = frames
        elif not args.jitter and any(
            frame != endpoints[int(flag)][i]
            for i, (frame, flag) in enumerate(zip(frames, row["hits"], strict=True))
        ):
            raise ValueError("spatial result depends on other replies")
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    names = ["chain", "scorer", "source", "ledger", "knots", "truth"]
    for name in names:
        parser.add_argument(name, type=lambda p: Path(p).resolve())
    parser.add_argument("--camera", type=int, required=True)
    parser.add_argument("--size", required=True)
    parser.add_argument("--output", default="1280x720")
    parser.add_argument("--jitter", action="store_true")
    args = parser.parse_args()
    data = {k: sha(getattr(args, k)) for k in names[:-1]}
    data.update(
        camera=args.camera,
        jitter=args.jitter,
        size=args.size,
        output_size=args.output,
        fields=FIELDS,
    )
    data["reference"] = {
        k: sha(args.truth / k) for k in planes(args.truth)
    }
    with tempfile.TemporaryDirectory() as tmp:
        data["cases"] = sweep(args, Path(tmp))
    print(json.dumps(data, allow_nan=False))


if __name__ == "__main__":
    main()
