"""Hold the camera and content fixed while toggling one missed projection."""

import argparse
import json
from pathlib import Path

import recurrent_skip as single

STEPS = (
    (0.5, 0),
    (0, -0.5),
    (-0.75, 0.25),
    (0.75, -0.25),
    (-1.0, -0.5),
    (1.0, 0.5),
    (1.25, 0.5),
    (-1.25, -0.5),
    (-0.25, -1.25),
    (0.25, 1.25),
    (1.5, 0),
    (0, -1.5),
)
PAIRS = 2 * len(STEPS)
COUNT = 2 * PAIRS


# Use other patches and cross a different phase boundary for each sign-reversed pan.
TRANSFER = (*range(324, 346), 418, 419)


def schedule(i, *, transfer=False):
    if i not in range(COUNT):
        raise ValueError("unknown skip or acceleration control")
    j, normal = divmod(i, 2)
    covered, index = divmod(j, len(STEPS))
    step = STEPS[index]
    at = 22 + (index + 2 * covered) % 4
    if transfer:
        step = tuple(-x for x in step)
        at = 22 + (at - 22 + 1) % 4
    scene = {
        "index": j,
        "size": [256, 192],
        "route": "worker",
        "foot": 1.0 if covered else -1.0,
        "step": list(step),
        "ids": single.tile_order()[TRANSFER[j] if transfer else 300 + j].tolist(),
    }
    motion = [t + int(t >= at) for t in range(32)]
    offset = list(range(32)) if normal else motion
    return ("acceleration" if normal else "isolated"), (
        scene,
        offset,
        at,
        single.positions(motion, step),
    )


def replay(imgs, worker, arms, i, *, transfer=False):
    return single.replay_schedule(imgs, worker, arms, *schedule(i, transfer=transfer))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "before", "after", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--index", type=int, required=True)
    p.add_argument(
        "--transfer",
        action="store_true",
        help="reverse motion, use new tiles and change the gap position",
    )
    p.add_argument(
        "--complete",
        action="store_true",
        help="supply Prism and Arc executables instead of the phase controls",
    )
    a = p.parse_args()
    left, right = (
        ("prism_worker", "arc_worker")
        if a.complete
        else ("revised_worker", "surge_worker")
    )
    arms = {
        left: (a.before, "worker"),
        right: (a.after, "worker"),
    }
    row = replay(single.load(a.bank), a.worker, arms, a.index, transfer=a.transfer)
    with a.output.open("x") as f:
        json.dump(row, f, allow_nan=False)
