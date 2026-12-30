"""Test repeated starts and delayed split bursts on separate training-split patches."""

import argparse
import json
from pathlib import Path

import recurrent_rapid as rapid

single = rapid.single
PATTERNS = {
    "spaced": (2, 1, 0, 0, 1, 1, 0, 0),
    "restart": (-1, -1, -1, 3, 0, -1, 1, 0),
}
# Skip rows used by the earlier cadence controls. Each row has 12 patches.
ROWS = (
    572,
    575,
    576,
    577,
    579,
    580,
    581,
    582,
    583,
    586,
    587,
    591,
    592,
    595,
    596,
    599,
    600,
    602,
    603,
    604,
    605,
    606,
    607,
    609,
    611,
    613,
    616,
    617,
    618,
    619,
    622,
    624,
)
COUNT = len(ROWS)


def schedule(i):
    if i not in range(COUNT):
        raise ValueError("unknown restart clip")
    group, index = divmod(i, len(rapid.STEPS))
    event = tuple(PATTERNS)[group]
    step = rapid.STEPS[index]
    start = 22 + (index // 2 + group) % 3
    scene = {
        "index": i,
        "size": [256, 192],
        "step": list(step),
        "foot": 1.0 if (index + group) % 2 == 0 else -1.0,
        "route": "worker",
        "ids": single.tile_order()[ROWS[i]].tolist(),
    }
    actions = PATTERNS[event]
    offset = list(range(32))
    for t in range(start, len(offset)):
        delta = actions[t - start] if t - start < len(actions) else 0
        offset[t] = offset[t - 1] + 1 + delta
    return event, (scene, offset, start, single.positions(offset, step))


def replay(imgs, worker, arms, i):
    return single.replay_schedule(imgs, worker, arms, *schedule(i))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("bank", "worker", "full", "focal", "lift", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--index", type=int, required=True)
    p.add_argument("--phase-only", type=Path, help="also compare the phase control")
    a = p.parse_args()
    arms = {
        "full": (a.full, "full"),
        "focal_worker": (a.focal, "worker"),
        "lift_worker": (a.lift, "worker"),
    }
    if a.phase_only is not None:
        arms["phase_worker"] = (a.phase_only, "worker")
    row = replay(single.load(a.bank), a.worker, arms, a.index)
    with a.output.open("x") as f:
        json.dump(row, f, allow_nan=False)
