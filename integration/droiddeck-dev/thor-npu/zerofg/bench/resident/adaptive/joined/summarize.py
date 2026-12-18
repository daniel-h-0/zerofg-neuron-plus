"""Aggregate a joined replay by motion, preserving each region and phase."""
import argparse
import json
import math
from pathlib import Path


def midpoint_residual(display_jump, real_jump):
    # For signed RGB errors a, m, b, the mean squared step across the
    # two intervals equals ((b-a)/2)^2 + (m-(a+b)/2)^2. Pool before sqrt.
    return math.sqrt(max(0., display_jump**2 - real_jump**2/4))


def summarize(report, mode, scene):
    groups = report["scenes"][scene]["groups"]
    for variant, runs in report["results"].items():
        for name, run in runs.items():
            case = name.removeprefix(scene+"-")
            if case == name:
                continue
            for region, item in run["midpoints"][str(mode)]["scores"].items():
                if len(item["pairs"]) != len(groups):
                    raise ValueError("pair count mismatch")
                for group in dict.fromkeys(groups):
                    rows = [r for g, r in zip(groups, item["pairs"]) if g == group]
                    values = {}
                    for key in rows[0]:
                        xs = [r[key] for r in rows]
                        if key.endswith("_jump"):
                            values[key] = math.sqrt(sum(x*x for x in xs)/len(xs))
                        elif key.endswith("severe"):
                            values[key] = 100*sum(xs)/(len(xs)*item["pixels"])
                        else:
                            values[key] = sum(xs)/len(xs)
                    values["mid_residual"] = midpoint_residual(values["display_jump"], values["real_jump"])
                    yield (group, region, case, variant), values


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("report", type=Path)
    p.add_argument("scene", choices=("render", "forward", "reverse"))
    p.add_argument("--mode", default="70")
    p.add_argument("--group")
    args = p.parse_args()
    data = json.loads(args.report.read_text(encoding="utf8"))
    print("motion region input variant realMAE midMAE blendMAE holdMAE realJump displayJump midResidual severe% new% fixed% changed%")
    for labels, r in sorted(summarize(data, args.mode, args.scene)):
        if args.group and args.group != labels[0]:
            continue
        print(*labels, *(f"{r[k]:.3f}" for k in (
            "real_mae", "mid_mae", "blend_mae", "hold_mae", "real_jump", "display_jump",
            "mid_residual", "severe", "new_severe", "fixed_severe", "changed_pct")))
