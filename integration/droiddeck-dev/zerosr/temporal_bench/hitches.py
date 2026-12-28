"""Replay a jittered render with picture delays under advancing labels.

Use the same index, render and schedule for all arms. A supplied knot file
contains one RGBA8 response for each original input, in original order.
Use the single-source integer reference at zero sharpening for those knots.
All arms use 20% display sharpening. By default use 48 frames at 1080p.
The optional --sources tests take 36 or 48 frames from a 720p reference at
a second set of camera positions. Each case uses the normal labels.
Both sets use the generated in.rgba and labels.txt in the stream folder.
No device, late-worker or timing model.
"""

import argparse
import hashlib
import json
import random
import subprocess
import tempfile
from pathlib import Path

from ratio import check_replay
from sr_reference import checked, planes
from slip import picture_rows, rotations

EVENTS = ("normal", "hold", "catch", "queue", "burst", "skip", "variable")
COUNT = 48
SECONDARY = ("delayed", "irregular")
SHORT = 36
FIRST = 14
PIXELS = 1920 * 1080


def timeline(event, index):
    """Return the original picture number for each arriving frame."""
    if index < 0 or event not in EVENTS:
        raise ValueError("invalid scene index or schedule")
    at = 15 + index * 7 % 8
    if event == "normal":
        return list(range(COUNT))
    if event in ("hold", "skip"):
        return picture_rows(
            COUNT, at, "skip2" if event == "skip" and index % 2 else event
        )
    # Row relative to the first event -> new delay. Positive delays repeat
    # a picture. Decreasing a delay skips one or more pictures.
    changes = {
        "catch": {0: 1, 2 + index % 11: 0},
        "queue": {0: 1, 3 + index % 4: 2, 8 + index * 3 % 5: 1, 14 + index % 7: 0},
        "burst": {0: 1, 1: 2, 2: 3, 3: 0, 9: 1, 10: 0},
        "variable": {0: -1, 4: 0, 5: 1, 9: 2, 10: 1, 17: 0, 20: 1, 21: 0},
    }[event]
    delay, rows = 0, []
    for i in range(COUNT):
        delay = changes.get(i - at, delay)
        rows.append(i - delay)
    return rows


def secondary(event, index, count):
    """Independent 720p trials. Use the same arrivals for all four input filters."""
    if event not in SECONDARY or index < 0 or count not in (SHORT, COUNT):
        raise ValueError("invalid secondary test")
    rng = random.Random(65796 + 19 * index + SECONDARY.index(event))
    if event == "delayed":
        start = rng.randrange(15, 18)
        stop = start + rng.randrange(1, 14)
        repeat = stop + rng.randrange(1, 4)
        return [i - int(start <= i < stop or i == repeat) for i in range(count)]
    # Repeat a frame, then let the backlog vary between 0 and 3 frames.
    start = rng.randrange(15, 19)
    delay, rows = 0, []
    for i in range(count):
        if i == start:
            delay = 1
        elif start < i < count - 4:
            step = rng.choices([-2, -1, 0, 1], [0.04, 0.24, 0.50, 0.22])[0]
            delay = max(0, min(3, delay + step))
        elif i >= count - 4:
            delay = 0
        rows.append(i - delay)
    return rows


def neutral(w, h, count, dest=None):
    """Hash or write a full-strength stream of zero grid corrections."""
    frame = bytes([128]) * (4 * w * h)
    digest = hashlib.sha256()
    for _ in range(count):
        if dest is not None:
            dest.write(frame)
        digest.update(frame)
    return digest.hexdigest()


def reorder(source, output, rows, stride, *, count=COUNT):
    """Apply one mapping to both the source and its own corrections."""
    if stride <= 0 or source.stat().st_size != count * stride:
        raise ValueError(f"wrong frame count or dimensions for {source}")
    digest = hashlib.sha256()
    with source.open("rb") as src, output.open("wb") as dst:
        for index in rows:
            src.seek(stride * index)
            frame = src.read(stride)
            if len(frame) != stride:
                raise ValueError(f"short read in {source}")
            dst.write(frame)
            digest.update(frame)
    return digest.hexdigest()


def wrong_votes(trace, labels, rows, *, count=COUNT):
    expected = [line.split()[:2] for line in labels]
    if (
        len(labels) != count
        or [line.split()[:2] for line in trace.splitlines()] != expected[: len(rows)]
    ):
        raise ValueError("submitted ledger changed")
    phases = [int(pid) for _, pid in expected]
    if any(p not in range(4) for p in phases):
        raise ValueError("invalid phase in jittered stream")
    votes, before = rotations(trace, len(rows), FIRST)
    if FIRST - before != 7:
        raise ValueError("expected votes from row 7")
    return [i for i, v in enumerate(votes, 7) if v != (phases[rows[i]] - phases[i]) % 4]


