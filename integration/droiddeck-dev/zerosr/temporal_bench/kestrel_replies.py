"""Check packet misses separately from lost pictures on a moving scene.

Reuse the exact saved four-phase inputs and integer corrections from a
motion comparison. The replay deliberately supplies a nonmatching source
ID for each unavailable packet. Each input must still display once, in
order, including the drain. This tests fallback, not accelerator latency.
"""

import hashlib
import math
import re
import tempfile
from pathlib import Path

import recurrent_subpixel as sub
import replies

pan = sub.pan
# A single start miss, a missed drain, two bursts, equal coverage in
# alternating and contiguous runs, and complete worker unavailability.
MISSES = {
    "ready": (),
    "start": (20,),
    "last": (31,),
    "split": (20, 21, 25, 26),
    "half": tuple(range(20, 32, 2)),
    "block": tuple(range(20, 26)),
    "offline": tuple(range(32)),
}


def pattern(case):
    if case not in MISSES:
        raise ValueError("unknown correction schedule")
    return "".join("0" if i in MISSES[case] else "1" for i in range(pan.FRAMES))


def check_frames(case, current, ready):
    if not len(current) == len(ready) == pan.FRAMES:
        raise ValueError("incomplete display sequence")
    first = min(MISSES[case], default=pan.FRAMES)
    if current[:first] != ready[:first]:
        raise ValueError("display changed before missing packet")
    if first < pan.FRAMES and current[first] == ready[first]:
        raise ValueError("missing packet did not exercise fallback")


def replay(exe: Path, folder: Path, case, size):
    hits = pattern(case)
    labels = (folder / "labels").read_text().splitlines()
    if len(labels) != pan.FRAMES:
        raise ValueError("unexpected ledger length")
    out = folder / "output"
    out.unlink(missing_ok=True)
    w, h = size
    u, v = pan.OUTPUT
    cmd = [
        exe.resolve(),
        folder / "input",
        folder / "labels",
        out,
        f"size={w}x{h}",
        f"out={u}x{v}",
        "sharp=0.20",
        "temporal=1",
        f"acc_knots={folder / 'replies'}",
        f"replies={hits}",
    ]
    result = pan.qualify.run(cmd, folder)
    replies.validate(result.stdout, result.stderr, labels, out, hits, u * v, True)
    digests = list(replies.pictures(out, pan.FRAMES, u * v * 4))
    return digests, "".join(
        str(pan.readback.rotation(line.split()))
        for line in result.stdout.splitlines()[7:]
    )


def verify(result, score):
    """Check the shape, first differing picture and matched motion reference."""
    if set(result) != set(MISSES):
        raise ValueError("incomplete correction schedules")
    if score["phase"] != "0" * (pan.FRAMES - 7):
        raise ValueError("control has phase errors")
    ready = result["ready"]
    if ready["metrics"] != score["metrics"]:
        raise ValueError("changed on-time motion score")
    seen = {}
    for name, item in result.items():
        if (
            set(item) != {"phase", "frames", "metrics"}
            or item["phase"] != score["phase"]
        ):
            raise ValueError("incorrect correction trace")
        frames = item["frames"]
        if not isinstance(frames, list) or any(
            not isinstance(x, str) or not re.fullmatch(r"[0-9a-f]{64}", x)
            for x in frames
        ):
            raise ValueError("invalid frame digests")
        check_frames(name, frames, ready["frames"])
        metrics = item["metrics"]
        if not isinstance(metrics, list) or len(metrics) != 6:
            raise ValueError("missing motion metrics")
        for i, (arr, n) in enumerate(
            zip(metrics, (12, 11, 8, 12, 12, 12), strict=True)
        ):
            if (
                not isinstance(arr, list)
                or len(arr) != n
                or any(
                    type(x) is not float or not math.isfinite(x) or (x < 0 and i != 4)
                    for x in arr
                )
            ):
                raise ValueError("invalid motion error")
        if (
            metrics[-1] != score["metrics"][-1]
            or seen.setdefault(tuple(frames), metrics) != metrics
        ):
            raise ValueError("changed target or inconsistent motion score")
        first = min(MISSES[name], default=pan.FRAMES)
        for a, b, delay in zip(
            metrics, score["metrics"], (0, 1, 4, 0, 0, 0), strict=True
        ):
            before = max(0, first - pan.STATIC - delay)
            if a[:before] != b[:before]:
                raise ValueError("changed score before missing packet")


def measure(program, folder, size, score, target, xy):
    """One previously scored pan. Keep per-frame hashes to verify the prefix."""
    result = {}
    for name in MISSES:
        frames, phase = replay(program, folder, name, size)
        if name == "ready":
            ready = frames
            if (
                pan.digest(folder / "output") != score["picture"]
                or phase != score["phase"]
            ):
                raise ValueError("on-time replay differs from the motion control")
        check_frames(name, frames, ready)
        result[name] = {
            "phase": phase,
            "frames": [x.hex() for x in frames],
            "metrics": sub.score(folder / "output", target, xy),
        }
    verify(result, score)
    return result


def run(images, worker, row, programs):
    index, covered = row["case"]
    sheet = pan.source(images, index)
    traj = sub.positions(row["step"])
    xy = traj[pan.STATIC :]
    target = sub.reference(sheet, xy)
    if hashlib.sha256(target.tobytes()).hexdigest() != row["truth"]:
        raise ValueError("altered motion target")
    with tempfile.TemporaryDirectory() as name:
        path = Path(name)
        hashes = pan.paint(
            sheet,
            index,
            3,
            covered,
            True,
            path,
            worker,
            trajectory=traj,
            input_size=row.get("size"),
        )
        if hashes != row["inputs"]:
            raise ValueError("altered motion inputs")
        return {
            label: measure(
                exe,
                path,
                row.get("size", [1280, 720]),
                row["results"][label],
                target,
                xy,
            )
            for label, exe in programs.items()
        }
