"""Prepare or score a native 720p RGSS4 camera burst on the host.

This consumes an existing burst directory. It never contacts the device.
Provide the complete 1920 x 1080 RGBA8 replay and its stdout and stderr to score it.
"""

import argparse
import hashlib
import json
from pathlib import Path

import camera_samples as camera
import numpy as np
import readback


def ledger(text):
    """Check the offsets as used on capture, before renumbering for replay."""
    lines = text.splitlines()
    if not lines or not lines[0].startswith("# 1280x720:") or len(lines) < 33:
        raise ValueError("expected at least 32 consecutive 720p pictures")
    rows = [line.split() for line in lines[1:]]
    if any(len(row) != 7 for row in rows):
        raise ValueError("invalid burst ledger")
    frame = int(rows[0][0])
    phase = int(rows[0][1])
    for i, row in enumerate(rows):
        p = (phase + i) % 4
        if int(row[0]) != frame + i or int(row[1]) != p:
            raise ValueError("nonconsecutive frame or phase")
        if tuple(map(float, row[2:4])) != tuple(camera.JITTER[p]):
            raise ValueError("unexpected projection offset")
        if row[4] not in ("0", "1") or row[5] not in ("0", "1", "2", "3"):
            raise ValueError("invalid capture state")
    return rows, phase


def validate_trace(text, labels, temporal):
    rows = [line.split() for line in text.splitlines()]
    if [r[:2] for r in rows] != [r.split()[:2] for r in labels.splitlines()]:
        raise ValueError("missing or reordered replay frame")
    for i, row in enumerate(rows):
        lock = max(0, i - 6) if temporal else 0
        if len(row) != (8 if lock else 5) or int(row[3]) != lock:
            raise ValueError("unexpected temporal lock")
        if lock and readback.rotation(row):
            raise ValueError("replay changed phase")


def digest(value):
    return hashlib.sha256(value.tobytes()).hexdigest()


def validate_dispatch(log, route, temporal):
    n = camera.INTERVAL - 1
    lines = log.splitlines()
    expected = n if route != "stock" else 0
    count = [s for s in lines if s.startswith("Grid dispatches or matched responses:")]
    if count != [f"Grid dispatches or matched responses: {expected}"] or (not expected and temporal):
        raise ValueError("wrong number of corrections or invalid stock mode")
    worker = [s for s in lines if s.startswith("Replayed ")]
    required = (
        []
        if route in ("gpu", "stock")
        else [f"Replayed {n} aligned {route} frames. Timings exclude inference."]
    )
    if worker != required:
        raise ValueError("unexpected worker or unaligned replies")


def select(folder, size):
    rows, phase = ledger((folder / "burst.txt").read_text())
    source = folder / "in.rgba"
    if source.stat().st_size != len(rows) * 1280 * 720 * 4:
        raise ValueError("wrong number of 720p source pixels")
    values = np.memmap(source, "u1", "r").reshape(len(rows), 720, 1280, 4)
    start, mask = camera.window(camera.observations(values), phase)
    clip = values[start : start + camera.INTERVAL]
    if len({row[5] for row in rows[start : start + camera.INTERVAL]}) != 1:
        raise ValueError("capture rotation changed in the selected window")
    batch, raw, origin, sites = camera.prepare(clip, size, phase)
    x, y = origin[0] + camera.FIELD[0], origin[1] + camera.FIELD[1]
    held = clip[-1, y : y + size[1], x : x + size[0]]
    info = {
        "at": start,
        "tiles": int(mask.sum()),
        "mask": digest(mask),
        "phase": phase,
        "source": digest(batch),
        "held": digest(held),
    }
    return info, batch, raw, origin, sites


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="directory with burst.txt and in.rgba")
    parser.add_argument("--size", choices=[f"{w}x{h}" for w, h in camera.SIZES], default="1280x720")
    parser.add_argument("--temporal", action="store_true")
    parser.add_argument("--surfaces", action="store_true",
                        help="measure low-texture and phase-biased areas of the same eight outputs")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--prepare", type=Path, help="create a fresh replay input directory")
    group.add_argument("--score", nargs=3, type=Path, metavar=("RGBA", "TRACE", "LOG"))
    parser.add_argument("--route", choices=("gpu", "stock", "knot", "residual", "feature"), default="gpu")
    args = parser.parse_args()
    if args.surfaces and not args.score:
        parser.error("--surfaces requires --score")
    size = tuple(map(int, args.size.split("x")))
    info, batch, raw, origin, sites = select(args.archive, size)
    labels = camera.replay_labels(info["phase"], args.temporal)
    if args.prepare:
        args.prepare.mkdir()
        batch.tofile(args.prepare / "in.rgba")
        (args.prepare / "labels.txt").write_text(labels)
    else:
        output, trace, log = args.score
        validate_trace(trace.read_text(), labels, args.temporal)
        validate_dispatch(log.read_text(), args.route, args.temporal)
        if output.stat().st_size != len(batch) * 1920 * 1080 * 4:
            raise ValueError("expected a 1080p RGBA8 output for every source")
        frames = np.memmap(output, "u1", "r").reshape(len(batch), 1080, 1920, 4)
        shown = (camera.luma(v) for v in frames[camera.FIRST :])
        info["scores"] = camera.measure(
            shown, raw, camera.FIRST, size, origin, sites, info["phase"], args.temporal
        )
        if args.surfaces:
            import surface_tiles as tiles

            last = batch[camera.FIRST:]
            fields = tiles.projection(camera.luma(last), (info["phase"] + camera.FIRST) % 4)
            groups = tiles.screens(fields)
            info["surfaces"] = {
                "source": digest(last),
                "mask": digest(groups),
                "groups": tiles.GROUPS,
                "columns": ["count", *tiles.FIELDS],
                "totals": tiles.measure(frames[camera.FIRST:], groups, size),
            }
        with output.open("rb") as reader:
            info["output"] = hashlib.file_digest(reader, "sha256").hexdigest()
    print(json.dumps(info, allow_nan=False, indent=2))


if __name__ == "__main__":
    main()
