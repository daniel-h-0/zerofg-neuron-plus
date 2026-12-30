"""A single missing projection or the same camera displacement with intact jitter."""

import argparse
import json
from pathlib import Path

import recurrent_skip as single

ROWS = (
    625,
    626,
    629,
    630,
    632,
    633,
    635,
    636,
    638,
    639,
    641,
    642,
    643,
    646,
    648,
    649,
    650,
    651,
    652,
    654,
    656,
    658,
    660,
    662,
    663,
    664,
    665,
    666,
    667,
    669,
    670,
    671,
    675,
    678,
    680,
    693,
    694,
    695,
    696,
    697,
)
STEPS = (
    (-1.25, 0.5),
    (1.25, -0.5),
    (-1.0, 0.75),
    (1.0, -0.75),
    (0.25, -1.25),
    (-0.25, 1.25),
    (1.5, 0),
    (-1.5, 0),
    (0, 0.5),
    (0, -0.5),
)
COUNT = len(ROWS)


def schedule(i):
    if i not in range(COUNT):
        raise ValueError("unknown pulse clip")
    group, j = divmod(i, 2 * len(STEPS))
    index = j % len(STEPS)
    step = STEPS[index]
    start = 22 + (j * 3 + j // len(STEPS)) % 4
    scene = {
        "index": i,
        "size": [256, 192],
        "step": list(step),
        "foot": 1.0 if j >= len(STEPS) else -1.0,
        "route": "worker",
        "ids": single.tile_order()[ROWS[i]].tolist(),
    }
    # Match camera movement and label sequence across schedules. The second
    # schedule advances only the camera by two steps, keeping jitter intact.
    travel = [t + int(t >= start) for t in range(32)]
    offsets = list(range(32)) if group else travel
    return ("acceleration" if group else "isolated"), (
        scene,
        offsets,
        start,
        single.positions(travel, step),
    )


def replay(imgs, worker, arms, i):
    return single.replay_schedule(imgs, worker, arms, *schedule(i))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "focal", "phase", "revised", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--index", type=int, required=True)
    a = p.parse_args()
    arms = {
        "focal_worker": (a.focal, "worker"),
        "phase_worker": (a.phase, "worker"),
        "revised_worker": (a.revised, "worker"),
    }
    row = replay(single.load(a.bank), a.worker, arms, a.index)
    with a.output.open("x") as f:
        json.dump(row, f, allow_nan=False)
