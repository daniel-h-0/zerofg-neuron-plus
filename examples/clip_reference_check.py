"""Compare a recording replay with the published F1 phase totals using only the CSV files."""
import argparse
import csv
from hashlib import sha256
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
REFERENCE = ROOT / "docs/progress/reference/f1.csv"
SOURCE = "21200a5ec34d342e3adea006fc7b9ffd44de89dbe71839f57ae102040dbc6a48"
KEY = ("start", "sample_stride", "factor", "phase")
METRICS = ("abs_hold", "abs_next", "abs_blend", "absolute",
           "severe_hold", "severe_next", "severe_blend", "severe")


def key(row):
    return tuple(int(row[k]) for k in KEY)


def check_phase(ref, rows):
    """Require each hidden target once and compare ordered hashes and aggregate errors."""
    start, stride, factor, phase = key(ref)
    rows = sorted(rows, key=lambda r: int(r["a"]))
    if [int(r["a"]) for r in rows] != list(range(start, start + 48, stride * factor)):
        raise ValueError(f"missing, repeated or misplaced pair at {key(ref)}")
    for row in rows:
        a = int(row["a"])
        if int(row["target"]) != a + stride * phase or int(row["b"]) != a + stride * factor:
            raise ValueError(f"wrong hidden frame or endpoint at {key(ref)}")
        for field in ("category", "stride", "quiet", "same", "rgba", "mode"):
            if row[field] != ref[field]:
                raise ValueError(f"{field} changed at {key(ref)}")
        if not re.fullmatch("[0-9a-f]{64}", row["output"]):
            raise ValueError("expected an output SHA-256")
    totals = {name: sum(int(r[name]) for r in rows) for name in METRICS}
    totals["frames"] = len(rows)
    for field in ("near", "pause"):
        totals[field] = sum(r[field] in ("first", "second") for r in rows)
    for field, controls in (("lower", ("abs_hold", "abs_blend")), ("lower_all", METRICS[:3])):
        totals[field] = sum(int(r["absolute"]) < min(int(r[k]) for k in controls) for r in rows)
    totals["outputs"] = sha256("".join(r["output"] for r in rows).encode("ascii")).hexdigest()
    for field, value in totals.items():
        if str(value) != ref[field]:
            raise ValueError(f"{field} changed at {key(ref)}")


def verify(scores):
    with REFERENCE.open(encoding="utf-8", newline="") as stream:
        reference = {key(r): r for r in csv.DictReader(stream)}
    if len(reference) != 176:
        raise ValueError("incomplete F1 reference")
    groups = {k: [] for k in reference}
    builds = set()
    with scores.open(encoding="utf-8", newline="") as stream:
        for row in csv.DictReader(stream):
            if (row["file"] != SOURCE or row["height"] != "720" or row["mode"] != "69"
                    or row["count"] != "49" or key(row) not in groups):
                raise ValueError("expected only the F1 mode 69 study at 720p")
            builds.add((row["renderer"], row["receipt"]))
            groups[key(row)].append(row)
    if len(builds) != 1:
        raise ValueError("expected one renderer and one scan")
    for k, ref in reference.items():
        check_phase(ref, groups[k])
    return sum(map(len, groups.values()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scores", type=Path, help="per-target CSV from clip_reference_score.py")
    print("Verified", verify(parser.parse_args().scores), "targets in 176 F1 phase groups.")
