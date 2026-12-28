"""Isolate the two ZeroSR sharpening controls on registered Lab 13 windows.

The displayed R7 controls already contain centered draws at zero and
temporal draws at 20 percent. This ledger supplies the other setting
for each. The spatial slider changes the kernels on both processors.
The temporal slider changes only display, never the integer reply.
"""

import argparse
import json
import math
import statistics
from pathlib import Path

import tracking_detail as detail
import tracking_models as models
from recording_pairs import _hashes
from tracking_pairs import parent

ARM = {
    f"{mode}-{method}_{name}": (mode, route)
    for (mode, method) in (("raw", "single"), ("rgss", "r7"))
    for route, name in models.ARMS.items()
}
REPORT = (
    "image",
    "motion",
    "contrast",
    "wide",
    "fine",
    "other",
    "grain",
    "grid",
    "change",
)


def compare(target, other, size):
    """Percent change relative to other. Aligned contrast uses percentage points."""
    grid = "grid2" if size == models.SIZES[0] else "grid3"
    fields = [grid if k == "grid" else k for k in REPORT]
    return [
        100 * (target[k] - other[k])
        if k in ("contrast", "wide")
        else 100 * (target[k] / other[k] - 1.0)
        for k in fields
    ]


def pair(case, stats, role, current, scores, trial):
    mode, route = ARM[role]
    level = 20 if mode == "raw" else 0
    if type(trial["level"]) is not int or trial["level"] != level:
        raise ValueError("wrong sharpening control")
    if (
        trial["padded"] != case[mode]["padded"]
        or trial["labels"] != current["labels"]
        or trial["truth"] != current["truth"]
        or trial["phase"] != current["phase"]
    ):
        raise ValueError("different input, phase or reference")
    reply = trial["reply"]
    if route == "gpu":
        if reply is not None:
            raise ValueError("GPU trial supplied integer replies")
    else:
        _hashes(reply)
        if (reply == current["reply"]) != (mode == "rgss"):
            raise ValueError("incorrect NPU sharpening stage")
    _hashes(trial["output"])
    if current["output"] == trial["output"]:
        raise ValueError("unchanged display at the other sharpening setting")
    values = reduce_trial(case, stats, role, trial)
    base = dict(scores, motion=current["error"][2])
    return (
        compare(values, base, case["size"])
        if level
        else compare(base, values, case["size"])
    )


def reduce_trial(case, stats, role, trial):
    """Check display energy and aligned contrast against the registered measurements."""
    error = trial["error"]
    if len(error) != 4 or not all(
        type(v) in (int, float) and math.isfinite(v) and v > 0 for v in error
    ):
        raise ValueError("invalid image, change, motion or detail score")
    image, _, motion, wide = error
    if (
        min(
            x
            for k, x in zip(detail.SUMS, trial["sums"], strict=True)
            if not k.endswith("aligned")
        )
        <= 0
    ):
        raise ValueError("expected positive error energies")
    values = detail.reduce_stats(case, dict(stats, routes={role: trial["sums"]}), role)
    if not math.isclose(values["image"], image, abs_tol=1e-7) or not math.isclose(
        values["wide"], wide, abs_tol=1e-7
    ):
        raise ValueError("different output or scored window")
    values["motion"] = motion
    return values


def audit(data, folder):
    records = parent(folder, "tracking-detail-27.json", data["detail"])
    registered = parent(folder, "tracking-models-27.json", records["models"])
    scores = detail.audit(records, folder)
    cases, _, _ = models.audit(registered, folder)
    tracking = parent(folder, "tracking-27.json", registered["tracking"])
    sparse = parent(folder, "sparse-26.json", tracking["sparse"])
    source = parent(folder, "panel-placement-26.json", sparse["padded"])
    if (
        data["chain"] != tracking["files"]["chain"]
        or data["worker"] != source["binaries"]["kernels"]
    ):
        raise ValueError("different executable")
    if data["clips"].keys() != cases.keys():
        raise ValueError("incomplete sharpening windows")
    rows = {}
    for key, item in data["clips"].items():
        case = cases[key]
        if item["motion"] != case["motion"] or item["draws"].keys() != ARM.keys():
            raise ValueError("incomplete trials or different correspondences")
        for role, trial in item["draws"].items():
            delta = pair(
                case,
                records["rows"][key],
                role,
                registered["panels"][key][role],
                scores[key][role],
                trial,
            )
            rows.setdefault((case["size"], *ARM[role]), []).append(delta)
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("path", type=Path)
    args = ap.parse_args()
    rows = audit(json.loads(args.path.read_bytes()), args.path.parent)
    print("20% vs 0%. Contrast and wide in points. Image and motion wins last.")
    print("size mode arm", *REPORT, "lower image / motion")
    for name, values in sorted(rows.items()):
        average = [statistics.fmean(r) for r in zip(*values, strict=True)]
        wins = [sum(r[i] < 0 for r in values) for i in (0, 1)]
        print(*name, *[f"{v:+.3f}" for v in average], *wins)


if __name__ == "__main__":
    main()
