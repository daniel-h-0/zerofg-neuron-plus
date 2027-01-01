"""An independent set of full-size trajectories for misses and acceleration.

This reuses the validation source tiles. The renderer sees the submitted
ledger only. Both sides of a pair share the scene, speedup and target.
Opposite directions also share the first moving frame, the event time and
the input footprint. Freeze the renderer before opening these comparisons.
"""

import kestrel_arrivals as arrivals
import numpy as np

pan = arrivals.pan
CASES = 48
EVENTS = ("triple", "triple-speed")
SIZES = ((1280, 720), (1248, 702), (1280, 720), (1312, 738))
LEAD = (1, 2, 3, 4, 7, 9)
FIRST = (22, 22, 22, 21, 19, 21, 20, 20, 21, 19, 20, 19)


def parameters(index):
    if type(index) is not int or index not in range(CASES):
        raise ValueError("unknown challenge pan")
    group, pair = divmod(index, 4)
    r = np.random.default_rng(5381177 + group)
    angle = ((group * 5 + r.uniform(0.12, 0.88)) / 12 - 0.5) * np.pi
    direction = np.array([np.cos(angle), np.sin(angle)])
    step = np.rint(direction * r.uniform(0.57, 1.56) * 64.0) / 64.0
    step *= -1 if pair & 1 else 1
    # Each lead appears in two source groups. Vary the phase at
    # motion onset independently of the number of clean observations.
    first = FIRST[group]
    start = first + LEAD[group % len(LEAD)]
    return list(SIZES[group % len(SIZES)]), step.tolist(), pair >= 2, first, start


def schedule(index, event):
    if event not in EVENTS:
        raise ValueError("unknown challenge interruption")
    size, step, covered, first, start = parameters(index)
    wall = np.arange(pan.FRAMES)
    time = wall + 3 * (wall >= start)
    clocks = time if event == "triple" else wall
    xy = np.maximum(0, time - first + 1)[:, None] * step
    phase = np.asarray(pan.OFFSETS)
    drift = phase[clocks % 4] - phase[wall % 4]
    projected = xy + drift * (np.array(pan.OUTPUT) / size)
    return size, covered, start, clocks.tolist(), xy, projected


def order(index):
    parameters(index)
    cycle, slot = divmod(index // 4, pan.SHEETS)
    n = pan.ROWS * pan.COLS
    return (
        np.random.default_rng(2783359 + cycle)
        .permutation(n * pan.SHEETS)
        .reshape(pan.SHEETS, n)[slot]
    )


def replay(bank, worker, programs, index, event):
    plan = schedule(index, event)
    tiles = bank[order(index)]
    scene = np.broadcast_to(tiles, (pan.SHEETS, *tiles.shape))
    sheet = pan.source(scene.reshape(bank.shape), 0)
    return arrivals.replay_sheet(sheet, worker, programs, index, event, *plan)
