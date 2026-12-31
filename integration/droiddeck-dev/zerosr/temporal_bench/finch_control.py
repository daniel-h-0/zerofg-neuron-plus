"""Paired skips and speed changes on remixed training-bank mosaics."""

import numpy as np
import recurrent_skip as skip

BANKS = ("sound", "shoal")
STEPS = (
    (1.125, 0.625),
    (0.625, -1.125),
    (0.875, 0.75),
    (0.75, -0.875),
    (0.375, 1.0),
    (1.0, -0.375),
    (1.25, 0.375),
    (0.5, -1.25),
)
PER_SET = 2
COUNT = len(STEPS) * 4 * PER_SET


def schedule(group, i):
    if group not in BANKS or i not in range(COUNT):
        raise ValueError("unknown Finch schedule")
    scene, speed = divmod(i, PER_SET)
    block, index = divmod(scene, len(STEPS))
    second = group == BANKS[1]
    start = 22 + (index + block + int(second)) % 4
    x, y = STEPS[index]
    if second:
        scene += COUNT // PER_SET
        x, y = y, -x
    if block >= 2:
        x, y = -x, -y
    ids = np.roll(skip.tile_order().T.reshape(-1), -43).reshape(-1, 12)[scene]
    info = {
        "index": scene,
        "ids": ids.tolist(),
        "size": [256, 192],
        "step": [x, y],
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
