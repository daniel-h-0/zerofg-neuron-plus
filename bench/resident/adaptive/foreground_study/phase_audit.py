#!/usr/bin/env python3
"""Audit full-frame comparisons and report RGB and severe losses at each phase."""
import argparse
from collections import defaultdict
import csv
from pathlib import Path
import sys

from summary import FIELDS, summarize


def check(row):
    numbers = ("height gap start phase before_flags after_flags pixels changed e0 e1 q0 q1 "
               "severe0 severe1 fixed added x y").split()
    for field in numbers:
        row[field] = int(row[field])
    h, gap, start, phase = (row[k] for k in ("height", "gap", "start", "phase"))
    if not row["clip"] or h not in (720, 1080) or gap not in (2, 3, 4) or start < 0 or not 0 < phase < gap:
        raise ValueError("invalid clip, height, gap, start or phase")
    n, changed = row["pixels"], row["changed"]
    if n != h * (h * 16 // 9) or not 0 <= changed <= n:
        raise ValueError("incorrect full-frame pixel counts")
    for arm in "01":
        e, q, severe = (row[k + arm] for k in ("e", "q", "severe"))
        if not (0 <= severe <= n and 64 * severe <= e <= 765 * n and
                e <= q <= 255 * e and e * e <= 3 * n * q):
            raise ValueError("invalid RGB or severe totals")
    fixed, added = row["fixed"], row["added"]
    if not (0 <= fixed <= row["severe0"] and 0 <= added <= n - row["severe0"] and
            fixed + added <= changed and row["severe0"] - fixed + added == row["severe1"]):
        raise ValueError("inconsistent fixed and added counts")
    if abs(row["e1"] - row["e0"]) > changed * 765 or abs(row["q1"] - row["q0"]) > changed * 765 * 255:
        raise ValueError("error change exceeds changed pixels")
    best, worst = float(row["best_tile"]), float(row["worst_tile"])
    x, y = row["x"], row["y"]
    located = 0 <= x < h * 16 // 9 and 0 <= y < h and x % 32 == 0 and y % 32 == 0
    delta = (row["e1"] - row["e0"]) / (3 * n)
    if not (-255 <= best <= 0 <= worst <= 255 and best - 1e-6 <= delta <= worst + 1e-6 and
            (located if worst else x == y == -1)):
        raise ValueError("invalid tile range or witness")
    return row["clip"], h, gap, start, phase


def load(paths, arm):
    targets = {}
    pairs = defaultdict(set)
    for path in paths:
        count = 0
        with path.open(newline="") as stream:
            for line, row in enumerate(csv.DictReader(stream), start=2):
                if row.get("zone") != "-1" or row.get("arm") != arm:
                    continue
                try:
                    key = check(row)
                except (KeyError, TypeError, ValueError) as exc:
                    raise ValueError(f"{path}:{line} {exc}") from exc
                if key in targets:
                    raise ValueError(f"{path}:{line} duplicate target {key}")
                targets[key] = row
                pairs[key[:-1]].add(key[-1])
                count += 1
        if not count:
            raise ValueError(f"{path} has no full-frame rows for {arm}")
    for pair, phases in pairs.items():
        missing = set(range(1, pair[2])) - phases
        if missing:
            raise ValueError(f"{pair} missing phases {sorted(missing)}")
    return targets


def verify_reference(targets, reference):
    for key in sorted(targets.keys() ^ reference.keys()):
        raise ValueError(f"different target sets, first difference {key}")
    for key, row in targets.items():
        for field in ("before_flags", "e0", "q0", "severe0"):
            if reference[key][field] != row[field]:
                raise ValueError(f"{key} {field} differs from frozen control")


def report(targets, output, gate=None):
    groups = defaultdict(list)
    for (_, h, gap, _, phase), row in targets.items():
        groups[h, gap, phase].append(row)
    writer = csv.writer(output, lineterminator="\n")
    writer.writerow(["height", "gap", "phase", "rgb_delta", "phase_ok", "targets_worse", *FIELDS])
    passed = True
    for key, rows in sorted(groups.items()):
        rgb = sum(r["e1"] - r["e0"] for r in rows)
        severe = sum(r["severe1"] - r["severe0"] for r in rows)
        ok = rgb <= 0 and severe <= 0
        worse = sum(r["e1"] > r["e0"] or r["severe1"] > r["severe0"] for r in rows)
        writer.writerow([*key, rgb, int(ok), worse, *summarize(rows)])
        if (gate == "phase" and not ok) or (gate == "target" and worse):
            passed = False
    return passed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scores", nargs="+", type=Path)
    parser.add_argument("--arm", default="candidate")
    parser.add_argument("--reference", nargs="+", type=Path,
                        help="require the same targets and before scores as these CSVs")
    parser.add_argument("--gate", choices=("phase", "target"),
                        help="exit 1 on a higher total RGB error or severe count per phase or target")
    args = parser.parse_args()
    try:
        targets = load(args.scores, args.arm)
        if args.reference:
            verify_reference(targets, load(args.reference, args.arm))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    return 0 if report(targets, sys.stdout, args.gate) else 1


if __name__ == "__main__":
    sys.exit(main())
