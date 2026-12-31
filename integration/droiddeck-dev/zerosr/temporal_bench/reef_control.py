"""Hold a trajectory fixed and switch only the projection clock."""

import recurrent_skip as skip

BANKS = ("turn",)
INDICES = (
    672,
    673,
    674,
    676,
    677,
    679,
    681,
    682,
    683,
    684,
    685,
    686,
    687,
    688,
    689,
    690,
    691,
    692,
)
STEPS = (
    (0.75, 0.75),
    (-0.75, -0.75),
    (0.75, -0.75),
    (-0.75, 0.75),
    (1.0, 0.5),
    (-1.0, -0.5),
    (-0.5, 1.0),
    (0.5, -1.0),
    (-1.25, 0.5),
)
EVENTS = (
    ("cluster", (2, 1, 1, 0, 2, 0, 0)),
    ("triple", (3, 0, 0, 0, 0, 0, 0)),
    ("echo", (2, 0, 0, 0, 2, 0, 0)),
)
PER_SET = 2 * len(EVENTS)
COUNT = len(INDICES) * PER_SET


def schedule(group, i):
    if group not in BANKS or i not in range(COUNT):
        raise ValueError("unknown Reef schedule")
    scene, mode = divmod(i, PER_SET)
    covered, index = divmod(scene, len(STEPS))
    event, increments = EVENTS[mode // 2]
    start = 25 if index < 4 else 22 + (index + covered) % 4
    info = {
        "index": scene,
        "ids": skip.tile_order()[INDICES[scene]].tolist(),
        "size": [256, 192],
        "step": list(STEPS[index]),
        "foot": 1.0 if covered else -1.0,
        "route": "worker",
    }
    times = list(range(32))
    for t, extra in enumerate(increments, start):
        for j in range(t, len(times)):
            times[j] += extra
    motion = skip.positions(times, info["step"])
    if mode % 2:
        return event + "-speed", (info, list(range(32)), start, motion)
    return event, (info, times, start, motion)
