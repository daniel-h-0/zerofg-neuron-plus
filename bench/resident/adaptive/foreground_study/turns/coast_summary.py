"""Cross-check the two histories on identical endpoints and hidden phases."""
import argparse
import csv
from pathlib import Path

import coast


def read(paths):
    records = {}
    for p in paths:
        with p.open(newline="") as stream:
            for row in csv.DictReader(stream):
                key = row["scene"], int(row["height"]), int(row["clock"]), row["pair"], int(row["phase"])
                scene, height, clock, _, _ = key
                if key in records or scene not in coast.PINS or height not in (720, 1080) or clock not in (0, 1):
                    raise ValueError("Duplicate phase or unknown scene, height or clock")
                records[key] = row
    if not records:
        raise ValueError("No measurements")
    return records


def summarize(scene, height, records):
    for gap in (2, 3, 4):
        rows = []
        cuts = 0
        active = []
        for pair in coast.pairs():
            if pair["gap"] != gap:
                continue
            for phase in range(1, gap):
                a, b = (records.pop((scene, height, mode, pair["pair"], phase)) for mode in (0, 1))
                for clock, row in enumerate((a, b)):
                    if any(row[k] != str(v) for k, v in pair.items()):
                        raise ValueError("Unexpected schedule")
                    if int(row["elapsed_ns"]) != round(1e9/pair["fps"])*clock:
                        raise ValueError("Unexpected period")
                    if int(row["tick"]) != pair["left"]+phase:
                        raise ValueError("Unexpected target")
                if any(a[k] != b[k] for k in ("crc_a", "crc_b", "crc_truth")):
                    raise ValueError("Different endpoints or targets")
                if int(a["accelerated"]):
                    raise ValueError("Unclocked sequence used the clock")
                if int(b["accelerated"]) and phase == 1:
                    active.append(pair["slot"])
                rows.append((a, b))
                cuts += int(phase == 1 and int(b["flags"]) & 8 != 0)
        changed = [(a, b) for a, b in rows if a["sha_pred"] != b["sha_pred"]]
        lost = {metric: sum(int(b[metric]) > int(a[metric]) for a, b in changed)
                for metric in coast.METRICS}
        size = 3*height*(height*16//9)*len(rows)
        costs = [sum(int(pair[mode]["rgb"]) for pair in rows)/size for mode in (0, 1)]
        yield dict(scene=scene, height=height, gap=gap, cuts=cuts, phases=len(rows),
                   changed=len(changed), active=active, unclocked=round(costs[0], 6),
                   clocked=round(costs[1], 6), losses=lost)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scores", type=Path, nargs="+")
    args = parser.parse_args()
    data = read(args.scores)
    for name, h in sorted({k[:2] for k in data}):
        for result in summarize(name, h, data):
            print(result)
    if data:
        raise ValueError("Unmatched scores")
