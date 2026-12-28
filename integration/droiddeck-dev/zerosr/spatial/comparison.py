#!/usr/bin/env python3
"""Validate and compare the common cases of a spatial/qualify.py run."""
import argparse
import json
import math
from pathlib import Path
import statistics

FIELDS = ["err", "flick2", "detail"]
CURVES = {"fsr": (0, 1, 20, 40, 60, 75, 100),
          "gpu": (0, 5, 10, 20, 40, 60, 80, 100),
          "previous": (0, 10, 20, 40, 60, 80, 100),
          "npu": (0, 5, 10, 20, 40, 60, 80, 100)}


def levels_for(family, names):
    # The original GPU sweep predates the 5% sample. Keep its actual
    # intervals for reproducing historical matches.
    if family == "gpu" and "gpu5" not in names:
        return tuple(k for k in CURVES[family] if k != 5)
    return CURVES[family]


def compact(source, region="all"):
    """Keep one record per scene, size, mode and arm. Reject partial runs."""
    temporal = "post" in source
    if temporal and (source["post"] != 20 or "gpu" in source or "npu" in source):
        raise ValueError("expected just the common display sharpening")
    settings = ("post",) if temporal else ("gpu", "npu")
    data = {key: source[key] for key in ("frames", "sha256", "seeds", *settings)}
    modes = ("rgss",) if temporal else ("raw", "aa")
    if "coverage" in source:
        if not temporal or source["coverage"] != 2:
            raise ValueError("expected 2x2 coverage with the accumulator")
        data["coverage"] = 2
        modes = ("rgss_aa",)
    presets = () if temporal else (("gpu", data["gpu"]), ("npu", data["npu"]), ("previous", 20))
    if not data["seeds"] or set(data["seeds"]) != set(source["scores"]):
        raise ValueError("source scenes do not match the reported seeds")
    individual = "fps" in source
    if individual:
        rates = source["fps"]
        if (not isinstance(rates, dict) or rates.keys() != data["seeds"].keys()
                or any(type(rate) is not int or rate <= 0 for rate in rates.values())):
            raise ValueError("expected a camera rate for each motion case")
        data["fps"] = rates
    required = {"plain", "base", "lite", "gpu"}
    if not temporal:
        required.update(("gsr", "fsr20", "fsr75"))
    if "reference" in data["sha256"]:
        required.add("npu")
    if "previous" in data["sha256"]:
        required.add("previous")
    values = {}
    mask, names = None, None
    for scene, cases in source["scores"].items():
        if mask is None or individual:
            mask = set(cases)
            shapes = set(k.rsplit("-", 1)[0] for k in cases)
            if individual and len(shapes) != 1:
                raise ValueError("each motion case requires exactly one size")
            if not shapes or mask != {f"{s}-{m}" for s in shapes for m in modes}:
                raise ValueError("expected one input per size for each of " + ", ".join(modes))
        if mask != set(cases):
            raise ValueError("sizes differ across scenes")
        values[scene] = {}
        for size, arms in cases.items():
            if names is None:
                names = set(arms)
                if temporal and names - {"full"} != required:
                    raise ValueError("unexpected set of temporal techniques")
                if not required <= names:
                    raise ValueError("missing technique")
                for method in CURVES:
                    series = {method+str(n) for n in levels_for(method, names)}
                    if method == "npu" and (series | {"npu"}) & names and "reference" not in data["sha256"]:
                        raise ValueError("missing NPU reference")
                    if method == "previous" and (series | {"previous"}) & names and "previous" not in data["sha256"]:
                        raise ValueError("missing previous chain")
                    if (series-required) & names and not series <= names:
                        raise ValueError("partial sharpness curve")
            if names != set(arms):
                raise ValueError("techniques differ across cases")
            if not all(region in score for score in arms.values()):
                if region == "all" or any(region in score for score in arms.values()):
                    raise ValueError("inconsistent mask for "+region)
                continue
            shares = {score[region]["share"] for score in arms.values()}
            if len(shares) != 1 or min(shares) <= 0:
                raise ValueError("techniques cover different pixels")
            if region == "all" and min(shares) != (data["frames"]-14)*1920*1080:
                raise ValueError("unexpected number of scored frames or pixels")
            scores = {name: [score[region][k] for k in FIELDS] for name, score in arms.items()}
            if any(min(row[:2]) <= 0 or not all(map(math.isfinite, row)) for row in scores.values()):
                raise ValueError("undefined comparison")
            for key, setting in presets:
                preset = key+str(setting)
                if preset in scores and scores[preset] != scores[key]:
                    raise ValueError("preset and sampled curve disagree")
            values[scene][size] = scores
    return dict(**data, region=region, fields=FIELDS, values=values)


