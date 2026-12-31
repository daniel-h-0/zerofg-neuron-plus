"""Frozen Wren and Finch on unseen arrangements of training-bank patches."""

import numpy as np
import recurrent_skip as skip

BANKS = ("three", "two")
STEPS = (
    (1.1875, 0.4375),
    (0.4375, -1.1875),
    (1.0625, 0.5625),
    (0.5625, -1.0625),
    (0.9375, 0.6875),
    (0.6875, -0.9375),
    (0.3125, 1.0625),
    (1.0625, -0.3125),
)
COUNT = 8 * len(STEPS)
PER_SET = 2


def schedule(group, i):
    if group not in BANKS or i not in range(COUNT):
        raise ValueError("unknown Wren schedule")
    scene, fast = divmod(i, 2)
    block, index = divmod(scene, len(STEPS))
    x, y = STEPS[index]
    if block >= 2:
        x, y = -x, -y
    # Never select from rows 210:420 used by the learned readout.
    ids = skip.tile_order()[:210].T.ravel()
    np.random.default_rng(26123109).shuffle(ids)
    start = 22 + (index + block) % 4
    info = {
        "index": scene,
        "ids": ids.reshape(-1, 12)[scene].tolist(),
        "size": [256, 192],
        "step": [x, y],
        "foot": 1.0 if block % 2 else -1.0,
        "route": "worker",
    }
    name, lost = ("triple", 3) if group == "three" else ("double", 2)
    clock = list(range(32))
    dropped = [j + lost * (j >= start) for j in clock]
    motion = skip.positions(dropped, info["step"])
    return name + ("-speed" if fast else ""), (
        info,
        clock if fast else dropped,
        start,
        motion,
    )
