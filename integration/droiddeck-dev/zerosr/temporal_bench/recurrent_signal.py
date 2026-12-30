"""Pair four delivery sequences per previously unused recovery patch set."""

import argparse
import json
from pathlib import Path

import recurrent_skip as single

# Separate from the fit, the reverse pans and all earlier cadence checks.
ROWS = (*range(284, 300), *range(452, 460))
STEPS = (
    (0.5, 0.25),
    (-0.5, -0.25),
    (0.25, -0.5),
    (-0.25, 0.5),
    (-1.0, -0.25),
    (1.0, 0.25),
    (0.5, -0.75),
    (-0.5, 0.75),
    (-1.25, 0.25),
    (1.25, -0.25),
    (0.25, 1.0),
    (-0.25, -1.0),
)
# Changes relative to one new picture per arrival. An acceleration changes
# position like a skip but retains the scheduled projection.
EVENTS = {
    "isolated": (1,),
    "acceleration": (1,),
    "burst": (1, 2, 0, 0, 1, 1),
    "stall": (-1, -1, 2, 0, -1, -1, 2),
}
COUNT = len(ROWS) * len(EVENTS)


def schedule(i):
    if i not in range(COUNT):
        raise ValueError("unknown recovery check")
    scene, action = divmod(i, len(EVENTS))
    cover, index = divmod(scene, len(STEPS))
    step = STEPS[index]
    start = 22 + (index + cover) % 4
    info = {
        "index": scene,
        "size": [256, 192],
        "route": "worker",
        "foot": 1.0 if cover else -1.0,
        "step": list(step),
        "ids": single.tile_order()[ROWS[scene]].tolist(),
    }
    event = tuple(EVENTS)[action]
    motion = list(range(32))
    for frame, change in enumerate(EVENTS[event], start):
        for t in range(frame, 32):
            motion[t] += change
    offsets = list(range(32)) if event == "acceleration" else motion
    return event, (info, offsets, start, single.positions(motion, step))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "arc", "beam", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--index", type=int, required=True)
    a = p.parse_args()
    arms = {"arc_worker": (a.arc, "worker"), "beam_worker": (a.beam, "worker")}
    result = single.replay_schedule(
        single.load(a.bank), a.worker, arms, *schedule(a.index)
    )
    with a.output.open("x") as f:
        json.dump(result, f, allow_nan=False)
