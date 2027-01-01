"""Five arrivals per scene on patches outside the Lark disruption suite.

Use the same spatial displacement for a loss and the corresponding speed
change. A third speed change sits midway between them with a continuous
clock. Only the input sampler sees the clock, never the compositor.
"""

import numpy as np

import recurrent_skip as skip

BANKS = ("bracket", "circuit", "surplus")
SCENES = 80
COUNTS = dict(zip(BANKS, (160, 160, 80), strict=True))


def _patches():
    left = np.setdiff1d(np.arange(9354), skip.tile_order().ravel())
    if len(left) != 966:
        raise ValueError("unexpected Lark patch pool")
    np.random.default_rng(2612311139).shuffle(left)
    return left[: SCENES * 12].reshape(SCENES, 12)


def _motion(scene):
    # Each of the twenty trajectories occurs in both directions and with
    # both footprint choices. Cycle the onset through all four jitter phases.
    block, index = divmod(scene, 20)
    rng = np.random.default_rng(1112390 + index)
    radius = rng.uniform(0.64, 1.63)
    angle = np.pi * (index + rng.uniform(0.05, 0.95)) / 20.0
    v = np.array([np.cos(angle), np.sin(angle)]) * radius
    step = np.round(v * 64.0) / 64.0
    if block >= 2:
        step *= -1
    return step.tolist(), (1.0 if block % 2 else -1.0), 21 + (index + block) % 5


def schedule(group, i):
    if group not in BANKS or not isinstance(i, int) or i not in range(COUNTS[group]):
        raise ValueError("unknown Kestrel schedule")
    midway = group == "surplus"
    scene, speed = (i, True) if midway else divmod(i, 2)
    step, foot, start = _motion(scene)
    info = {
        "index": scene,
        "ids": _patches()[scene].tolist(),
        "size": [256, 192],
        "step": step,
        "foot": foot,
        "route": "worker",
    }
    extra = 2.5 if midway else 2 if group == "bracket" else 3
    clock = list(range(32))
    trajectory = [j + extra * (j >= start) for j in clock]
    event = (
        "mid-speed"
        if midway
        else ("double" if extra == 2 else "triple") + ("-speed" if speed else "")
    )
    return event, (
        info,
        clock if speed else trajectory,
        start,
        skip.positions(trajectory, step),
    )
