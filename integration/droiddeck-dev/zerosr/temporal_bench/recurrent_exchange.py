"""Change the order of releases after two pairs of duplicate deliveries."""

import argparse
import json
from pathlib import Path

import recurrent_skip as single

# Seven previous sheets with new trajectories plus one unused sheet.
ROWS = (476, 479, 481, 484, 486, 487, 537, 698)
STEPS = (
    (0.25, -0.5),
    (-0.5, 0.25),
    (-1.25, 0.5),
    (0.5, -1.25),
    (-0.25, -0.5),
    (0.5, 0.25),
    (1.25, -0.5),
    (-0.5, 1.25),
)
# Each pair denotes how many arrivals to skip on each release.
EVENTS = {"queued": (0, 0), "mixed": (0, 2), "caught": (2, 2), "reverse": (2, 0)}
COUNT = len(ROWS) * len(EVENTS)


def schedule(i):
    if i not in range(COUNT):
        raise ValueError("unknown exchange case")
    sheet, action = divmod(i, len(EVENTS))
    step = STEPS[sheet]
    start = 22 + sheet % 4
    info = {
        "index": sheet,
        "size": [256, 192],
        "route": "worker",
        "foot": -1.0 if sheet < 4 else 1.0,
        "step": list(step),
        "ids": single.tile_order()[ROWS[sheet]].tolist(),
    }
    event = tuple(EVENTS)[action]
    motion = list(range(32))
    for frame, catchup in zip((start, start + 4), EVENTS[event], strict=True):
        for t in range(frame, 32):
            motion[t] -= min(2, t + 1 - frame)
            if t >= frame + 2:
                motion[t] += catchup
    return event, (info, motion, start, single.positions(motion, step))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "flint", "coast", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--index", required=True, type=int)
    args = p.parse_args()
    arms = {
        "flint_worker": (args.flint, "worker"),
        "coast_worker": (args.coast, "worker"),
    }
    row = single.replay_schedule(
        single.load(args.bank), args.worker, arms, *schedule(args.index)
    )
    with args.output.open("x") as f:
        json.dump(row, f, allow_nan=False)
