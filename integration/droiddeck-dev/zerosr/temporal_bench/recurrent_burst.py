"""Reproduce repeated missed projections and queue stalls on small Sintel pans."""

import argparse
import json
from pathlib import Path

import recurrent_skip as single

# Change in picture number beyond the usual one step per arrival. A -1
# presents the last picture again, while a positive number skips pictures.
SCHEDULES = {
    "stalled": (-1, -1, -1, 3, 0, 0, -1, 1),
    "pair": (1, 0, 1, 0, 0, 1),
    "rapid": (1, 1, 0, 2, 0, 1),
    "long": (3, 0, 0, 1, 0, 2),
    "drain": (-1, -1, 0, 0, 2, -1, 1),
    "delayed": (-1, -1, -1, 0, 0, 0, 0, 0),
}
COUNT = 8 * len(SCHEDULES)


def schedule(i, extra):
    if i not in range(COUNT):
        raise ValueError("unknown burst clip")
    group, index = divmod(i, 8)
    event = tuple(SCHEDULES)[group]
    step = (single.EXTRA if extra else single.PILOT)[index]
    start = 22 + (index // 2 + int(extra)) % 3
    ids = single.tile_order()[(488 if extra else 370) + i]
    scene = {
        "index": i,
        "size": [256, 192],
        "step": list(step),
        "foot": 1.0 if (index + group) % 2 else -1.0,
        "route": "worker",
        "ids": ids.tolist(),
    }
    # Labels remain consecutive. Move both the camera and the jitter
    # according to the delivered picture, even on consecutive skips.
    offset = list(range(32))
    actions = SCHEDULES[event]
    for t in range(start, 32):
        delta = actions[t - start] if t - start < len(actions) else 0
        offset[t] = offset[t - 1] + 1 + delta
    return event, (scene, offset, start, single.positions(offset, step))


def replay(imgs, worker, arms, i, extra):
    return single.replay_schedule(imgs, worker, arms, *schedule(i, extra))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "full", "glide", "crest", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--index", type=int, required=True)
    p.add_argument("--extra", action="store_true")
    a = p.parse_args()
    arms = {
        "full": (a.full, "full"),
        "glide_worker": (a.glide, "worker"),
        "crest_worker": (a.crest, "worker"),
    }
    row = replay(single.load(a.bank), a.worker, arms, a.index, a.extra)
    with a.output.open("x") as f:
        json.dump(row, f, allow_nan=False)
