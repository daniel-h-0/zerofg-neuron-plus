"""Recompute paired ZeroSR deltas on resampled game images at 1280 x 720.

The reference can be another model or the single-frame path. All RMS
columns are percentages. SSIM is an absolute difference, detail a
difference in percentage points. Motion is estimated on the reference.
"""

import argparse
import json
import math
import re
import statistics
from pathlib import Path

FIELDS = ["image", "change", "motion", "chroma", "ssim", "detail", "output"]
ROUTES = ("gpu", "npu_reference")
GROUPS = ("sweep", "neighbors", "device")
CONTROLS = ("lab", "detected", "single", "general", "placed")


def _hashes(*keys):
    if not all(isinstance(k, str) and re.fullmatch("[0-9a-f]{64}", k) for k in keys):
        raise ValueError("missing or invalid digest")


def check_score(score):
    if (
        len(score) != len(FIELDS)
        or not all(map(math.isfinite, score[:-1]))
        or min(score[:4]) <= 0
        or not -1 <= score[4] <= 1
    ):
        raise ValueError("invalid recorded score")
    _hashes(score[-1])


def validate(data):
    """Each comparison shares the registered reference, source and accepted sites."""
    if data["fields"] != FIELDS or data["first"] != 14 or data["output"] != "1280x720":
        raise ValueError("unexpected fields, start or output")
    needed = {
        "lab13",
        "prior",
        "int8_reference",
        "device_full",
        "device_npu",
        "lab13_known",
        "shared_known",
        "detector",
        "proposed_phase",
        "compositor/zsr_weights.h",
        "npu_sr/knot_weights.h",
        "compositor/jsr_acc_any_frag.h",
        "compositor/jsr_acc_phase_frag.h",
        "compositor/zsr_out_frag.h",
        "generic",
        "generic_known",
        "placed",
        "shifted_spatial",
    }
    if not needed.issubset(data["files"]):
        raise ValueError("missing executable or shader digests")
    _hashes(*data["files"].values())
    if len({row["truth"] for row in data["clips"].values()}) != len(data["clips"]):
        raise ValueError("repeated registered reference")
    seen, sources, labels = set(), set(), {}
    for case in data["cases"]:
        clip = data["clips"][case["clip"]]
        key = case["clip"], case["size"]
        group = case["group"]
        if not re.fullmatch(r"[1-9][0-9]*x[1-9][0-9]*", key[1]):
            raise ValueError("bad source size")
        w, h = map(int, key[1].split("x"))
        if (
            w > 1280
            or h > 720
            or (w, h) == (1280, 720)
            or (group == "device" and key[1] != "852x480")
        ):
            raise ValueError(f"invalid dimensions at {key}")
        if key in seen or group not in GROUPS:
            raise ValueError(f"duplicate case or unknown group {key}")
        seen.add(key)
        _hashes(clip["truth"], clip["correspondence"])
        n = clip["frames"]
        if (
            type(n) is not int
            or type(clip["tested"]) is not int
            or type(clip["accepted"]) is not int
            or not clip["opencv"]
            or clip["tested"] != (n - 14) * 640 * 360
            or not 0 < clip["accepted"] <= clip["tested"]
        ):
            raise ValueError(f"motion sample count at {key}")
        required = {"full", *ROUTES}
        if group == "device":
            required.add("npu13")
        else:
            _hashes(clip["archive"], clip["ledger"])
        for mode in ("raw", "rgss"):
            test = case[mode]
            _hashes(test["input"], test["labels"], test["knots"])
            if (
                test["input"] in sources
                or labels.setdefault((mode, n), test["labels"]) != test["labels"]
            ):
                raise ValueError(
                    f"duplicate input or inconsistent ledger at {key} {mode}"
                )
            sources.add(test["input"])
            rejected = test.get("rejected", {})
            scores = test["scores"]
            if set(scores) & set(rejected) or set(scores) | set(rejected) != required:
                raise ValueError(f"incomplete or conflicting results at {key} {mode}")
            if mode == "rgss" and test["labels"] == case["raw"]["labels"]:
                raise ValueError("raw and shifted cases share labels")
            for score in scores.values():
                check_score(score)
            for arm, failure in rejected.items():
                _hashes(failure["output"])
                wrong = failure["wrong"]
                if (
                    group != "device"
                    or mode != "rgss"
                    or arm in ROUTES
                    or not wrong
                    or sorted(set(wrong)) != wrong
                    or not all(type(i) is int and 13 <= i < n for i in wrong)
                ):
                    raise ValueError(f"invalid rejection at {key} {mode}")
            if ("general" in test) != (key[1] == "640x360" and group == "sweep"):
                raise ValueError("missing or unexpected general model control")
            if "general" in test:
                check_score(test["general"])
            # Sweep scores use the known phase for all routes. The trial
            # detector reproduced both complete output tails bit for bit.
            compare_phase = group == "sweep" and mode == "rgss"
            if any(
                (k in test) != compare_phase for k in ("verified", "detector", "placed")
            ):
                raise ValueError("missing or unexpected four-phase controls")
            if compare_phase:
                if any(set(test[k]) != set(ROUTES) for k in ("verified", "placed")):
                    raise ValueError(f"missing route controls at {key}")
                _hashes(*test["verified"].values())
                for placed in test["placed"].values():
                    check_score(placed)
                if set(test["detector"]) != required:
                    raise ValueError(f"incomplete phase test at {key}")
                for result in test["detector"].values():
                    wrong = result["wrong"]
                    if sorted(set(wrong)) != wrong or not all(
                        type(i) is int and 7 <= i < n for i in wrong
                    ):
                        raise ValueError(f"invalid phase mismatch at {key}")
                    if ("accepted" in result) != (bool(wrong) and max(wrong) < 13):
                        raise ValueError(f"incorrect eligibility at {key}")
                    if "accepted" in result:
                        check_score(result["accepted"])
    if not seen or set(data["clips"]) != {s for s, _ in seen}:
        raise ValueError("empty run or unused clips")


