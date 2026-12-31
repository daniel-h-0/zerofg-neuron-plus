"""Two pairs per mosaic. Each pair changes only the projection clock."""

import recurrent_skip as skip

# The first two banks repeat the same test on different patches.
# The third rotates the velocity and moves the two bursts closer.
BANKS = ("drift", "repeat", "cross")
BASES = (0, 24, 346)
STEPS = (
    (0.50, -0.50),
    (-0.50, 0.50),
    (0.75, 0.25),
    (-0.75, -0.25),
    (0.25, -1.0),
    (-0.25, 1.0),
    (1.0, -0.75),
    (-1.0, 0.75),
    (1.25, -0.50),
    (-1.25, 0.50),
    (0.75, -0.75),
    (-0.75, 0.75),
)
REGULAR = (("separated", (1, 1, 0, 2, 1, 0, 1)), ("double", (2, 0, 1, 1, 0, 2, 0)))
ROTATED = (("split", (1, 2, 0, 0, 2, 1, 0)), ("cluster", (2, 1, 1, 0, 2, 0, 0)))
PER_SET = 4
COUNT = 2 * len(STEPS) * PER_SET


def schedule(group, i):
    if group not in BANKS or i not in range(COUNT):
        raise ValueError("unknown Surf schedule")
    scene, mode = divmod(i, PER_SET)
    covered, index = divmod(scene, len(STEPS))
    x, y = STEPS[index]
    rotate = group == "cross"
    event, increments = (ROTATED if rotate else REGULAR)[mode // 2]
    start = 22 + (index + covered + int(rotate)) % 4
    info = {
        "index": scene,
        "ids": skip.tile_order()[BASES[BANKS.index(group)] + scene].tolist(),
        "size": [256, 192],
        "step": [-y, x] if rotate else [x, y],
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
