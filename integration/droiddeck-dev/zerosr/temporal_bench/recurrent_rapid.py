"""Recheck consecutive skips on separate source patches and new cadences."""

import argparse
import json
from pathlib import Path

import recurrent_skip as single

PATTERNS = {"triple": (1, 1, 1, 0, 0, 1), "split": (2, 1, 0, 1, 1, 0, 0, 0)}
STEPS = single.PILOT + single.EXTRA
COUNT = len(PATTERNS) * len(STEPS)


def schedule(i):
    if i not in range(COUNT):
        raise ValueError("unknown rapid clip")
    group, index = divmod(i, len(STEPS))
    event = tuple(PATTERNS)[group]
    step = STEPS[index]
    start = 22 + (index + group) % 3
    scene = {
        "index": i,
        "size": [256, 192],
        "step": list(step),
        "foot": 1.0 if (index + group) % 2 else -1.0,
        "route": "worker",
        "ids": single.tile_order()[540 + i].tolist(),
    }
    actions = PATTERNS[event]
    offset = list(range(32))
    for t in range(start, len(offset)):
        skip = actions[t - start] if t - start < len(actions) else 0
        offset[t] = offset[t - 1] + 1 + skip
    return event, (scene, offset, start, single.positions(offset, step))


def replay(imgs, worker, arms, i):
    return single.replay_schedule(imgs, worker, arms, *schedule(i))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "full", "crest", "focal", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--index", type=int, required=True)
    a = p.parse_args()
    arms = {
        "full": (a.full, "full"),
        "crest_worker": (a.crest, "worker"),
        "focal_worker": (a.focal, "worker"),
    }
    row = replay(single.load(a.bank), a.worker, arms, a.index)
    with a.output.open("x") as f:
        json.dump(row, f, allow_nan=False)
