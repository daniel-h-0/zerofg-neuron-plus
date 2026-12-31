"""Paired two- and three-loss challenges with the same four-way prefix."""

import numpy as np
import recurrent_skip as skip

BANKS = ("doublet", "triplet")
# Opposite directions, either filter and both clocks for each step.
STEPS = (
    (1.21875, 0.46875),
    (0.46875, -1.21875),
    (1.09375, 0.53125),
    (0.53125, -1.09375),
    (0.96875, 0.71875),
    (0.71875, -0.96875),
    (0.34375, 1.03125),
    (1.03125, -0.34375),
)
PER_SET = 2
COUNT = 8 * len(STEPS)


def schedule(group, i):
    if group not in BANKS or i not in range(COUNT):
        raise ValueError("unknown Lark schedule")
    scene, fast = divmod(i, PER_SET)
    block, index = divmod(scene, len(STEPS))
    x, y = STEPS[index]
    if block >= 2:
        x, y = -x, -y
    # Exclude both Wren's loss controls and all its detail training rows.
    ids = skip.tile_order()[420:].ravel().copy()
    np.random.default_rng(26123110).shuffle(ids)
    start = 21 + (index + block) % 5
    info = {
        "index": scene,
        "ids": ids.reshape(-1, 12)[scene].tolist(),
        "size": [256, 192],
        "step": [x, y],
        "foot": 1.0 if block % 2 else -1.0,
        "route": "worker",
    }
    name, lost = ("triple", 3) if group == "triplet" else ("double", 2)
    clock = list(range(32))
    dropped = [j + lost * (j >= start) for j in clock]
    return name + ("-speed" if fast else ""), (
        info,
        clock if fast else dropped,
        start,
        skip.positions(dropped, info["step"]),
    )
