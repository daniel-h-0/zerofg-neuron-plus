"""Challenge the four-phase tracker with exact labels and known timing faults.

With no footage, generate a moving analytic background, partial sky and
a small animated window. --footage accepts a size and one directory of
registered, jittered RGBA pictures and their labels. Play each event
through both supplied host binaries with the normal tracker enabled.
The only output is the input digest and the decision strings, in chain
order. No reference image is available to the tracker.
"""

import argparse
import hashlib
import json
import subprocess
import tempfile
from pathlib import Path

import numpy as np
import phase_trace
import slip
from camera_samples import JITTER
from specialist_window import WINDOWS, convert

N = 44
SIZES = ((384, 216), (512, 288), (619, 347))
STYLES = ("full", "horizon", "window")
MOVES = ("walk", "turn", "start", "brake", "wobble", "roll")
CAMERA = ("clean", "repeat", "skip", "skip2", "slip1", "slip2")
FAULTS = (*slip.PICTURES, "slip1", "slip2", "slip3")


def offset(mode, i):
    if mode == "walk":
        return (0.625 * i, 0.25 * i)
    if mode == "turn":
        return (-1.38 * i, 0.07 * i)
    if mode == "start":
        return (max(0, i - 14) * 1.6, -0.36 * i)
    if mode == "brake":
        return (-min(i, 21) * 1.2, min(i, 29) * 0.64)
    if mode == "wobble":
        return (0.79 * i + 1.24 * np.cos(1.35 * i), 0.87 * np.sin(1.35 * i))
    if mode == "roll":
        # Near the projection period. Its acceleration periodically mimics a slip.
        return (0.47 * i + 0.68 * np.cos(1.49 * i), -1.16 * i + 0.64 * np.sin(1.49 * i))
    raise ValueError(mode)


def frames(style, size, move, seed):
    width, height = size
    x = (np.arange(width, dtype=np.float32) + 0.5)[None, :]
    y = (np.arange(height, dtype=np.float32) + 0.5)[:, None]
    base = np.random.default_rng(seed).integers(0, 256, (256, 256), dtype=np.uint8)
    theta = 0.173 * ((seed % 7) + 1)
    for i in range(N):
        dx, dy = offset(move, i)
        jx, jy = JITTER[i % 4]
        u = (x - jx + np.float32(dx)) * (768 / width)
        v = (y - jy + np.float32(dy)) * (432 / height)
        line = u + 0.44 * v
        vein = np.abs((line * 0.035 + 0.41 * np.sin(v * 0.017 + theta)) % 1.0 - 0.5)
        edge = (line * 0.019 + v * 0.01) % 1.0
        points = base[
            ((v + 0.12 * u) * 0.24).astype("i4") & 255,
            ((u - 0.35 * v) * 0.21).astype("i4") & 255,
        ].astype("f4")
        water = (
            90
            + 44 * np.sin(u * 0.091 + 0.24 * v)
            + 24 * np.cos(0.117 * v - 0.4 * u)
            + 0.13 * points
        )
        water += (
            np.clip(4.5 - 170 * vein, 0.0, 1.0) * 74
            + np.clip(4.0 * (edge - 0.6), 0.0, 1.0) * 18
        )
        bank = 45 + 36 * np.sin(0.036 * u) + 0.29 * points
        banks = v - (168 + 23 * np.sin(0.055 * u) + 16 * np.cos(0.019 * u))
        scene = np.where(banks > 0, water, bank)
        if style == "horizon":
            horizon = 170 + 0.13 * v + 0.009 * u
            scene = np.where(banks > -28, scene, horizon)
        elif style == "window":
            sky = 157 + 0.034 * (x * 768 / width) + 0.088 * (y * 432 / height)
            scene = np.where((abs(u - 340) < 143) & (abs(v - 190) < 78), scene, sky)
        elif style != "full":
            raise ValueError(style)
        panel = np.full((height, width, 4), 255, dtype=np.uint8)
        panel[..., :3] = np.clip(
            scene[..., None] + np.array([9.5, 0.5, -8.5], "f4"), 0, 255
        )
        yield panel


def cases():
    for i, size in enumerate(SIZES):
        for j, style in enumerate(STYLES):
            for k, move in enumerate(MOVES):
                yield size, style, move, 93047 + i * 123 + j * 37 + k * 11


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def timeline(count, at, event):
    """Return picture indices, reported labels and actual label corrections."""
    if event not in (*FAULTS, "clean") or not phase_trace.LOCK < at < count:
        raise ValueError("unknown event or late warm-up")
    rows = (
        slip.picture_rows(count, at, event)
        if event in slip.PICTURES
        else list(range(count))
    )
    shift = int(event[-1]) if event.startswith("slip") else 0
    labels = [i + shift if i >= at else i for i in range(len(rows))]
    target = "".join(
        str((frame - label) % 4) for frame, label in zip(rows, labels, strict=True)
    )
    return rows, labels, target[phase_trace.LOCK :]


