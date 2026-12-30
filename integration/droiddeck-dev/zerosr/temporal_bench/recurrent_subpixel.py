"""Measure display residuals under fractional pans at 720p to 1080p."""

import argparse
import hashlib
import json
import tempfile
from pathlib import Path

import natural_motion as pan
import numpy as np

# One different validation sheet per trajectory. Both footprints use the
# same sheet and velocity. All motions are integral over four arrivals.
VELOCITIES = ((0.5, 0), (-0.75, 0), (1.25, 0), (0, -0.75), (1.25, -0.5), (-1.5, 0))
# Three other mosaics and new velocities for the frozen Crest comparison.
ADDITIONAL = ((0.75, -0.25), (-1.25, 0), (0, 0.5))
ALL_VELOCITIES = VELOCITIES + ADDITIONAL


def positions(velocity):
    step = np.asarray(velocity, float)
    if (
        step.shape != (2,)
        or not np.isfinite(step).all()
        or not np.all(4 * step == np.rint(4 * step))
    ):
        raise ValueError("expected quarter-pixel steps")
    return np.maximum(0, np.arange(pan.FRAMES) - pan.STATIC + 1)[:, None] * step


def tiles(frame, offset):
    x, y = offset
    if abs(y) > pan.TOP or abs(x) > pan.LEFT:
        raise ValueError("crop outside the sheet")
    return pan.patches(np.roll(frame, -y, axis=0), x)


def reference(sheet, xy):
    return np.stack(
        [
            tiles(pan.sample(sheet, 2, 2, 2 * x, 2 * y), off)
            for (x, y), off in zip(xy, np.floor(xy).astype(int), strict=True)
        ]
    ).astype("f4")


def adjacent(error, xy):
    # Each integer part has already been removed by tiles(). Interpolate
    # within a single tile, then discard the outer EDGE pixels in score().
    def shift(z, axis, d):
        n = int(np.floor(d))
        return np.roll(z, n, axis) * (1 - (d - n)) + np.roll(z, n + 1, axis) * (d - n)

    offsets = np.diff(xy - np.floor(xy), axis=0)
    if len(error) != len(xy):
        raise ValueError("mismatched trajectory")
    return np.stack(
        [
            b - shift(shift(a, -1, x), -2, y)
            for a, b, (x, y) in zip(error[:-1], error[1:], offsets, strict=True)
        ]
    )


def score(path, target, xy, *, resolution=pan.OUTPUT, extract=tiles):
    images = np.memmap(path, "u1", "r", shape=(pan.FRAMES, *reversed(resolution), 4))
    drawn = np.stack(
        [
            extract(
                frame[..., :3].astype("f4") @ np.array([0.25, 0.5, 0.25], "f4"), off
            )
            for frame, off in zip(
                images[pan.STATIC :], np.floor(xy).astype(int), strict=True
            )
        ]
    )
    if not np.array_equal(np.mod(xy[4:], 1), np.mod(xy[:-4], 1)):
        raise ValueError("cycle is not aligned")
    error = drawn - target
    detail = pan.fine(target)

    def mean(z):
        return z.mean(axis=tuple(range(1, z.ndim)), dtype="f8").tolist()

    return [
        mean(pan.interior(z) ** 2)
        for z in (error, adjacent(error, xy), error[4:] - error[:-4])
    ] + [mean(pan.fine(error) ** 2), mean(detail * pan.fine(drawn)), mean(detail**2)]


def replay(bank, worker, exe, route, index, covered, output):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    if index not in range(len(ALL_VELOCITIES)):
        raise ValueError("unknown trajectory")
    sheet = pan.source(pan.load_validation(bank), index)
    step = ALL_VELOCITIES[index]
    motion = positions(step)
    xy = motion[pan.STATIC :]
    target = reference(sheet, xy)
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        inputs = pan.paint(
            sheet, index, 3, covered, True, path, worker, trajectory=motion
        )
        phase = pan.run(exe, path, 3, True, route)
        result = {
            "inputs": inputs,
            "source": hashlib.sha256(sheet).hexdigest(),
            "truth": hashlib.sha256(target.tobytes()).hexdigest(),
            "step": step,
            "phase": phase,
            "metrics": score(path / "output", target, xy),
            "picture": pan.digest(path / "output"),
            "exe": pan.digest(exe),
        }
    with output.open("x") as stream:
        json.dump(result, stream, allow_nan=False)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "exe", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--route", choices=("full", "gpu", "worker"), required=True)
    p.add_argument(
        "--sheet", type=int, choices=range(len(ALL_VELOCITIES)), required=True
    )
    p.add_argument("--covered", action="store_true")
    a = p.parse_args()
    replay(a.bank, a.worker, a.exe, a.route, a.sheet, a.covered, a.output)
