"""Count genuine first arrivals and the matched acceleration independently.

A run of three isolated skips, or a catch-up after a stall, is not an
initial four-tick step. Validate the schedules before using the votes.
Report the complete population alongside a subset fixed by Lark's prefix.
"""

from typing import NamedTuple

import numpy as np

import cove_control
import finch_control
import kestrel_control
import lark_control
import recurrent_skip as skip
import reef_control
import surf_control
import wake_control
import wren_control
from recurrent_checks import require

LEGACY = (
    surf_control,
    wake_control,
    reef_control,
    cove_control,
    finch_control,
    wren_control,
    lark_control,
)
REFERENCE = "lark_worker"


class Pair(NamedTuple):
    group: str
    index: int
    start: int
    gap: int
    loss: dict
    speed: dict


def _clock(row, arm, start):
    result = row["results"][arm]
    require(len(result["ms"]) == 32 - start)
    require(result["wrong"] == skip.wrong(result["phase"], row["offset"]))
    return result["phase"]


def check_pair(module, group, rows, index, arms):
    loss, speed = rows[index : index + 2]
    a, b = (module.schedule(group, i) for i in (index, index + 1))
    label, (info, offset, start, xy) = a
    other, (scene, clock, when, motion) = b
    require(label in ("double", "triple") and other == label + "-speed")
    require((info, start) == (scene, when) and np.array_equal(motion, xy))
    for row, (event, (expected, times, _, _)) in zip(
        (loss, speed), (a, b), strict=True
    ):
        require((row["event"], row["info"], row["offset"]) == (event, expected, times))
    gap = 3 if label == "triple" else 2
    require(clock == list(range(32)) and offset[:start] == clock[:start])
    require(offset[start] - offset[start - 1] == gap + 1)
    require(loss["inputs"]["labels"] == speed["inputs"]["labels"])
    require(loss["inputs"]["input"] != speed["inputs"]["input"])
    for arm in arms:
        prefix = start - 7
        require(_clock(loss, arm, start)[:prefix] == _clock(speed, arm, start)[:prefix])
    return Pair(group, index, start, gap, loss, speed)


def collect(data, arms, *, fresh=False):
    require(REFERENCE in arms)
    pairs = []
    for module in (kestrel_control,) if fresh else LEGACY:
        for group in module.BANKS:
            count = module.COUNTS[group] if fresh else module.COUNT
            require(len(data[group]) == count)
            for index in range(count):
                event, _ = module.schedule(group, index)
                if event in ("double", "triple"):
                    pairs.append(check_pair(module, group, data[group], index, arms))
    require(
        [sum(p.gap == n for p in pairs) for n in (2, 3)]
        == ([80, 80] if fresh else [136, 274])
    )
    return pairs


def clean(pair):
    return not any(t < pair.start for t in pair.loss["results"][REFERENCE]["wrong"])


class Counts(NamedTuple):
    pairs: int
    skip: int
    speed: int
    joint: int
    retained: int
    earlier_misses: int


def counts(pairs, arm):
    """Retained means both cases have correct clocks from the event through drain."""
    total = lost = fast = both = held = prior = 0
    for pair in pairs:
        t = pair.start
        a, b = (x["results"][arm]["wrong"] for x in (pair.loss, pair.speed))
        total += 1
        lost += t not in a
        fast += t not in b
        both += t not in a and t not in b
        held += not any(i >= t for i in a + b)
        prior += any(i < t for i in a + b)
    return Counts(total, lost, fast, both, held, prior)


def changes(rows, before, after):
    """Count transitions on the same arrivals. A net gain can hide new misses."""
    gains = losses = earlier = last = changed = 0
    for row in rows:
        a, b = (row["results"][arm] for arm in (before, after))
        t = 32 - len(a["ms"])
        require(len(a["ms"]) == len(b["ms"]))
        old, new = set(a["wrong"]), set(b["wrong"])
        gains += sum(i >= t for i in old - new)
        losses += sum(i >= t for i in new - old)
        earlier += sum(i < t for i in new - old)
        last += 31 in new - old
        changed += a["phase"] != b["phase"]
    return gains, losses, earlier, last, changed
