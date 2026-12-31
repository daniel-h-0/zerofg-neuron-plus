"""Check both directions of a fast diagonal while the motion lead fades in."""

import argparse
import hashlib
import json
import tempfile
from pathlib import Path

import numpy as np
import recurrent_skip as single
import recurrent_subpixel as sub

pan = single.pan
GRIDS = ((8, 5), (12, 7))
COUNT = 4 * len(GRIDS)


def scene(i):
    if i not in range(COUNT):
        raise ValueError("unknown spacing case")
    size, mode = divmod(i, 4)
    cols, rows = GRIDS[size]
    # Keep the same tiles for both directions and footprints. These are
    # reused patches, in a different arrangement from the recovery tests.
    ids = single.tile_order()[500:507].ravel()[: cols * rows]
    sign = 1 if mode % 2 == 0 else -1
    return {
        "index": i,
        "size": [64 * cols, 64 * rows],
        "step": [1.25 * sign, -0.5 * sign],
        "covered": mode >= 2,
        "ids": ids.tolist(),
    }


def replay(imgs, worker, programs, i):
    info = scene(i)
    cols, rows = GRIDS[i // 4]
    size = (96 * cols, 96 * rows)
    sheet = (
        imgs[info["ids"], 0]
        .reshape(rows, cols, 192, 192)
        .transpose(0, 2, 1, 3)
        .reshape(2 * size[1], 2 * size[0])
    )
    motion = sub.positions(info["step"])
    xy = motion[pan.STATIC :]

    def tiles(y, offset):
        x, top = offset
        return np.stack(
            [
                y[v + top : v + top + 40, u + x : u + x + 40]
                for v in range(28, size[1], 96)
                for u in range(28, size[0], 96)
            ]
        )

    target = np.stack(
        [
            tiles(pan.sample(sheet, 2, 2, 2 * x, 2 * y), off)
            for (x, y), off in zip(xy, np.floor(xy).astype(int), strict=True)
        ]
    ).astype("f4")
    results = {}
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        inputs = pan.paint(
            sheet,
            i,
            3,
            info["covered"],
            True,
            root,
            worker,
            trajectory=motion,
            resolution=size,
        )
        for label, exe in programs.items():
            for route in ("gpu", "worker"):
                out = root / "output"
                out.unlink(missing_ok=True)
                phase = pan.run(exe, root, 3, True, route, resolution=size)
                results[f"{label}_{route}"] = {
                    "phase": phase,
                    "picture": pan.digest(out),
                    "metrics": sub.score(
                        out, target, xy, resolution=size, extract=tiles
                    ),
                }
    return {
        "info": info,
        "inputs": inputs,
        "truth": hashlib.sha256(target.tobytes()).hexdigest(),
        "results": results,
    }


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "flint", "coast", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--index", required=True, type=int)
    args = p.parse_args()
    row = replay(
        single.load(args.bank),
        args.worker,
        {"flint": args.flint, "coast": args.coast},
        args.index,
    )
    with args.output.open("x") as f:
        json.dump(row, f, allow_nan=False)