def decisions(stdout, labels, at):
    for line, index in zip(stdout.splitlines(), labels, strict=True):
        if line.split()[:2] != [str(index), str(index % 4)]:
            raise ValueError("different reported label")
    votes, position = slip.rotations(stdout, len(labels), at)
    if position != at - phase_trace.LOCK:
        raise ValueError("inconsistent warm-up")
    return "".join(map(str, votes))


def exercise(chains, source, ledger, size, dest, count, at, events):
    w, h = size
    lines = ledger.read_text().splitlines()
    if len(lines) != count or any(
        line.split()[:2] != [str(i), str(i % 4)] for i, line in enumerate(lines)
    ):
        raise ValueError("need the original consecutive four-phase ledger")
    ref = np.memmap(source, "u1", "r").reshape(count, h, w, 4)
    votes = {}
    for event in events:
        rows, labels, _ = timeline(count, at, event)
        args = []
        raw = source
        track = ledger
        if event in slip.PICTURES:
            raw = source.parent / "changed.rgba"
            with raw.open("wb") as stream:
                for row in rows:
                    ref[row].tofile(stream)
            track = source.parent / "changed.txt"
            track.write_text("".join(line + "\n" for line in lines[: len(rows)]))
        elif event.startswith("slip"):
            args = [f"slip={at}:{event[-1]}"]
        pair = votes[event] = []
        for chain in chains:
            run = subprocess.run(
                [
                    chain.resolve(),
                    raw,
                    track.resolve(),
                    "/dev/null",
                    f"size={w}x{h}",
                    f"out={dest}",
                    "grid=any",
                    "temporal=1",
                    "sharp=0.20",
                    *args,
                ],
                cwd=source.parent,
                capture_output=True,
                text=True,
                check=True,
            )
            if (
                f"Grid dispatches or matched responses: {len(rows)}"
                not in run.stderr.splitlines()
            ):
                raise ValueError("missing spatial output")
            pair.append(decisions(run.stdout, labels, at))
    return {"source": digest(source), "votes": votes}


def camera(chains, spec):
    size, style, move, seed = spec
    with tempfile.TemporaryDirectory() as tmp:
        raw = Path(tmp) / "source.rgba"
        with raw.open("wb") as dst:
            for frame in frames(style, size, move, seed):
                frame.tofile(dst)
        ledger = Path(tmp) / "labels.txt"
        ledger.write_text(
            "".join(
                f"{i} {i % 4} {JITTER[i % 4, 0]} {JITTER[i % 4, 1]}\n" for i in range(N)
            )
        )
        return exercise(chains, raw, ledger, size, "768x432", N, 15 + seed % 4, CAMERA)


def schedules(count):
    """Reserve early and late fault times as checks on the development setting."""
    return {"stress": 12 + count // 8, "early": 10, "late": count // 2 + 1}


def recording(chains, size, folder, schedule="stress"):
    window = WINDOWS[size]
    with tempfile.TemporaryDirectory() as tmp:
        raw = Path(tmp) / "source.rgba"
        with (folder / "in.rgba").open("rb") as src, raw.open("wb") as dst:
            n = convert(window, src, dst)
        return exercise(
            chains,
            raw,
            folder / "labels.txt",
            window.input_size,
            "1920x1080",
            n,
            schedules(n)[schedule],
            FAULTS,
        )


def key(spec):
    size, style, move, _ = spec
    return f"{size[0]}-{style}-{move}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    choice = parser.add_mutually_exclusive_group()
    choice.add_argument("--camera", choices=[key(s) for s in cases()])
    choice.add_argument("--footage", nargs=2, metavar=("SIZE", "DIRECTORY"))
    parser.add_argument("--schedule", choices=schedules(48), default="stress")
    args = parser.parse_args()
    chains = [args.before, args.after]
    if args.footage:
        result = recording(
            chains, args.footage[0], Path(args.footage[1]), args.schedule
        )
    else:
        result = {
            key(s): camera(chains, s) for s in cases() if args.camera in (None, key(s))
        }
    print(json.dumps({"chains": list(map(digest, chains)), "result": result}))


if __name__ == "__main__":
    main()
