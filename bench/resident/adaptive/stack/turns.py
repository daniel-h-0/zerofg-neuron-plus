"""Measure camera handoff coverage on the 720p ZeroSR rotation fixtures.

The host pair profiler gets only consecutive real endpoints. It verifies
the submitted record against canonical and differently scheduled estimates.
The independent ray projection is available only to the scorer.
"""
import argparse
import csv
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import numpy as np

if __package__:
    from . import pair
else:
    import pair


def routes(fixture, changing=False):
    for name in ("diagonal", "wide", "horizontal", "rolling"):
        cases = fixture.TURNS if name == "horizontal" else getattr(fixture, name.upper())
        for index, pose in enumerate(cases):
            yield name, index, tuple(pose) + (0,) * (4 - len(pose))

    if changing:
        for index, path in enumerate(fixture.changing_turns()):
            yield "changing", index, path


def reference_pair(fixture, name, pose, step):
    """Return the CSV geometry and score this real pair with its own rotation."""
    if name == "changing":
        shift, angle, roll = pose.steps[step]
        # Keep the fixture's geometry(shift, curve) convention. With
        # zero displacement it stores the focal length directly.
        curve = shift * ((pair.W / 2) / pose.focal) ** 2 if shift else pose.focal
        return (shift, curve, angle, roll), fixture.expected_motion(pose, 0, pair=step)
    shift, curve, angle, roll = pose
    return pose, fixture.expected_motion((shift, curve), angle, roll=roll)


def measure(record, ids, expected, visible):
    flags = pair.validate(record, ids)
    if not flags & 1:
        return flags, 0, "", "", ""
    camera = np.frombuffer(record, "<i2", offset=32).reshape(23, 40, 4)[:, :, 2:]
    if not visible.any():
        return flags, 0, "", "", ""
    error = np.linalg.norm(camera[visible] / 16.0 - expected[visible], axis=1)
    if not np.isfinite(error).all():
        raise ValueError("invalid reference ray")
    return flags, len(error), np.median(error), np.percentile(error, 95), int((error > 4).sum())


def chronological(records):
    """Combine six independently checked pairs, updating only the sequence number."""
    if len(records) != 6:
        raise ValueError("need six pairs")
    data = bytearray()
    for index, record in enumerate(records, 1):
        data.extend(record[:12])
        data.extend(struct.pack("<I", index))
        data.extend(record[16:])
    return data


def score(fixture, tool, modes, selected, output, work, save=None, changing=False):
    writer = csv.writer(output, lineterminator="\n")
    writer.writerow(("set", "case", "shift", "curve", "angle", "roll", "pair", "mode",
                     "factor", "flags", "sites", "median", "p95", "over4", "sha_a", "sha_b",
                     "record_sha"))
    path, key, dest = (work / name for name in ("endpoints", "ids", "record"))
    for name, index, pose in routes(fixture, changing):
        if selected and (name, index) not in selected:
            continue
        turn, angle, roll = (pose, 0, 0) if name == "changing" else (pose[:2], pose[2], pose[3])
        frames = fixture.render(turn, True, degrees=angle, roll=roll)
        if frames.shape != (7, pair.H, pair.W, 4) or frames.dtype != np.uint8:
            raise ValueError("wrong real input geometry")
        records = {mode: [] for mode in modes}
        first = frames[0].tobytes()
        left, sha = pair.checksum(first), pair.sha(first)
        for seq in range(1, len(frames)):
            geometry, (expected, visible) = reference_pair(fixture, name, pose, seq - 1)
            second = frames[seq].tobytes()
            right, next_sha = pair.checksum(second), pair.sha(second)
            with path.open("wb") as raw:
                raw.write(first)
                raw.write(second)
            factor = 2 + (seq - 1) % 3
            for mode in modes:
                key.unlink(missing_ok=True)
                dest.unlink(missing_ok=True)
                subprocess.run([tool, path, key, dest, str(factor), str(mode), "2"],
                               stdout=subprocess.DEVNULL, check=True)
                if key.read_bytes() != struct.pack("<2I", left, right):
                    raise ValueError("producer read the wrong input")
                record = dest.read_bytes()
                fields = measure(record, (left, right), expected, visible)
                if save is not None:
                    records[mode].append(record)
                writer.writerow((name, index, *geometry, seq, mode, factor, *fields,
                                 sha, next_sha, pair.sha(record)))
            first, left, sha = second, right, next_sha
        if save is not None:
            target = fixture.render(turn, True, degrees=angle, roll=roll, reference=True)
            if target.shape != (7, 1080, 1920, 1) or target.dtype != np.uint8:
                raise ValueError("wrong reference geometry")
            save.mkdir()
            (save / "input.rgba").write_bytes(frames.tobytes())
            (save / "ref.y").write_bytes(target[:, :, :, 0].tobytes())
            for mode in modes:
                (save / f"m{mode}.bin").write_bytes(chronological(records[mode]))
        output.flush()
        print(name, index, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tool", type=Path, help="host build of profile.cpp")
    parser.add_argument("out", type=Path, help="new CSV file")
    parser.add_argument("--modes", nargs="+", type=int, default=(63, 64))
    parser.add_argument("--case", nargs=2, action="append", metavar=("SET", "INDEX"),
                        help="one zero-based case, repeat to add more, default all")
    parser.add_argument("--changing", action="store_true",
                        help="include trajectories with acceleration, braking and reversal")
    parser.add_argument("--save", type=Path, help="save one case for the ZeroSR replay in a new directory")
    args = parser.parse_args()
    if min(args.modes) < 61 or len(set(args.modes)) != len(args.modes):
        parser.error("use distinct modes starting at 61")
    sibling = Path(__file__).resolve().parents[5] / "ZeroSR"
    root = Path(os.environ.get("ZEROSR", sibling)).resolve()
    fixture = root / "tools" / "diagnostics" / "stack_check.py"
    if not fixture.is_file():
        parser.error("set ZEROSR to a ZeroSR checkout with tools/diagnostics/stack_check.py")
    sys.path.insert(0, str(fixture.parent))
    import stack_check
    try:
        selected = {(name, int(index)) for name, index in args.case or ()}
    except ValueError:
        parser.error("case index must be an integer")
    changing = args.changing or any(name == "changing" for name, _ in selected)
    if selected - {(name, i) for name, i, _ in routes(stack_check, changing)}:
        parser.error("unknown case")
    if args.save and (len(selected) != 1 or args.save.exists() or args.save == args.out):
        parser.error("--save needs exactly one case and a new directory")
    with tempfile.TemporaryDirectory() as scratch, args.out.open("x", newline="") as output:
        score(stack_check, args.tool.resolve(), args.modes, selected, output, Path(scratch), args.save, changing)


if __name__ == "__main__":
    main()
