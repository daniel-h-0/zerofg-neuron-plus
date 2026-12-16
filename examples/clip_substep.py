"""Summarize a paired mode 69/70 run on the original 720p F1 schedule.

The comparison uses the mode 69 reference CSV to check windows, targets,
controls and baseline outputs. No source images are needed for this step.
"""
import argparse
import csv
from hashlib import sha256
from pathlib import Path
import re

if __package__:
    from . import clip_reference_check as baseline
else:
    import clip_reference_check as baseline


def compare(ref, left, right):
    """Check one phase of a window and return paired totals."""
    baseline.check_phase(ref, left)
    a = sorted(left, key=lambda row: int(row["a"]))
    b = sorted(right, key=lambda row: int(row["a"]))
    if len(a) != len(b):
        raise ValueError("unpaired targets")
    better = worse = changed = 0
    for first, second in zip(a, b, strict=True):
        if first["mode"] != "69" or second["mode"] != "70":
            raise ValueError("wrong comparison")
        for field in first:
            if field not in ("mode", "absolute", "severe", "output") and first[field] != second[field]:
                raise ValueError(f"mismatched {field}")
        if not re.fullmatch("[0-9a-f]{64}", second["output"]):
            raise ValueError("missing mode 70 output hash")
        before, after = int(first["absolute"]), int(second["absolute"])
        severe = int(second["severe"])
        if not 0 <= severe <= 1280*720 or not severe*64 <= after <= 1280*720*3*255:
            raise ValueError("invalid score")
        if first["output"] == second["output"]:
            if before != after or first["severe"] != second["severe"]:
                raise ValueError("identical outputs with different scores")
        elif first["factor"] != "2":
            raise ValueError("change outside a single midpoint")
        else:
            changed += 1
        better += after < before
        worse += after > before
    return dict(
        **{k: ref[k] for k in ("center_s", "start", "category", "stride", "sample_stride",
                               "factor", "phase", "frames")},
        changed=changed, better=better, worse=worse,
        absolute_69=ref["absolute"], absolute_70=sum(int(row["absolute"]) for row in b),
        severe_69=ref["severe"], severe_70=sum(int(row["severe"]) for row in b),
        outputs_69=ref["outputs"],
        outputs_70=sha256("".join(row["output"] for row in b).encode("ascii")).hexdigest(),
    )


def paired(source):
    with baseline.REFERENCE.open(encoding="utf-8", newline="") as stream:
        refs = {baseline.key(row): row for row in csv.DictReader(stream)}
    if len(refs) != 176:
        raise ValueError("incomplete mode 69 reference")
    buckets = {key: {"69": [], "70": []} for key in refs}
    builds = set()
    with source.open(encoding="utf-8", newline="") as stream:
        for row in csv.DictReader(stream):
            key = baseline.key(row)
            if (row["file"] != baseline.SOURCE or row["height"] != "720" or row["count"] != "49"
                    or key not in buckets or row["mode"] not in ("69", "70")):
                raise ValueError("expected 720p modes 69 and 70 on the 20-second F1 schedule")
            builds.add((row["renderer"], row["receipt"]))
            buckets[key][row["mode"]].append(row)
    if len(builds) != 1:
        raise ValueError("expected one renderer and one scan")
    return [compare(ref, buckets[key]["69"], buckets[key]["70"]) for key, ref in refs.items()]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scores", type=Path, help="CSV from clip_reference_score.py with modes 69 70")
    parser.add_argument("output", type=Path, help="new comparison CSV")
    args = parser.parse_args()
    result = paired(args.scores)
    with args.output.open("x", encoding="utf-8", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=list(result[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(result)
