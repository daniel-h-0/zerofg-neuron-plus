"""Check the native replay table against the frozen schedule and summarize full-frame errors."""
import argparse
from collections import defaultdict
import csv
import json
from pathlib import Path

from replay import LABELS
import station


def report(manifest, scores):
    raw = manifest.read_bytes()
    if station.sha(raw) != station.PACKETS:
        raise ValueError("Wrong Station packet manifest")
    groups = defaultdict(list)
    with scores.open(newline="") as stream:
        table = csv.DictReader(stream)
        for item in json.loads(raw):
            for phase, target in enumerate(item["rgbas"][2:], 1):
                for label in LABELS:
                    r = next(table, None)
                    if (not r or r["zone"] != label or int(r["id"]) != item["id"]
                            or int(r["phase"]) != phase or r["camera"] != item["camera"]
                            or int(r["slot"]) != item["slot"] or int(r["gap"]) != item["gap"]
                            or int(r["time_ns"]) != item["elapsed_ns"]
                            or int(r["edit"]) != item["change"] or r["crc_truth"] != target["crc"]
                            or (r["crc_a"], r["crc_b"]) != tuple(a["crc"] for a in item["rgbas"][:2])):
                        raise ValueError(f"Wrong score for pair {item['id']}, phase {phase}, {label}")
                    if label != "all":
                        continue
                    if int(r["pixels"]) != station.PIXELS:
                        raise ValueError("Unexpected frame size")
                    groups["all"].append(r)
                    groups[item["camera"]].append(r)
                    if item["change"]:
                        groups["edit"].append(r)
                    else:
                        groups["continuous"].append(r)
                        groups["warm" if item["slot"] else "cold"].append(r)
        if next(table, None) is not None:
            raise ValueError("Extra score rows")

    print("group pairs cuts phases RGB_MAE severe temporal_severe gradient_severe")
    for group, rows in sorted(groups.items()):
        first = [r for r in rows if r["phase"] == "1"]
        cuts = sum(bool(int(r["flags"]) & 8) for r in first)
        mae = sum(int(r["rgb"]) for r in rows) / (3 * station.PIXELS * len(rows))
        counts = [sum(int(r[k]) for r in rows) for k in ("severe", "flicker", "edges")]
        print(group, len(first), cuts, len(rows), f"{mae:.6f}", *counts)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("scores", type=Path)
    args = parser.parse_args()
    report(args.manifest, args.scores)
