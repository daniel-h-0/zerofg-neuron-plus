"""Hold the luma input fixed and change only the model's requested ratio.

Each score averages the squared change over the entire quadratic cell.
This isolates weight changes, quantization and taper from the scene,
sampling positions, display filter, timing and history.
Sintel © copyright Blender Foundation | www.sintel.org | CC BY 3.0.
"""

import argparse
import hashlib
import json
import subprocess
import os
import sys
from pathlib import Path

import export
import numpy as np

W, H = 1920, 1080
SPLIT = 12
CELL = 22
BORDER = 5
EXTENT = SPLIT * CELL
ANCHORS = ((960, 540), (1280, 720))
STEP = 12
BATCH = 8


def lattice(bank):
    sys.path.insert(
        0, str(os.environ.get("ZEROSR_ROOT", Path(__file__).resolve().parents[5] / "ZeroSR"))
    )
    try:
        from networks import sintel
    finally:
        sys.path.pop(0)
    raw = sintel.load(bank, "val")
    if raw.shape != (1728, 1, 192, 192) or raw.dtype != np.uint8:
        raise ValueError("expected the complete luma validation split")
    # Select 16 crops per sheet. Downsample just once before the sweep.
    center = 96 - CELL
    patch = raw[::STEP, 0, center:-center, center:-center]
    avg = patch.reshape(SPLIT**2, CELL, 2, CELL, 2).mean((2, 4))
    tiles = np.rint(avg).astype("u1").reshape(SPLIT, SPLIT, CELL, CELL)
    return tiles.transpose(0, 2, 1, 3).reshape(EXTENT, EXTENT)


