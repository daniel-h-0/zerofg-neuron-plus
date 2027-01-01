"""Vary the time between the start of a pan and a disputed projection.

The short-clip validation reuses Sintel's validation images in different
groups. It shares no crop IDs with the 9,354 training patches used for
the earlier small clips. It does reuse images from full-size checks.
Every camera runs both genuine phase losses and matching speed changes.
The source ledger is continuous regardless of the actual exposures.
"""

import numpy as np
import recurrent_skip as skip
from recurrent_checks import digest, require

PROBES = (
    "steady",
    "triple",
    "triple-speed",
    "double",
    "double-speed",
    "single",
    "fractional",
    "second-triple",
    "stationary-triple",
    "moving-start",
    "moving-start-speed",
    "pause",
    "moving-twin",
)
SCENES = 144


def patch_bank():
    return np.random.default_rng(81020317).permutation(1728).reshape(SCENES, 12)


def trajectory(i, *, development=False):
    if type(i) is not int or i not in range(SCENES):
        raise ValueError("unknown short pan")
    quadrant, j = divmod(i, 36)
    speed_rng = np.random.default_rng(7504013 + j + int(development) * 100)
    angle = np.pi * (j + speed_rng.uniform(0.1, 0.9)) / 36
    magnitude = speed_rng.uniform(0.60, 1.44)
    step = np.rint(64 * magnitude * np.array([np.cos(angle), np.sin(angle)])) / 64
    if quadrant >= 2:
        step *= -1.0
    if development:
        crops = skip.tile_order()[i]
    else:
        crops = patch_bank()[i]
    scene = {
        "index": i,
        "ids": crops.tolist(),
        "foot": 1.0 if quadrant % 2 else -1.0,
        "size": [256, 192],
        "step": step.tolist(),
        "route": "worker",
    }
    # The four related paths use all four starting phases. Every phase
    # gets six repetitions of each lead length across all four paths.
    onset = 19 + (j // 6 + quadrant) % 4
    lead = 1 + j % 6
    fast = speed_rng.uniform(2.15, 4.45)
    return scene, onset, lead, fast


def schedule(index, kind, *, development=False):
    if kind not in PROBES:
        raise ValueError("unknown disruption")
    scene, onset, lead, fast = trajectory(index, development=development)
    start = onset if kind.startswith("moving-") else onset + lead
    wall = np.arange(32)
    clock = wall.copy()
    shift = wall.astype("f8")
    if kind == "pause":
        # Three duplicate submissions followed by a four-tick catch-up.
        # The last exposure is up to date.
        clock[start : start + 3] = start - 1
        shift[:] = clock
    elif kind == "fractional":
        shift[start:] += fast - 1.0
    elif kind != "steady":
        missing = {"single": 1, "double": 2, "double-speed": 2}.get(kind, 3)
        shift[start:] += missing
        if kind == "second-triple":
            shift[start + 3 :] += missing
        if not kind.endswith("-speed") and kind != "moving-twin":
            clock = shift.astype("i8")
    xy = np.maximum(0.0, shift - onset + 1.0)[:, None] * np.array(scene["step"])
    if kind == "moving-twin":
        # A speed change on a continuous clock can land on exactly the
        # same source coordinates as three missing exposures at pan start.
        # After this first movement, both cameras keep their original speed.
        # A distinct projection makes the next samples distinguishable.
        jitter = np.asarray(skip.pan.OFFSETS)
        xy[start:] += 1.5 * (jitter[(start + 3) % 4] - jitter[start % 4])
    if kind == "stationary-triple":
        xy.fill(0.0)
    if np.max(np.abs(xy)) > 28.0:
        raise ValueError("pan exceeds scene margin")
    return kind, (scene, clock.tolist(), start, xy)


def checkpoints(onset, lead):
    # Include the first distinguishable picture and the last observation
    # before a second loss. Use the same boundaries on every schedule.
    event = onset + lead
    return sorted(
        {
            onset - 1,
            onset,
            onset + 1,
            event - 1,
            event,
            event + 1,
            event + 2,
            event + 3,
            skip.pan.FRAMES - 1,
        }
    )


def replay(images, worker, programs, index, kind, *, development=False):
    desc = schedule(index, kind, development=development)
    _, onset, lead, _ = trajectory(index, development=development)
    return skip.replay_schedule(
        images, worker, programs, *desc, checks=checkpoints(onset, lead)
    )


def _prefixes(values, full, n):
    require(type(values) is list and len(values) == n and values[-1] == full)
    for value in values:
        digest(value)


def verify_case(row, programs, index, kind, *, development=False):
    """Reconstruct inputs and labels from the schedule before scoring."""
    require(
        row.keys()
        == {"inputs", "frames", "through", "info", "event", "offset", "results"}
    )
    scene, onset, lead, _ = trajectory(index, development=development)
    _, (_, clock, start, _) = schedule(index, kind, development=development)
    require(row["event"] == kind and row["info"] == scene)
    require(row["offset"] == clock and all(type(t) is int for t in row["offset"]))
    checks = checkpoints(onset, lead)
    require(row["frames"] == checks and all(type(t) is int for t in row["frames"]))
    require(row["through"].keys() == {"input", "replies"})
    require(row["inputs"].keys() == {"input", "replies", "labels"})
    digest(row["inputs"]["labels"])
    for key, values in row["through"].items():
        _prefixes(values, row["inputs"][key], len(checks))
    require(row["results"].keys() == set(programs) and len(programs) > 0)
    for entry in row["results"].values():
        require(entry.keys() == {"picture", "phase", "wrong", "ms", "through"})
        _prefixes(entry["through"], entry["picture"], len(checks))
        require(type(entry["phase"]) is str)
        require(entry["wrong"] == skip.wrong(entry["phase"], clock))
        require(all(type(t) is int for t in entry["wrong"]))
        v = entry["ms"]
        require(len(v) == skip.pan.FRAMES - start)
        require(all(type(t) in (int, float) and 0 <= t <= 255**2 for t in v))


def verify(rows, programs, index, *, development=False):
    """Identical causal inputs must produce identical outputs up to that draw."""
    require(set(rows) == set(PROBES))
    _, onset, lead, _ = trajectory(index, development=development)
    checks = checkpoints(onset, lead)
    output = {}
    for kind, row in rows.items():
        verify_case(row, programs, index, kind, development=development)
        require(row["inputs"]["labels"] == rows["steady"]["inputs"]["labels"])
        for j, frame in enumerate(checks):
            key = (frame, row["through"]["input"][j])
            value = (
                row["through"]["replies"][j],
                {
                    label: (r["through"][j], r["phase"][: frame + 1 - 7])
                    for label, r in row["results"].items()
                },
            )
            require(output.setdefault(key, value) == value)

    def same(left, right, frame):
        k = checks.index(frame)
        return rows[left]["through"]["input"][k] == rows[right]["through"]["input"][k]

    for kind in rows:
        require(same(kind, "steady", onset - 1))
        if kind != "stationary-triple" and not kind.startswith("moving-"):
            require(same(kind, "steady", onset + lead - 1))
    # The first apparent movement matches exactly. Checking both sides
    # protects against crediting a policy that always declares a skip.
    require(same("moving-start", "moving-twin", onset))
    require(not same("moving-start", "moving-twin", onset + 1))
    require(same("triple", "second-triple", onset + lead + 2))
    require(not same("triple", "second-triple", onset + lead + 3))


def paired(rows, route, left, right, delay=0):
    """Count both correct decisions and both retained through frame 31."""

    def score(row):
        t = skip.pan.FRAMES - len(row["results"][route]["ms"]) + delay
        require(t in range(7, skip.pan.FRAMES))
        return t, row["results"][route]["wrong"]

    first = second = both = retained = 0
    for scene in rows:
        a, x = score(scene[left])
        b, y = score(scene[right])
        require(a == b)
        first += int(a not in x)
        second += int(b not in y)
        both += int(a not in x and b not in y)
        retained += int(all(t < a for t in x + y))
    return first, second, both, retained
