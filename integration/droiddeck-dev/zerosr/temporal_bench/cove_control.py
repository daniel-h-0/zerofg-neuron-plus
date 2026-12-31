"""Paired four-step arrival tests on remixed validation tiles."""

import numpy as np
import recurrent_skip as skip

BANKS = ("passage", "channel")
STEPS = (
    (0.75, 0.75),
    (-0.75, -0.75),
    (0.75, -0.75),
    (-0.75, 0.75),
    (1, 0.5),
    (-1, -0.5),
    (-1, 0.5),
    (1, -0.5),
    (0.5, 1),
    (-0.5, -1),
    (-0.5, 1),
    (0.5, -1),
    (1.25, -0.5),
    (-1.25, 0.5),
    (0.5, -1.25),
    (-0.5, 1.25),
)
# Repeat on different directions, start ages and disjoint mosaics.
CHANNEL = (
    (0.625, 0.875),
    (-0.625, -0.875),
    (0.625, -0.875),
    (-0.625, 0.875),
    (1.125, 0.375),
    (-1.125, -0.375),
    (-1.125, 0.375),
    (1.125, -0.375),
    (0.375, 1.125),
    (-0.375, -1.125),
    (-0.375, 1.125),
    (0.375, -1.125),
    (0.875, 0.625),
    (-0.875, -0.625),
    (0.875, -0.625),
    (-0.875, 0.625),
)
PER_SET = 2
COUNT = len(STEPS) * 4 * PER_SET


def schedule(group, i):
    if group not in BANKS or i not in range(COUNT):
        raise ValueError("unknown Cove schedule")
    scene, speed = divmod(i, PER_SET)
    block, index = divmod(scene, len(STEPS))
    start = 22 + (index + block) % 4
    steps = STEPS
    if group == "channel":
        scene += COUNT // PER_SET
        start = 23 + (index - block) % 4
        steps = CHANNEL
    tiles = skip.tile_order()
    info = {
        "index": scene,
        "ids": np.roll(tiles.T.reshape(-1), 5).reshape(-1, 12)[scene].tolist(),
        "size": [256, 192],
        "step": list(steps[index]),
        "foot": 1.0 if block % 2 else -1.0,
        "route": "worker",
    }
    times = list(range(32))
    for j in range(start, 32):
        times[j] += 3
    motion = skip.positions(times, info["step"])
    if speed:
        return "triple-speed", (info, list(range(32)), start, motion)
    return "triple", (info, times, start, motion)