def scores(report, rows, *, pixels=PIXELS):
    result, frames = report["all"], report["frames"]
    if (
        len(frames) != len(rows) - FIRST
        or result["share"] != len(frames) * pixels
        or not 0 < result["tracked"] <= result["share"]
    ):
        raise ValueError("incomplete image or motion coverage")
    for i, value in enumerate(frames, FIRST):
        if (value is None) != (rows[i] > rows[i - 1] + 1):
            raise ValueError(f"incorrect motion coverage on transition to row {i}")
    return result


def sha(path):
    with path.open("rb") as src:
        return hashlib.file_digest(src, "sha256").hexdigest()


def run(args, event, temp):
    stream = args.stream.resolve()
    chain, scorer = args.chain.resolve(), args.scorer.resolve()
    w, h = map(int, args.size.split("x"))
    ow, oh = (1280, 720) if args.sources else (1920, 1080)
    lines = (stream / "labels.txt").read_text().splitlines()
    count = len(lines) if args.sources else COUNT
    if not 0 < w <= ow or not 0 < h <= oh:
        raise ValueError(f"expected an input within {ow}x{oh}")
    rows = (
        secondary(event, args.index, count)
        if args.sources
        else timeline(event, args.index)
    )
    n = len(rows)
    source, labels, output = temp / "input", temp / "labels", temp / "out"
    labels.write_text("\n".join(lines[:n]) + "\n")
    mapping = temp / "mapping"
    mapping.write_text("".join(f"{i}\n" for i in rows))
    data = reorder(stream / "in.rgba", source, rows, w * h * 4, count=count)
    knots = None
    if args.knots:
        reply = temp / "coeff"
        knots = reorder(args.knots, reply, rows, w * h * 4, count=count)
        route = f"acc_knots={reply}"
    else:
        route = f"grid={args.grid}"
    replay = subprocess.run(
        [
            chain,
            source,
            labels,
            output,
            f"size={args.size}",
            f"out={ow}x{oh}",
            "sharp=0.200",
            "temporal=1",
            route,
        ],
        cwd=temp,
        text=True,
        capture_output=True,
        check=True,
    )
    if (
        f"Grid dispatches or matched responses: {n}" not in replay.stderr.splitlines()
        or (
            args.knots
            and f"Replayed {n} aligned knot frames. Timings exclude inference."
            not in replay.stderr.splitlines()
        )
    ):
        raise ValueError("missing grid work or corrections")
    trace = replay.stdout
    wrong = wrong_votes(trace, lines, rows, count=count)
    locked = check_replay(n, True, output, ow * oh, trace)
    scored = json.loads(
        subprocess.check_output(
            [
                scorer,
                stream,
                output,
                f"first={FIRST}",
                f"size={ow}x{oh}",
                f"timeline={mapping}",
                "frames=1",
            ],
            cwd=temp,
        )
    )
    checked(planes(stream), scored)
    return {
        "index": args.index,
        "event": event,
        "size": args.size,
        "mapping": rows,
        "input": data,
        "labels": sha(labels),
        "exe": sha(chain),
        "scorer": sha(scorer),
        "knots": knots,
        "locked": locked,
        "wrong": wrong,
        "output": sha(output),
        "scores": scores(scored, rows, pixels=ow * oh),
        "frame": scored["frames"],
    }


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("stream", type=Path)
    p.add_argument("size", help="source WIDTHxHEIGHT")
    p.add_argument(
        "index", type=int, help="zero-based scene index to vary event positions"
    )
    p.add_argument("chain", type=Path)
    p.add_argument("scorer", type=Path)
    route = p.add_mutually_exclusive_group(required=True)
    route.add_argument("--grid", choices=("full", "any"))
    route.add_argument("--knots", type=Path)
    p.add_argument("--sources", action="store_true", help="secondary 720p set")
    p.add_argument(
        "--event", choices=EVENTS + SECONDARY, help="default runs the entire set"
    )
    args = p.parse_args()
    events = SECONDARY if args.sources else EVENTS
    if args.event and args.event not in events:
        p.error("event does not belong to the selected set")
    for event in (args.event,) if args.event else events:
        with tempfile.TemporaryDirectory() as td:
            row = run(args, event, Path(td).resolve())
        print(json.dumps(row, allow_nan=False, separators=(",", ":")), flush=True)


if __name__ == "__main__":
    main()
