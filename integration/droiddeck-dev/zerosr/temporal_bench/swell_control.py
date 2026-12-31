"""Additional rapid skips on 384 patches separate from the Tide controls."""

import tide_control as prior

COUNT = 32
skip = prior.skip


def schedule(i):
    if i not in range(COUNT):
        raise ValueError("unknown Swell schedule")
    event, (info, offsets, start, _) = prior.schedule(i)
    info["ids"] = skip.tile_order()[220 + i].tolist()
    if i >= 16:
        # Interleave a double loss immediately after a single one,
        # then repeat with a one-arrival pause before the double.
        event = "successive"
        offsets = list(range(32))
        for t, extra in enumerate((1, 2, 0, 1, 0, 2, 0), start):
            for j in range(t, len(offsets)):
                offsets[j] += extra
    return event, (info, offsets, start, skip.positions(offsets, info["step"]))


# Cross each new patch set with the same three patterns, then repeat
# each camera trajectory with the projection clock advancing normally.
# A different projection is the only observable clue in that pair.
PATTERNS = {
    "rapid": (1, 1, 0, 2, 1, 0, 1),
    "close": (2, 0, 1, 1, 0, 2, 0),
    "successive": (1, 2, 0, 1, 0, 2, 0),
}
PER_SET = 2 * len(PATTERNS)
PAIRED = COUNT * PER_SET


def _paired(i, base):
    if i not in range(PAIRED):
        raise ValueError("unknown paired replay")
    scene, mode = divmod(i, PER_SET)
    _, (info, _, start, _) = prior.schedule(scene)
    info["ids"] = skip.tile_order()[base + scene].tolist()
    # Rotate the first affected phase on the second pass over the velocities.
    start = 22 + (start - 22 + scene // 16) % 4
    name = tuple(PATTERNS)[mode // 2]
    times = list(range(32))
    for t, step in enumerate(PATTERNS[name], start):
        for j in range(t, len(times)):
            times[j] += step
    motion = skip.positions(times, info["step"])
    if mode % 2:
        return name + "-speed", (info, list(range(32)), start, motion)
    return name, (info, times, start, motion)


def paired(i):
    return _paired(i, 188)


def held(i):
    """Same velocities, phase and disruption pairs on another 32 patch sets."""
    return _paired(i, 156)


def confirm(i):
    """Last repeat, set aside until the shorter-gap rule was fixed."""
    return _paired(i, 124)


def final(i):
    """Independent repeat after dropping the disputed jump override."""
    return _paired(i, 92)


def challenge(i):
    """Last bank, reserved until the triple-speed control was in place."""
    return _paired(i, 60)
