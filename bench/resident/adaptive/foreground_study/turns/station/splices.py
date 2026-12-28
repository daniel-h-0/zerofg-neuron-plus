"""Station edit and surrounding motion with two hidden transition times."""

import argparse
import json
from pathlib import Path
import sys

import station

CAMERAS = ("pan", "walk", "turn", "brake")
SCHEDULE = "5866df483d3e8772d34f9dcef559b6938d077e9e85fd78c27a82fbb4e60de838"
PACKETS = "d85230b5752b17556976ec35c1e39d7a987acec90658d871f8f913c0516436b1"


def layout():
    rows = []
    for i, first in enumerate(CAMERAS):
        for j, second in enumerate(CAMERAS):
            if i == j:
                continue
            for gap in (2, 3, 4):
                for stride in (1, 2):
                    step = gap * stride
                    # Both histories have an entire interval of native motion
                    # before and after each endpoint, even at the largest step.
                    index = 2 * (gap - 2) + stride - 1
                    a = 8 + (index + 2 * i + j) % 7
                    b = 14 - (index + 2 * j + i) % 7
                    sequence = [(first, a - step), (first, a), (second, b), (second, b + step)]
                    for slot, role in enumerate(("before", "edit", "after")):
                        ca, start = sequence[slot]
                        cb, stop = sequence[slot + 1]
                        # Immediately after A, or immediately before B.
                        early = [[cb, stop - (gap - t) * stride] for t in range(1, gap)]
                        late = [[ca, start + t * stride] for t in range(1, gap)]
                        rows.append(dict(
                            id=len(rows), slot=slot, role=role, gap=gap, stride=stride,
                            left=[ca, start], right=[cb, stop], early=early, late=late,
                            elapsed_ns=(step * 1_000_000_000 + 15) // 30,
                        ))
    return rows


def packets(original):
    """Reuse the native clip digests, so no second image store is needed."""
    if station.sha(original) != station.PACKETS:
        raise ValueError("Wrong native input manifest")
    index = {}
    for row in json.loads(original):
        indices = (row["left"], row["right"], *row["targets"])
        for i, entry in zip(indices, row["rgbas"], strict=True):
            if index.setdefault((row["camera"], i), entry) != entry:
                raise ValueError("Inconsistent native frame digest")

    def digests(block):
        return [index[tuple(frame)] for frame in block]

    return [dict(**row,
                 endpoints=digests((row["left"], row["right"])),
                 early_hashes=digests(row["early"]), late_hashes=digests(row["late"]))
            for row in layout()]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--original", type=Path, help="add image hashes from the native packets.json")
    opts = parser.parse_args()
    result = station.encoded(layout(), SCHEDULE)
    if opts.original:
        result = station.encoded(packets(opts.original.read_bytes()), PACKETS)
    sys.stdout.buffer.write(result)


if __name__ == "__main__":
    main()