def delta(trial, ref):
    return tuple(100 * (trial[i] / ref[i] - 1) for i in range(4)) + (
        trial[4] - ref[4],
        100 * (trial[5] - ref[5]),
    )


def comparison(case, mode, name, control):
    """Return None for pairs excluded by the phase check."""
    if control not in CONTROLS:
        raise ValueError("unknown comparison")
    if control in ("single", "placed", "detected") and mode != "rgss":
        raise ValueError("four-phase output required")
    test = case[mode]
    trial = test["scores"].get(name)
    baseline = (
        "npu13" if name == "npu_reference" and case["group"] == "device" else "full"
    )
    if control == "single":
        ref = case["raw"]["scores"].get(name)
    elif control == "placed":
        ref = test["placed"][name]
    elif control == "general":
        ref = test.get("general")
    else:
        ref = test["scores"].get(baseline)
        if control == "detected" and mode == "rgss" and case["group"] == "sweep":
            # A phase miss on the scored tail or its predecessor disqualifies
            # the run. An earlier miss may change history, hence its own scores.
            old = test["detector"][baseline]
            if old["wrong"]:
                ref = old.get("accepted")
    if trial is not None and ref is not None:
        return delta(trial, ref)


def report(data, group, control="lab", size=None, each=False):
    validate(data)
    if control in ("detected", "placed") and group != "sweep":
        raise ValueError(f"use --against {control} on the sweep with phase traces")
    if control == "general" and (group != "sweep" or size not in (None, "640x360")):
        raise ValueError("the general model control is at 640x360 in the sweep")
    modes = ["rgss"] if control in ("single", "detected", "placed") else ["raw", "rgss"]
    routes = (*ROUTES, "full") if control in ("single", "general") else ROUTES
    if control == "single" and group == "device":
        routes = (*routes, "npu13")
    chosen = [
        x
        for x in data["cases"]
        if x["group"] == group and (not size or x["size"] == size)
    ]
    if control == "general":
        chosen = [x for x in chosen if x["size"] == "640x360"]
    if not chosen:
        raise ValueError("no matching cases")
    print(
        "input route pairs image% screen% motion% chroma% SSIM detail_pp lower_image lower_motion"
    )
    for mode in modes:
        for route in routes:
            pairs = []
            for case in chosen:
                values = comparison(case, mode, route, control)
                if values is not None:
                    pairs.append(values)
                if each:
                    print(
                        mode,
                        route,
                        case["clip"],
                        case["size"],
                        *(values or ["excluded"]),
                    )
            if not pairs:
                raise ValueError("no valid pairs")
            cols = list(zip(*pairs, strict=True))
            print(
                mode,
                route,
                f"{len(pairs)}/{len(chosen)}",
                *(f"{statistics.fmean(c):+.5f}" for c in cols),
                *(sum(v < 0 for v in cols[i]) for i in (0, 2)),
            )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("evidence", type=Path)
    parser.add_argument(
        "--group",
        default="sweep",
        choices=GROUPS,
        help="device uses the archived Lab 13 readbacks as baselines only",
    )
    parser.add_argument(
        "--against",
        default="lab",
        choices=CONTROLS,
        help="Lab 13 (default), measured Lab 13 detection, unshifted input, general Grid or recentered input with no history",
    )
    parser.add_argument("--size")
    parser.add_argument("--each", action="store_true")
    args = parser.parse_args()
    report(
        json.loads(args.evidence.read_text()),
        args.group,
        args.against,
        args.size,
        args.each,
    )
