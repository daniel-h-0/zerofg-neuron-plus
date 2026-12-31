"""Measure local high-frequency error on smooth reference pixels, in 8-bit luma."""

import argparse
import hashlib
import tempfile
from pathlib import Path

import numpy as np
import recurrent_subpixel as sub
import wren_results as results

pan = sub.pan


def smooth_error(y, target):
    """Mask by target alone. Use the center and its four direct neighbors."""
    if y.shape != target.shape or min(y.shape[-2:]) < 3:
        raise ValueError("different regions or missing neighbors")

    def cross(a):
        return np.stack(
            [
                a[..., 1:-1, 1:-1],
                a[..., :-2, 1:-1],
                a[..., 2:, 1:-1],
                a[..., 1:-1, :-2],
                a[..., 1:-1, 2:],
            ]
        )

    total = 0.0
    n = 0
    for image, ref in zip(y, target, strict=True):
        t = cross(ref.astype("f4"))
        mask = np.ptp(t, axis=0) <= 3
        delta = cross(image.astype("f4")) - t
        residual = delta[0] - delta[1:].mean(axis=0)
        total += np.square(residual[mask]).sum(dtype="f8")
        n += int(mask.sum())
    if not n or not np.isfinite(total):
        raise ValueError("no finite smooth sample")
    return n, float(np.sqrt(total / n))


def replay(bank, worker, finch, wren, smooth):
    pins = results.programs()
    for name, path in (
        ("worker", worker),
        ("finch", finch),
        ("wren", wren),
        ("smooth", smooth),
    ):
        results.require(pan.digest(path) == pins[name])
    imgs = pan.load_validation(bank)
    raw = results.read(results.RECORD)
    data = results.verify(raw)
    for row, stats in zip(
        results.directions(data), raw["smooth"]["grain"], strict=True
    ):
        case, coverage = row["case"]
        sheet = pan.source(imgs, case)
        trajectory = sub.positions(row["step"])
        xy = trajectory[pan.STATIC :]
        target = sub.reference(sheet, xy)

        results.require(hashlib.sha256(target.tobytes()).hexdigest() == row["truth"])
        ref = pan.interior(target).reshape(12, 192, 60, 72)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            results.require(
                pan.paint(
                    sheet, case, 3, coverage, True, root, worker, trajectory=trajectory
                )
                == row["inputs"]
            )
            for route in ("gpu", "worker"):
                for name, exe in (("finch", finch), ("wren", wren), ("smooth", smooth)):
                    key = name + "_" + route
                    out = root / "output"
                    out.unlink(missing_ok=True)
                    phase = pan.run(exe, root, 3, True, route)
                    record = row["results"][key]
                    results.require(
                        phase == record["phase"]
                        and pan.digest(out) == record["picture"]
                    )
                    img = np.memmap(
                        out, "u1", "r", shape=(pan.FRAMES, *reversed(pan.OUTPUT), 4)
                    )
                    y = np.stack(
                        [
                            sub.tiles(
                                frame[..., :3].astype("f4")
                                @ np.array([0.25, 0.5, 0.25], "f4"),
                                off,
                            )
                            for frame, off in zip(
                                img[pan.STATIC :], np.floor(xy).astype(int), strict=True
                            )
                        ]
                    )
                    n, error = smooth_error(pan.interior(y).reshape(ref.shape), ref)
                    results.require(
                        n == stats["count"] and abs(error - stats["rms"][key]) < 1e-10
                    )
                    print(row["step"], coverage, key, n, error)
                    del img


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "finch", "wren", "smooth"):
        parser.add_argument(name, type=Path)
    replay(**vars(parser.parse_args()))
