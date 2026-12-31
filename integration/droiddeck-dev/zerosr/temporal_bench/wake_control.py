"""Two repeats on patches disjoint from the earlier disruption studies."""

import surf_control as previous

# Use the same camera path and clock as Drift and Cross. These rows of
# the deterministic tile order share no patch ID with the older clips.
BANKS = ("advance", "rotate")
PARENTS = ("drift", "cross")
INDICES = (
    48,
    49,
    50,
    51,
    52,
    53,
    54,
    55,
    56,
    57,
    58,
    59,
    573,
    574,
    578,
    584,
    585,
    588,
    589,
    590,
    593,
    594,
    597,
    598,
    601,
    608,
    610,
    612,
    614,
    615,
    620,
    621,
    623,
    627,
    628,
    631,
    634,
    637,
    640,
    644,
    645,
    647,
    653,
    655,
    657,
    659,
    661,
    668,
)
COUNT = previous.COUNT
PER_SET = previous.PER_SET
skip = previous.skip


def schedule(group, i):
    n = BANKS.index(group)
    event, (info, clock, start, positions) = previous.schedule(PARENTS[n], i)
    idx = INDICES[(n * COUNT + i) // PER_SET]
    info["ids"] = skip.tile_order()[idx].tolist()
    return event, (info, clock, start, positions)