def intervals():
    # Exclude native bypass. At the far end the learned footprint saturates.
    widths = range(W // 4, W + 1)
    heights = range(H // 4, H + 1)
    return {
        "diagonal": [(k, (k * H + W // 2) // W) for k in widths[:-1]],
        "width": [(k, H) for k in widths[:-1]],
        "height": [(W, k) for k in heights[:-1]],
        **{f"height{h}": [(k, h) for k in widths] for _, h in ANCHORS},
        **{f"width{w}": [(w, k) for k in heights] for w, _ in ANCHORS},
    }


def worker(image, exe, sizes, *, sharp=0):
    rows = np.empty((len(sizes), 4), dtype="<u2")
    rows[:, :2] = sizes
    rows[:, 2:] = (W, H)
    command = [exe, "--footprints", str(EXTENT), str(EXTENT), str(sharp)]
    reply = subprocess.check_output(command, input=image.tobytes() + rows.tobytes())
    values = np.frombuffer(reply, dtype="u1").reshape(len(rows), EXTENT, EXTENT, 4)
    pos, _ = xy()
    return values[:, pos[:, None], pos[None, :]]


def xy():
    # Keep enough of the adjacent cell to read every shared vertex.
    step = CELL - 2 * BORDER + 1
    pos = np.arange(SPLIT)[:, None] * CELL + BORDER + np.arange(step)[None]
    return pos.flatten(), step


def features(image):
    pos, _ = xy()
    y = pos[:, None]
    x = pos[None, :]

    def at(i, j):
        return image[y + i, x + j].astype("f4") / 255.0

    mid = at(0, 0)
    grid = np.stack(
        [at(i, j) - mid for i in range(-1, 3) for j in range(-1, 3)], axis=-1
    )
    rims = np.stack(
        [
            0.5 * (a + b) - mid
            for a, b in [
                (at(0, -2), at(1, -2)),
                (at(0, 3), at(1, 3)),
                (at(-2, 0), at(-2, 1)),
                (at(3, 0), at(3, 1)),
            ]
        ],
        -1,
    )
    return np.concatenate([grid, rims], -1).reshape(-1, 20)


def gpu(vec, weights, sizes, *, sharp=0, unpacked=False):
    u, v = (sizes.astype("f4") / np.array([W, H], "f4")).T
    X, Y = 1.0 - u * u, 1.0 - v * v
    m = 0.5 * (X + Y)
    b = 4.0 * m * (1.0 - m)
    # Same fade as zsr_weights and KnotModel::prepare. The graph sees the
    # requested slider until both axes are above 90% of the output size.
    gain = np.minimum(1.0, 10.0 * (1.0 - np.minimum(u, v)))
    level = np.float32(0.01) * np.float32(sharp) * gain
    terms = np.stack(
        [
            np.ones_like(X),
            X,
            Y,
            level,
            b,
            b * (2.0 * m - 1.0),
        ],
        -1,
    )

    def fold(k):
        tensor = weights[k]
        return (terms @ tensor.reshape(6, -1)).reshape(len(sizes), tensor.shape[1], -1)

    side = fold("rim")
    main = fold("w.0")
    main -= main.mean(2, keepdims=True) + side.sum(2, keepdims=True) / 16.0
    hidden = vec[None] @ np.concatenate([main, side], -1).transpose(0, 2, 1)

    def act(x, i):
        return (
            np.maximum(x, 0.0)
            + np.minimum(x, 0.0) * weights["slope." + str(i)][None, None]
        )

    hidden = act(hidden, 0)
    for k in (1, 2):
        hidden = act(hidden @ fold(f"w.{k}").transpose(0, 2, 1), k)
    pred = hidden @ fold("last").transpose(0, 2, 1)
    axis = len(xy()[0])
    pred = pred.reshape(len(sizes), axis, axis, 4)
    if unpacked:
        return pred
    return (
        np.floor(pred * (127.0 / export.RANGE) + 0.5).clip(-127.0, 127.0) + 128.0
    ).astype("u1")


def tapered(packets, sizes):
    u, v = (sizes / np.array([W, H])).T
    t = np.maximum(0.0, np.maximum(u, v) + 0.5 * (u + v) - 1.0)
    scale = np.stack([(1.0 - t) ** 3, 1.0 - t / 2, 1.0 - t / 2, 1.0 - t / 4], 1)
    return (
        (packets.astype("f8") - 128.0)
        * (255.0 * float(export.RANGE) / 127.0)
        * scale[:, None, None]
    )


def nine(z):
    step = xy()[1]
    grid = z.reshape(len(z), SPLIT, step, SPLIT, step, 4).transpose(0, 1, 3, 2, 4, 5)
    a = grid[:, :, :, :-1, :-1]
    b = grid[:, :, :, :-1, 1:]
    c = grid[:, :, :, 1:, :-1]
    d = grid[:, :, :, 1:, 1:]
    return np.stack(
        [
            a[..., 0],
            a[..., 1],
            b[..., 0],
            a[..., 2],
            a[..., 3],
            b[..., 2],
            c[..., 0],
            c[..., 1],
            d[..., 0],
        ],
        axis=-1,
    ).reshape(len(z), -1, 9)


# Analytic integral on one unit cell of the squared tensor-product quadratic.
M = np.array([[4.0, 2.0, -1.0], [2.0, 16.0, 2.0], [-1.0, 2.0, 4.0]]) / 30.0
G = np.kron(M, M)


def stats(packets, sizes):
    y = nine(tapered(packets, sizes))
    d = np.diff(y, axis=0)

    def measure(z):
        return ((z @ G) * z).sum(-1)

    e = measure(d)
    maxabs = np.max(np.abs(d), axis=(1, 2))
    return np.stack(
        (
            np.sqrt(e.mean(-1)),
            np.sqrt(e.max(-1)),
            maxabs,
            np.sqrt(measure(y[1:]).mean(-1)),
        ),
        1,
    )


def summarize(sizes, values):
    # Report adjacent pairs, including both sides of each specialist ratio.
    if (
        values.shape != (len(sizes) - 1, 4)
        or not np.isfinite(values).all()
        or (values < 0).any()
    ):
        raise ValueError("incomplete sweep")
    error = values[:, 0]
    worst = int(error.argmax())
    neighbors = {}
    for anchor in ANCHORS:
        if anchor in sizes:
            i = sizes.index(anchor)
            if 2 <= i <= len(error) - 2:
                neighbors[f"{anchor[0]}x{anchor[1]}"] = error[i - 2 : i + 2].tolist()
    return {
        "count": len(error),
        "mean": float(error.mean()),
        "p95": float(np.percentile(error, 95)),
        "maximum": float(error[worst]),
        "pair": sizes[worst : worst + 2],
        "max_cell": float(values[:, 1].max()),
        "max_knot": float(values[:, 2].max()),
        "mean_strength": float(values[:, 3].mean()),
        "neighbors": neighbors,
    }


def sweep(sizes, predict):
    # Do not run the same border packet twice or count a boundary twice.
    data = []
    tail = None
    for begin in range(0, len(sizes), BATCH):
        batch = np.array(sizes[begin : begin + BATCH])
        raw = predict(batch)
        if tail is not None:
            raw = np.concatenate((tail, raw))
            batch = np.vstack((sizes[begin - 1], batch))
        data.append(stats(raw, batch))
        tail = raw[-1:].copy()
    return summarize(sizes, np.vstack(data))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bank", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--sharp", type=int, default=0, help="single-frame sharpening, 0 to 100 percent"
    )
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--gpu", type=Path, help="sparse GPU header")
    mode.add_argument("--worker", type=Path, help="integer reference executable")
    a = parser.parse_args()
    if not 0 <= a.sharp <= 100:
        parser.error("expected sharpening from 0 to 100")
    if a.output.exists():
        parser.error("use a new result file")
    image = lattice(a.bank)
    source = a.gpu or a.worker
    if a.gpu:
        weights = export.read(a.gpu)
        if weights["shape"] != export.CROSS:
            raise ValueError("expected sparse first layer")
        vec = features(image)

        def predict(sizes):
            return gpu(vec, weights, sizes, sharp=a.sharp)
    else:

        def predict(sizes):
            return worker(image, a.worker.resolve(), sizes, sharp=a.sharp)

    doc = {
        "validation": hashlib.sha256((a.bank / "val.y").read_bytes()).hexdigest(),
        "chart": hashlib.sha256(image).hexdigest(),
        "source": hashlib.sha256(source.read_bytes()).hexdigest(),
        "arm": "gpu" if a.gpu else "npu",
        "cells": (SPLIT * (CELL - 2 * BORDER)) ** 2,
        "steps": {},
    }
    # Preserve zero-sharpening reports byte for byte.
    if a.sharp:
        doc["sharp"] = a.sharp
    for key, path in intervals().items():
        row = sweep(path, predict)
        doc["steps"][key] = row
        print(
            key,
            row["count"],
            round(row["mean"], 5),
            round(row["maximum"], 5),
            row["pair"],
            flush=True,
        )
    with a.output.open("x") as f:
        json.dump(doc, f, separators=(",", ":"), allow_nan=False)
        f.write("\n")


if __name__ == "__main__":
    main()
