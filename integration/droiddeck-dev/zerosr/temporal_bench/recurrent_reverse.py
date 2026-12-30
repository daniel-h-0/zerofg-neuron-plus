"""Check both signs of six velocities on additional small patches after fitting."""

import argparse
import hashlib
import json
import tempfile
from pathlib import Path

import numpy as np
import recurrent_skip as single
import recurrent_subpixel as sub

pan = single.pan
STEPS = ((0.5, 0), (0.75, 0), (0, 0.5), (0, 0.75), (0.75, -0.25), (1.25, -0.5))
COUNT = len(STEPS) * 4


def scene(i):
    if i not in range(COUNT):
        raise ValueError("unknown reverse pan")
    group, j = divmod(i, len(STEPS))
    sign = -1 if group % 2 else 1
    return {
        "index": i,
        "step": [sign * v for v in STEPS[j]],
        "covered": group >= 2,
        "ids": single.tile_order()[346 + i].tolist(),
    }


def replay(imgs, worker, programs, i):
    info = scene(i)
    sheet = (
        imgs[info["ids"], 0]
        .reshape(3, 4, 192, 192)
        .transpose(0, 2, 1, 3)
        .reshape(576, 768)
    )
    motion = sub.positions(info["step"])
    xy = motion[pan.STATIC :]
    target = np.stack(
        [
            single.tiles(pan.sample(sheet, 2, 2, 2 * x, 2 * y), off)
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
            resolution=single.SIZE,
        )
        for label, exe in programs.items():
            for route in ("gpu", "worker"):
                out = root / "output"
                out.unlink(missing_ok=True)
                phase = pan.run(exe, root, 3, True, route, resolution=single.SIZE)
                results[f"{label}_{route}"] = {
                    "phase": phase,
                    "picture": pan.digest(out),
                    "metrics": sub.score(
                        out, target, xy, resolution=single.SIZE, extract=single.tiles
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
    for name in ("bank", "worker", "focal", "lift", "prism", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--index", type=int, required=True)
    args = p.parse_args()
    row = replay(
        single.load(args.bank),
        args.worker,
        {"focal": args.focal, "lift": args.lift, "prism": args.prism},
        args.index,
    )
    with args.output.open("x") as f:
        json.dump(row, f, allow_nan=False)
