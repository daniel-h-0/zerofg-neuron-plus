"""Score a fixed-size offscreen replay, including the NPU's one-source delay.

Use the original render directory and the captures from chain_replay (LIVE_REPLAY=1).
For unpaced NPU readbacks only, append one label with the next frame number and the first phase.
The replay cycles the input at the drain. Never score its output against that phase.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
from statistics import median
import subprocess
import tempfile
from sr_reference import checked, planes


def rotation(row):
    """Net four-phase correction relative to the submitted label."""
    # jsr_phase_label adds the CPU rotation before jsr_acc_errors builds
    # the shader's four alternatives. The shader chooses a further offset
    # relative to that new phase. For example, 1 and 3 cancel.
    if len(row) != 8:
        raise ValueError("missing phase vote")
    cpu, shader = map(int, row[5:7])
    if not (0 <= cpu < 4 and 0 <= shader < 4):
        raise ValueError("phase rotation out of range")
    return (cpu + shader) % 4


def records(log, name, width, count):
    rows = [row.split()[1:] for row in log.splitlines() if row.startswith(name + " ")]
    if len(rows) != count or any(len(row) != width for row in rows):
        raise ValueError(f"incomplete {name} trace")
    rows = [list(map(int, row)) for row in rows]
    if any(row[0] != i for i, row in enumerate(rows)):
        raise ValueError(f"out-of-order {name} trace")
    return rows


def check(labels, trace, log, *, temporal, npu, first=14, paced=False):
    """Check each measured submission. Pixel scores also need a predecessor."""
    return _check(labels, trace, log, temporal, npu, first, paced, None)


def _check(labels, trace, log, temporal, npu, first, paced, misses):
    if not 2 <= first < len(labels):
        raise ValueError("no scoring interval")
    count = len(labels) + int(npu and not paced)
    rows = [row.split() for row in trace.splitlines()]
    if len(rows) != count or any(len(row) not in (5, 8) for row in rows):
        raise ValueError("incomplete frame trace")
    rates = records(log, "rate", 4, count)
    answers = records(log, "answer", 6, count if npu else 0)
    if npu and "reaped 1 status 0" not in log.splitlines():
        raise ValueError("missing clean worker exit")
    if paced != any(row.startswith("input ") for row in log.splitlines()):
        raise ValueError("paced replay has no frame readbacks")
    if paced:
        times = records(log, "input", 2, count)
        fence = records(log, "complete", 2, count)
        if times[0][1] or any(t[1] >= end[1] for t, end in zip(times, fence)) or any(
                end[1] > t[1] for t, end in zip(times[1:], fence)):
            raise ValueError("inconsistent submission times")
    start = first if paced else first - 1 + int(npu)
    for i, (frame, rate) in enumerate(zip(rows, rates)):
        _, clock, locked, corrections = rate
        if int(frame[0]) != i or int(frame[1]) != labels[i % len(labels)]:
            raise ValueError(f"frame or label out of order at {i}")
        if int(frame[3]) != locked or (not temporal and locked):
            raise ValueError(f"unexpected accumulator state at {i}")
        if i < start:
            continue
        if clock <= 0 or not 0 < float(frame[4]) < math.inf:
            raise ValueError(f"missing GPU observation at {i}")
        applied = corrections - rates[i - 1][3]
        if applied == 0 and misses is not None:
            misses.append(i)
        elif applied != 1:
            raise ValueError(f"missing correction at {i}")
        if temporal and (locked != rates[i - 1][2] + 1 or len(frame) != 8 or rotation(frame) != 0):
            raise ValueError(f"missing lock or incorrect rotation at {i}")
        if npu:
            _, uploaded, _, elapsed, source, display = answers[i]
            # Lock may have invalidated the worker during warmup. At each
            # measured submission the displayed source must be the one just
            # submitted on the previous line, even if the ID base has moved.
            if not paced and source != answers[0][4] + i:
                raise ValueError(f"wrong NPU source at {i}")
            if elapsed <= 0 or not (0 < display == answers[i - 1][4] == source - 1):
                raise ValueError(f"wrong NPU source at {i}")
            if (applied and uploaded != display) or (not applied and not 0 <= uploaded < display):
                raise ValueError(f"wrong NPU source at {i}")
    result = {
        "offset": int(npu),
        "scored": count - start if paced else len(labels) - first,
        "verified": count - start,
        "gpu_us": median(float(row[4]) for row in rows[start:]),
        "gpu_mhz": median(row[1] for row in rates[start:]) / 1e6,
        "htp_us": median(row[3] for row in answers[start:]) if npu else None,
    }

    if paced:
        result["interval_us"] = median(times[i][1] - times[i - 1][1] for i in range(start, count))
        result["fence_us"] = median(fence[i][1] - times[i][1] for i in range(start, count))
        if misses is not None:
            completed = [row[2] for row in answers[start - 1:]]
            if any(b < a for a, b in zip(completed, completed[1:])) or completed[-1] == completed[0]:
                raise ValueError("missing or inconsistent worker completions")
            result["completed"] = completed[-1] - completed[0]
    return result


def timing(labels, trace, log, *, npu, count, warmup):
    """Check a cyclic RGSS run. The last source stays pending on the NPU."""
    if not labels or not 2 <= warmup < count:
        raise ValueError("invalid timing window")
    repeated = [labels[i % len(labels)] for i in range(count)]
    return check(repeated, trace, log, temporal=True, npu=npu, first=warmup, paced=True)


def delivery(labels, trace, log, *, temporal, npu, count, warmup, overlap=False):
    """Audit paced delivery, including fallbacks. Never use this to qualify pixels."""
    if not labels or not 2 <= warmup < count or (overlap and not npu):
        raise ValueError("invalid delivery window or route")
    repeated = [labels[i % len(labels)] for i in range(count)]
    # Only the delayed worker can miss a correction. Still check the
    # displayed source, lock and phase on each of those frames.
    misses = []
    result = _check(repeated, trace, log, temporal, npu, warmup, True, misses if npu else None)
    lines = log.splitlines()
    handoffs = records(log, "overlap", 3, count if overlap else 0)
    timelines = [line for line in lines if line.startswith("timeline ")]
    if overlap:
        prior = 0
        for i, issued, handed in handoffs:
            if not 0 <= handed <= issued - prior <= 1:
                raise ValueError(f"invalid timeline signal at {i}")
            prior = issued
        if not prior or timelines != [f"timeline {prior} failed 0"]:
            raise ValueError("missing timeline confirmation or failed wait")
        result["signals"] = prior - handoffs[warmup - 1][1]
        result["early"] = sum(row[2] for row in handoffs[warmup:])
    elif timelines:
        raise ValueError("unexpected timeline")
    # These are submission counts. No images are scored in a pacing run.
    del result["scored"]
    result.update(matched=count - warmup - len(misses), misses=misses)
    return result


def audit(folder, capture, trace, log, temporal, npu, tail, first, pixels):
    labels = [line.split() for line in (folder / "labels.txt").read_text().splitlines()]
    if any(len(row) != 4 or int(row[0]) != i for i, row in enumerate(labels)):
        raise ValueError("invalid source labels")
    if any(bool(float(row[2]) or float(row[3])) != temporal for row in labels):
        raise ValueError("wrong input sampling pattern")
    checks = check([int(row[1]) for row in labels], trace, log, temporal=temporal, npu=npu, first=first)
    skip = 0 if tail else first - 1 + checks["offset"]
    if capture.stat().st_size != (skip + checks["verified"]) * pixels * 4:
        raise ValueError("incomplete output or missing drain")
    return checks, len(labels), skip


def steady(folder, capture, trace, log, *, size, npu, tail=False, first=14, output=(1920, 1080)):
    """Live replay cycles a single RGBA source. Even one changing channel is a failure."""
    if min(*size, *output) <= 0 or (folder / "in.rgba").stat().st_size != 4 * size[0] * size[1]:
        raise ValueError("expected exactly one input frame")
    pixels = output[0] * output[1]
    checks, n, skip = audit(folder, capture, trace, log, False, npu, tail, first, pixels)
    with capture.open("rb") as src:
        src.seek(skip * pixels * 4)
        reference = src.read(pixels * 4)
        for frame in range(first, n):
            data = src.read(pixels * 4)
            if data != reference:
                index = next(i for i, (a, b) in enumerate(zip(reference, data)) if a != b)
                y, x = divmod(index // 4, output[0])
                raise ValueError(f"static image changed on source {frame} at ({x}, {y}) channel {index % 4}")
    return dict(checks=checks, frame_sha256=hashlib.sha256(reference).hexdigest())


def score(folder, capture, trace, log, scorer, *, temporal, npu, tail=False, first=14):
    pixels = 1920 * 1080
    checks, n, skip = audit(folder, capture, trace, log, temporal, npu, tail, first, pixels)
    files = planes(folder, n * pixels)
    digest = hashlib.sha256()
    with tempfile.TemporaryDirectory() as work:
        aligned = Path(work) / "display.rgba"
        with capture.open("rb") as src, aligned.open("wb") as dest:
            src.seek(skip * pixels * 4)
            dest.seek((first - 1) * pixels * 4)
            for chunk in iter(lambda: src.read(1 << 20), b""):
                digest.update(chunk)
                dest.write(chunk)
        result = json.loads(subprocess.check_output([scorer, folder, aligned, f"first={first}"]))
    checked(files, result)
    if result["all"]["share"] != pixels * checks["scored"]:
        raise ValueError("incomplete scored output")
    return dict(checks=checks, sha256=digest.hexdigest(), scores=result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("folder", "capture", "stdout", "stderr"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("scorer", type=Path, nargs="?")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--temporal", action="store_true")
    modes.add_argument("--steady", nargs=2, type=int, metavar=("W", "H"),
                       help="verify repeated single-frame output from one W by H input instead of scoring")
    parser.add_argument("--npu", action="store_true")
    parser.add_argument("--tail", action="store_true", help="only frames 13 through the last source were pulled")
    args = parser.parse_args()
    if bool(args.steady) == bool(args.scorer):
        parser.error("supply either the scorer or --steady W H")
    files = args.folder, args.capture, args.stdout.read_text(), args.stderr.read_text()
    if args.steady:
        result = steady(*files, size=args.steady, npu=args.npu, tail=args.tail)
    else:
        result = score(*files, args.scorer, temporal=args.temporal, npu=args.npu, tail=args.tail)
    print(json.dumps(result, indent=2))
