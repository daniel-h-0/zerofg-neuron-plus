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


def grid_error(y, target):
    """Measure coherent 3×3 error on flat target blocks, in 8-bit luma codes.

    A 3:2 sampling grid repeats after three output pixels. Work separately
    in each moving tile and frame so shifts cannot cancel across tiles.
    """
    if y.shape != target.shape or y.ndim != 4 or any(v % 3 for v in y.shape[-2:]):
        raise ValueError("expected matching frame and tile arrays with full blocks")
    height, width = y.shape[-2:]

    def blocks(frame):
        return frame.astype("f4").reshape(len(frame), height // 3, 3, width // 3, 3)

    values = []
    for frame, truth in zip(y, target, strict=True):
        t = blocks(truth)
        flat = np.ptp(t, axis=(2, 4)) <= 3.0
        count = flat.sum(axis=(1, 2))
        keep = count >= 32
        delta = blocks(frame) - t
        cells = np.where(flat[:, :, None, :, None], delta, 0.0).sum(
            axis=(1, 3), dtype="f8"
        )
        cells = cells[keep] / count[keep, None, None]
        cells -= cells.mean(axis=(1, 2), keepdims=True)
        values.extend(np.sqrt(np.mean(cells**2, axis=(1, 2))))
    if not values or not np.isfinite(values).all():
        raise ValueError("no finite flat tiles")
    return len(values), [
        float(np.sqrt(np.mean(np.square(values)))),
        float(np.percentile(values, 95)),
    ]


def replay(bank, worker, finch, wren, smooth):
    pins = results.programs()
    for name, path in (
        ("worker", worker),
        ("finch", finch),
        ("wren", wren),
        ("smooth", smooth),
    ):
        results.require(pan.digest(path) == pins[name])
    raw = results.read(results.RECORD)
    data = results.verify(raw)
    replay_rows(
        bank,
        worker,
        {"finch": finch, "wren": wren, "smooth": smooth},
        results.directions(data),
        raw["smooth"]["grain"],
    )


def replay_rows(bank, worker, programs, rows, grain):
    imgs = pan.load_validation(bank)
    for row, stats in zip(rows, grain, strict=True):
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
                for name, exe in programs.items():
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
                    if "grid" in stats:
                        count, score = grid_error(
                            pan.interior(y).reshape(ref.shape), ref
                        )
                        results.require(
                            count == stats["tiles"]
                            and np.allclose(
                                score, stats["grid"][key], rtol=0, atol=1e-10
                            )
                        )
                    print(row["step"], coverage, key, n, error)
                    del img


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "finch", "wren", "smooth"):
        parser.add_argument(name, type=Path)
    replay(**vars(parser.parse_args()))
