"""Test the actual compositor on slopes with an analytic reference.

A plane stays a plane after a symmetric source footprint. The single-frame
source is exactly representable. Jitter also has an exact subset. Score only
the interiors, never clipped source samples or the seams between planes.
"""

import argparse
import hashlib
import json
import subprocess
import tempfile
from pathlib import Path

import numpy as np
from ratio import check_replay
from readback import rotation
from real import JITTER

OUTPUT = (1920, 1080)
SPECIALISTS = ((960, 540), (1280, 720))
SIZES = SPECIALISTS + (
    (641, 361),
    (1119, 629),
    (1479, 832),
    (1728, 972),
    (1919, 1079),
    (960, 720),
)
STEPS = (0, 2, 4, 6, 8, 10, 12)
FRAMES, SCORED = 24, 8
PANELS = ("scene", "fixed", "fade", "drift", "pulse", "weak")
MODES = ("single", "jitter", "hud")


def directions():
    axes = np.array([(2, 0), (0, 2), (2, 2), (2, -2), (2, 1), (1, 2), (2, -1), (1, -2)])
    return np.concatenate([np.r_[axes, -axes] * (m // 2) for m in STEPS])


def exact(slopes):
    """All four projection offsets displace the input by whole luma levels."""
    return ((slopes @ np.array(JITTER).T) % 1 == 0).all(axis=1)


def lighting(i):
    return (
        0,
        0,
        i // 2 - 6,
        round(2 * np.sin(i * (2 * np.pi / 4.53))),
        (0, -2, 1, -1)[i % 4],
        (0, -1, 0, 1)[i % 4],
    )


def draw(size, mode):
    w, h = size
    rgb = np.full((h, w, 4), 255, np.uint8)
    hud = mode == "hud"
    pitch = 24 if hud else 32
    x, y = np.arange(w)[None, :], np.arange(h)[:, None]
    px, py = pitch * 16, pitch * len(STEPS)
    if w < px * (2 if hud else 1) or h < py * (3 if hud else 1):
        raise ValueError("chart outside input")
    u, v = (x[:, :px], y[:py]) if hud else (x, y)
    index = np.minimum(v // pitch, len(STEPS) - 1) * 16 + (u // pitch) % 16
    axes = directions()[index]
    a, b = axes[..., 0], axes[..., 1]
    level = 128 + a * (u % pitch - pitch // 2) + b * (v % pitch - pitch // 2)
    for i in range(1 if mode == "single" else FRAMES):
        jx, jy = (0.0, 0.0) if mode == "single" else JITTER[i % 4]
        slope = level - (a * jx + b * jy)
        if hud:
            # A moving projection outside the six panels. Five panels
            # are composited after the camera, with no spatial jitter.
            base = (
                128
                + 31 * np.cos(0.56 * (x - jx) + 0.19 * (y - jy))
                + 54 * np.sin(0.12 * (x - jx) - 0.421 * (y - jy))
            )
            base += 37 * np.sin(0.08 * (x - jx) + 0.171 * (y - jy))
            for k, offset in enumerate(lighting(i)):
                left, top = (k % 2) * px, (k // 2) * py
                base[top : top + py, left : left + px] = level + offset if k else slope
        else:
            base = slope
        rgb[:, :, :3] = np.rint(base.clip(0, 255)).astype("u1")[..., None]
        yield rgb.copy(), f"{i} {i % 4} {jx} {jy}\n"


def regions(size, mode):
    """Return pixel addresses and analytic levels for each reporting region."""
    pitch = 24 if mode == "hud" else 32
    axes = directions()
    integral = exact(axes)

    def coordinates(axis, n):
        p = (
            (np.arange(OUTPUT[axis]) + 0.5) * (size[axis] / OUTPUT[axis])
            - 0.5
            - pitch * n
        )
        keep = (p >= 5) & (p < pitch - 5)
        return np.flatnonzero(keep), p[keep] - pitch // 2

    for panel in range(6 if mode == "hud" else 1):
        samples = []
        for i, (a, b) in enumerate(axes):
            if a == b == 0 or (mode == "hud" and abs(a) + abs(b) > 20):
                # The steepest diagonals leave no shared interior
                # after the six-level lighting allowance.
                continue
            u, x = coordinates(0, i % 16 + 16 * (panel % 2))
            v, y = coordinates(1, i // 16 + len(STEPS) * (panel // 2))
            target = 128.0 + a * x + b * y[:, None]
            # A five-texel margin covers the gather and its outer taps,
            # the phase offset, and the adjacent knot's footprint.
            k = 5 * (abs(a) + abs(b)) + (6 if mode == "hud" else 0)
            good = (target >= k) & (target <= 255 - k)
            row, col = np.nonzero(good)
            if row.size == 0:
                raise ValueError("empty direction")
            samples.append(
                (
                    v[row] * OUTPUT[0] + u[col],
                    target[good],
                    np.full(len(row), integral[i]),
                )
            )
        addr, truth, whole = map(np.concatenate, zip(*samples))
        if mode == "hud":
            change = np.array(
                [lighting(i)[panel] for i in range(FRAMES - SCORED, FRAMES)]
            )
            yield PANELS[panel], addr, truth + change[:, None]
        else:
            yield "all", addr, truth
            if mode == "jitter":
                yield "exact", addr[whole], truth[whole]


def measure(raw, addr, target):
    # Quarter red, half green and quarter blue, as in the accumulator.
    rgb = raw.reshape(len(raw), -1, 4)[:, addr, :3].astype("f8")
    error = 0.25 * (rgb[..., 0] + rgb[..., 2]) + 0.5 * rgb[..., 1] - target
    mag = np.abs(error)

    def rms(x):
        return float(np.sqrt(np.mean(x * x)))

    values = [rms(error), float(mag.max())]
    if len(raw) == 1:
        values += [int((mag > 0.500001).sum()), rms(np.maximum(mag - 0.500001, 0))]
    else:
        values += [rms(np.diff(error, axis=0)), rms(error - error.mean(axis=0))]
    return [len(addr), *(round(v, 7) for v in values)]


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def job(size, mode, worker, folder):
    w, h = size
    count = 1 if mode == "single" else FRAMES
    with (
        (folder / "input").open("wb") as stream,
        (folder / "mono").open("wb") as mono,
        (folder / "labels").open("w") as text,
    ):
        for row, line in draw(size, mode):
            row.tofile(stream)
            row[..., 0].tofile(mono)
            text.write(line)
    with (
        (folder / "mono").open("rb") as mono,
        (folder / "response").open("wb") as reply,
    ):
        subprocess.run(
            [worker, str(w), str(h), "1920", "1080", "0"],
            stdin=mono,
            stdout=reply,
            check=True,
        )
    if (folder / "response").stat().st_size != 4 * w * h * count:
        raise ValueError("incomplete reference replies")
    with (folder / "zero").open("wb") as sink:
        neutral = bytes([128]) * (4 * w * h)
        for _ in range(count):
            sink.write(neutral)
    return {k: digest(folder / k) for k in ("input", "labels", "response")}


def check(trace, labels, errors, arm, temporal, count):
    rows = [s.split() for s in trace.splitlines()]
    if [r[:2] for r in rows] != [r.split()[:2] for r in labels.splitlines()] or len(
        rows
    ) != count:
        raise ValueError("changed source order")
    if f"Grid dispatches or matched responses: {count}" not in errors.splitlines():
        raise ValueError("incomplete correction coverage")
    if (
        arm in ("worker", "zero")
        and f"Replayed {count} aligned knot frames. Timings exclude inference."
        not in errors.splitlines()
    ):
        raise ValueError("response alignment")
    return "".join(str(rotation(row)) for row in rows[7:]) if temporal else ""


def replay(exe, arm, size, mode, folder, panels, *, history=False, post=False):
    w, h = size
    temporal = mode != "single"
    count = FRAMES if temporal else 1
    method = {
        "gpu": "grid=any",
        "full": "grid=full",
        "zero": "knots=zero",
        "worker": "knots=response",
    }[arm]
    if temporal and arm in ("worker", "zero"):
        method = "acc_" + method
    output = folder / "output"
    output.unlink(missing_ok=True)
    args = [
        exe,
        "input",
        "labels",
        "output",
        f"size={w}x{h}",
        "out=1920x1080",
        f"temporal={int(temporal)}",
        "sharp=0.20" if arm == "full" or temporal else "sharp=0",
        method,
    ]
    buffer = folder / "history"
    if post:
        args.append("post_motion=1")
    if history:
        if not temporal:
            raise ValueError("history requires a temporal replay")
        buffer.unlink(missing_ok=True)
        args.append("history=history")
    r = subprocess.run(args, cwd=folder, check=True, capture_output=True, text=True)
    votes = check(
        r.stdout, (folder / "labels").read_text(), r.stderr, arm, temporal, count
    )
    if check_replay(count, temporal, output, 1920 * 1080, r.stdout) != (
        count - 7 if temporal else 0
    ):
        raise ValueError("lock interval")
    raw = np.memmap(output, "u1", "r").reshape(count, 1080, 1920, 4)[-SCORED:]
    saved = {}
    if post:
        counts = [line.partition("=")[2] for line in r.stderr.splitlines()
                  if line.startswith("post_motion_sources=")]
        if len(counts) != 1 or not counts[0].isdecimal():
            raise ValueError("missing or repeated post count")
        saved["post"] = int(counts[0])
        # The first three locked inputs populate the four-phase ring.
        if saved["post"] != max(0, len(votes) - 3):
            raise ValueError(f"post count {counts[0]} vs {len(votes)} locked frames")
    if history:
        if buffer.stat().st_size != len(votes) * 1920 * 1080 * 4:
            raise ValueError("wrong number of history images")
        saved["history"] = digest(buffer)
    return {
        **saved,
        "output": digest(output),
        "phase": votes,
        "results": {k: measure(raw, ind, truth) for k, ind, truth in panels},
    }


def builds(size):
    if size in SPECIALISTS:
        yield "full", "full"
    for run in ("prior", "current"):
        for arm in ("gpu", "worker", "zero"):
            yield run, arm


def cases():
    for size in SIZES:
        for mode in MODES:
            if mode != "hud" or size in SPECIALISTS:
                yield size, mode


def collect(files):
    runs = {}
    for size, mode in cases():
        key = f"{size[0]}x{size[1]}-{mode}"
        panels = list(regions(size, mode))
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            runs[key] = job(size, mode, files["worker"], directory)
            for run, arm in builds(size):
                # The archived R7 binary cannot save the second attachment.
                # Run a trace-enabled build with those same shaders and
                # require the visible output to match the original as well.
                trace = mode != "single" and run != "full"
                result = replay(
                    files[run],
                    arm,
                    size,
                    mode,
                    directory,
                    panels,
                    history=trace and run == "current",
                )
                if trace and run == "prior":
                    proof = replay(
                        files["control"],
                        arm,
                        size,
                        mode,
                        directory,
                        panels,
                        history=True,
                    )
                    previous = proof.pop("history")
                    if result != proof:
                        raise ValueError(f"{key} {arm} control changed the display")
                    result["history"] = previous
                if (
                    trace
                    and run == "current"
                    and result["history"] != runs[key]["prior-" + arm]["history"]
                ):
                    raise ValueError(f"{key} {arm} history changed")
                runs[key][run + "-" + arm] = result
                print(
                    key,
                    run,
                    arm,
                    next(iter(result["results"].values())),
                    result["phase"],
                    flush=True,
                )
    return {"files": {k: digest(p) for k, p in files.items()}, "runs": runs}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    names = ("full", "prior", "current", "worker", "control")
    for name in names:
        parser.add_argument(name, type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    data = collect({k: getattr(args, k).resolve(strict=True) for k in names})
    with args.output.open("x") as sink:
        json.dump(data, sink, allow_nan=False, separators=(",", ":"))
        sink.write("\n")