def matched(arms, family, target):
    """Linear interpolation within adjacent slider settings. Count only unique crossings."""
    levels = levels_for(family, arms)
    points = [arms.get(family+str(k)) for k in levels]
    if any(row is None for row in points):
        return None
    matches = [row for row in points if row[2] == target]
    for level, lo, hi in zip(levels, points, points[1:]):
        # Zero skips RCAS. There is no slider position between off and 1.
        if family == "fsr" and level == 0:
            continue
        if min(lo[2], hi[2]) < target < max(lo[2], hi[2]):
            t = (target-lo[2]) / (hi[2]-lo[2])
            matches.append([(1-t)*x + t*y for x, y in zip(lo, hi)])
    return matches[0] if len(matches) == 1 else None


def compare(rows, name, reference, family=None):
    """Equal weight per scene and size. Positive detail delta means more contrast."""
    diffs = []
    for arms in rows:
        base = arms[reference]
        test = matched(arms, family, base[2]) if family else arms[name]
        if test is not None:
            diffs.append((test[0]/base[0]-1, test[1]/base[1]-1, test[2]-base[2]))
    if not diffs:
        return None
    return dict(cases=len(diffs), lower_error=sum(v[0] < 0 for v in diffs),
                lower_motion=sum(v[1] < 0 for v in diffs),
                delta=[round(100*statistics.mean(v), 3) for v in zip(*diffs)])


def show(data, reference="plain"):
    for kind in ("raw", "aa", "rgss", "rgss_aa"):
        cases = [case for scene in data["values"].values()
                 for shape, case in scene.items() if shape.endswith("-"+kind)]
        if not cases:
            continue
        print(kind, data["region"], len(cases), "cases. Changes in luma RMS %, motion RMS %, detail points")
        for name in ("base", "lite", "full", "gsr", "fsr20", "fsr75", "previous0", "previous", "gpu", "npu"):
            if name in cases[0] and name != reference:
                print(f"{name:>9} vs {reference:<9}", *compare(cases, name, reference)["delta"])
        for family, targets in (("gpu", ("fsr20", "fsr75", "previous", "npu")),
                                ("npu", ("fsr20", "fsr75", "previous", "gpu")),
                                ("previous", ("gpu", "npu")),
                                ("fsr", ("gpu", "npu"))):
            for target in targets:
                if target in cases[0]:
                    result = compare(cases, None, target, family)
                    if result:
                        print(f"{family:>9} at {target:<9}", *result["delta"][:2],
                              f'({result["cases"]}/{len(cases)} crossings)')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path)
    p.add_argument("--save", type=Path, help="save compact JSON for one region")
    p.add_argument("--region", default="all")
    p.add_argument("--against", default="plain")
    args = p.parse_args()
    raw = json.loads(args.source.read_text())
    if "scores" in raw:
        data = compact(raw, args.region)
    else:
        data = raw
        if data["fields"] != FIELDS or data["region"] != args.region:
            p.error("report contains different fields or region")
    show(data, args.against)
    if args.save:
        with args.save.open("x") as f:
            json.dump(data, f, allow_nan=False, separators=(",", ":"))
            f.write("\n")


if __name__ == "__main__":
    main()
