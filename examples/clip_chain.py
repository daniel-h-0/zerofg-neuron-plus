"""Compare adjacent mode runs for the same input window, without the recording.

Pass two or more clip_quality.py receipts recorded with --trace. This checks
the score logs. Use clip_quality.py verify to reproduce the actual pixels.
"""
import argparse
import csv
import json
import math
from pathlib import Path

if __package__:
    from .clip_quality import require, unpack
else:
    from clip_quality import require, unpack


# Maximum camera shape supported on each side of a camera comparison.
CAMERAS = {58: (3, 4), 60: (4, 5), **{i: (5, 5) for i in range(63, 72)}}
FIELDS = ("frame gap phase mode cut sheets stripes valid guide projected shape ratio relative radius "
          "tx ty scale roll qx qy bx by abs sq edge center large changed scroll scroll_x scroll_y "
          "coats translation").split()


def validate(r, expected, pixels):
    label = expected
    require(r and None not in r and None not in r.values(), label)
    q = {f: (float(r[f]) if 11 <= i < 22 else int(r[f])) for i, f in enumerate(FIELDS)}
    require(tuple(q[f] for f in FIELDS[:4]) == expected and
            all(math.isfinite(q[f]) for f in FIELDS[11:22]), label)
    require(all(q[f] in (0, 1) for f in FIELDS[4:10] + ["scroll", "coats", "translation"]) and
            q["projected"] <= q["guide"] <= q["valid"] and
            q["scroll"] + q["sheets"] + q["stripes"] + q["valid"] <= 1 and
            q["translation"] <= q["valid"] - q["projected"] and
            # The baseline may itself translate even if we do not score it as a candidate.
            (q["mode"] >= 55 or not q["translation"]) and
            (not q["translation"] or q["tx"] or q["ty"]), label)
    a, ss, edge, center, large, changed = (q[k] for k in FIELDS[22:28])
    require(min(a, ss, edge, center, large, changed) >= 0 and
            max(edge, center) <= 765*pixels//4 and edge + center <= a <= 765*pixels and
            max(large, changed) <= pixels and large*64 <= a and large*4096 <= ss and
            a*a <= 3*pixels*ss and a <= ss <= 255*a, label)
    return q


def check_camera(a, b, candidate):
    """Changing a camera model must preserve the earlier rendering decisions."""
    previous, current = CAMERAS[candidate]
    fixed = ("sheets", "stripes", "scroll", "scroll_x", "scroll_y", "coats")
    require(all(a[k] == b[k] for k in fixed) and
            0 <= a["shape"] <= previous and 0 <= b["shape"] <= current,
            "unexpected earlier exit or model")
    if candidate == 71:
        # A second layer is allowed only on the single midpoint. It may
        # follow a scrolling or translated background. The estimator is fixed.
        require(all(a[k] == b[k] for k in FIELDS[4:22]+FIELDS[28:]) and
                (not b["changed"] or (b["gap"] == 2 and not any(
                    b[k] for k in ("cut", "sheets", "stripes", "projected")))),
                "change outside a mode 71 midpoint")
        return
    if candidate in (69, 70):
        # These traces have no source clock. 69 must match 68 exactly.
        # Mode 70 may change only a single halfway picture, with the
        # same cut, camera, layer and overlay decisions as 69.
        require(all(a[k] == b[k] for k in FIELDS[4:22]+FIELDS[28:]) and
                (not b["changed"] or (candidate == 70 and b["gap"] == 2 and
                 not any(b[k] for k in ("cut", "scroll", "sheets", "stripes", "translation", "projected")))),
                "change outside a local midpoint")
    elif candidate == 66:
        require(all(a[k] == b[k] for k in FIELDS[4:22]+FIELDS[28:]) and
                (not b["changed"] or not any(b[k] for k in
                 ("cut", "valid", "scroll", "sheets", "stripes"))), "change outside local blend")
    elif not (a["valid"] or b["valid"]):
        # Mode 63 can also reweight a stationary HUD on the local path.
        local = candidate == 63 and not any(b[k] for k in ("cut", "sheets", "stripes", "scroll"))
        require(a["cut"] == b["cut"] and (local or not b["changed"]), "no camera or local HUD")
    if candidate >= 60 and a["translation"] and b["translation"]:
        require(all(a[k] == b[k] for k in ("tx", "ty", "guide", "cut")) and
                not b["changed"], "changed common translation")


