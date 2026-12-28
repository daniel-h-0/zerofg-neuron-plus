#!/usr/bin/env python3
"""Paired RGB and severe-error totals. Tiles use the visible height of the last strip."""
import argparse
import csv
from collections import defaultdict
from pathlib import Path
import sys

FIELDS = ("targets changed wins losses mae0 mae1 percent mse0 mse1 severe0 severe1 "
          "fixed added net worst_tile clip_at_worst frame x y").split()


def summarize(rows):
    def total(key):
        return sum(int(row[key]) for row in rows)
    n = 3 * total("pixels")
    e0, e1 = total("e0"), total("e1")
    wins = sum(int(row["e1"]) < int(row["e0"]) for row in rows)
    losses = sum(int(row["e1"]) > int(row["e0"]) for row in rows)
    worst = max(rows, key=lambda row: float(row["worst_tile"]))
    if total("severe0") - total("fixed") + total("added") != total("severe1"):
        raise ValueError("inconsistent severe-pixel counts")
    return (len(rows), sum(int(row["changed"]) != 0 for row in rows), wins, losses,
            f"{e0 / n:.6f}", f"{e1 / n:.6f}", f"{(e1/e0-1)*100:+.4f}" if e0 else "",
            f"{total('q0') / n:.6f}", f"{total('q1') / n:.6f}",
            total("severe0"), total("severe1"), total("fixed"), total("added"),
            total("added") - total("fixed"), worst["worst_tile"], worst["clip"],
            int(worst["start"]) + int(worst["phase"]), worst["x"], worst["y"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scores", type=Path)
    parser.add_argument("--by", nargs="+", default=["height", "gap", "arm"],
                        choices=["height", "gap", "phase", "clip", "zone", "arm", "before_flags", "after_flags"])
    args = parser.parse_args()
    # Do not combine disjoint comparisons or count labeled pixels twice.
    if "arm" not in args.by:
        parser.error("--by requires arm")
    groups = defaultdict(list)
    with args.scores.open() as src:
        for row in csv.DictReader(src):
            if "zone" not in args.by and row["zone"] != "-1":
                continue
            groups[tuple(row[k] for k in args.by)].append(row)
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(args.by + FIELDS)
    for key in sorted(groups):
        out.writerow((*key, *summarize(groups[key])))


if __name__ == "__main__":
    main()
