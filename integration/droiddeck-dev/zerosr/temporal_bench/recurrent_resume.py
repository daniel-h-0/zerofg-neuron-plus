"""Pair four delivery sequences per previously unused recovery patch set."""

import argparse
import json
from pathlib import Path

import recurrent_skip as single

# Separate from the fit, the reverse pans and all earlier cadence checks.
ROWS = (*range(476, 488), *range(536, 540))
STEPS = (
    (0.5, -0.5),
    (-0.5, 0.5),
    (0.75, 0.25),
    (-0.75, -0.25),
    (0.25, -1.0),
    (-0.25, 1.0),
    (1.0, -0.75),
    (-1.0, 0.75),
)
# The first two schedules present identical pictures until the first
# release. Only one catches up. Repeat the test after an ordinary step.
EVENTS = {
    "queued": (-1, -1, 0, 0, -1, -1, 0),
    "caught": (-1, -1, 2, 0, -1, -1, 2),
    "mixed": (-1, -1, 0, 0, -1, -1, 2),
    "rapid": (1, 1, 0, 2, 1, 0, 1),
}
COUNT = len(ROWS) * len(EVENTS)


def schedule(i):
    if i not in range(COUNT):
        raise ValueError("unknown recovery check")
    scene, action = divmod(i, len(EVENTS))
    cover, index = divmod(scene, len(STEPS))
    step = STEPS[index]
    start = 22 + (index + 2 * cover) % 4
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
    return event, (info, motion, start, single.positions(motion, step))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "beam", "candidate", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--index", type=int, required=True)
    p.add_argument(
        "--margin", action="store_true", help="label the candidate as Margin"
    )
    a = p.parse_args()
    name = "margin_worker" if a.margin else "flint_worker"
    arms = {"beam_worker": (a.beam, "worker"), name: (a.candidate, "worker")}
    result = single.replay_schedule(
        single.load(a.bank), a.worker, arms, *schedule(a.index)
    )
    with a.output.open("x") as f:
        json.dump(result, f, allow_nan=False)