def read(receipt):
    settings, _, trace = unpack(receipt)
    require(trace is not None, "use record --trace for every comparison")
    height, gap, count, candidate = (settings[k] for k in ("height", "gap", "frames", "candidate"))
    require(settings["schema"] == 1 and height in (720, 1080) and gap in (2, 3, 4)
            and gap < count <= 37 and 44 <= candidate <= 71, "invalid clip settings")
    for key in ("renderer", "input_sha256"):
        value = settings[key]
        require(len(value) == 64 and set(value) <= set("0123456789abcdef"), key)
    rows = csv.DictReader(trace.splitlines())
    require(rows.fieldnames == FIELDS, "unexpected scorer columns")
    pixels = height * (height*16//9)
    sides = ([], [])
    # A partial final interval still has a complete score block. Validate
    # the extra slots, but keep them out of both the totals and rankings.
    for start in range(0, count-1, gap):
        blocks = ([], [])
        for side, mode in enumerate((candidate-1, candidate)):
            for phase in range(1, gap):
                key = (start, gap, phase, mode)
                row = next(rows, None)
                q = validate(row, key, pixels)
                if phase > 1:
                    require(all(q[k] == blocks[side][0][k] for k in FIELDS[4:22]+FIELDS[28:]),
                            (key, "inconsistent pair decisions"))
                blocks[side].append(q)
                sides[side].append(row)
        for a, b in zip(*blocks):
            require(not a["changed"], "nonzero baseline")
            if not b["changed"]:
                require(all(a[k] == b[k] for k in FIELDS[22:27]), "unchanged pixels with different errors")
            if candidate in CAMERAS:
                check_camera(a, b, candidate)
    require(next(rows, None) is None, "extra score rows")
    return settings, sides


def same_side(old, new):
    # 'changed' is measured against the other image in each comparison.
    # Candidate N becomes the zero-change reference for comparison N+1.
    require(len(old) == len(new), "different row counts")
    for a, b in zip(old, new):
        for field in FIELDS:
            if field != "changed":
                require(a[field] == b[field], (a["frame"], a["gap"], a["phase"], a["mode"], field))


def path(row):
    for flag in ("cut", "sheets", "stripes", "scroll", "translation", "projected", "guide", "valid"):
        if int(row[flag]):
            return flag
    return "other"


def summary(sides, height):
    """Always compare complete support. Ties can still have different pixels."""
    a, b = sides
    require(len(a) == len(b) and a, "different or empty samples")
    scale = 3*height*(height*16//9)
    diff = [int(y["abs"])-int(x["abs"]) for x, y in zip(a, b)]
    first = [i for i, r in enumerate(a) if int(r["phase"]) == 1]
    values = dict(pairs=len(first), images=len(a),
                  path_changes=sum(path(a[i]) != path(b[i]) for i in first),
                  cut_changes=sum(a[i]["cut"] != b[i]["cut"] for i in first),
                  changed=sum(int(y["changed"]) > 0 for y in b),
                  pixels_changed=sum(int(y["changed"]) for y in b),
                  better=sum(d < 0 for d in diff), worse=sum(d > 0 for d in diff))
    for key, data in (("before", a), ("after", b)):
        values[f"abs_{key}"] = sum(int(y["abs"]) for y in data)
        values[f"severe_{key}"] = sum(int(y["large"]) for y in data)
        values[f"sq_{key}"] = sum(int(y["sq"]) for y in data)
    for name, pick in (("best", min), ("worst", max)):
        i = pick(range(len(a)), key=diff.__getitem__)
        values[name] = diff[i] / scale
        for k in ("frame", "gap", "phase"):
            values[f"{name}_{k}"] = int(a[i][k])
    return values


def compare(receipts):
    """Check one window at a time. Each scorer may have a different build."""
    require(len(receipts) >= 2, "need at least two overlapping comparisons")
    results = []
    previous = None
    for receipt in receipts:
        settings, sides = read(receipt)
        if previous is not None:
            prior, common = previous
            require(settings["candidate"] == prior["candidate"]+1, "use consecutive candidates")
            require(all(settings[k] == prior[k] for k in ("height", "gap", "frames", "input_sha256")),
                    "different input or displayed window")
            same_side(common, sides[0])
        previous = settings, sides[1]
        shown = [[row for row in side if int(row["frame"])+int(row["phase"]) < settings["frames"]]
                 for side in sides]
        results.append(dict(**settings, **summary(shown, settings["height"])))
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("receipts", nargs="+", type=Path)
    print(json.dumps(compare(parser.parse_args().receipts), indent=2, allow_nan=False))
