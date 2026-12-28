"""Pair ZeroSR video scores with the corresponding render and slider sweeps.

The required evidence files are relative to the video table. Scores cover
one clip each. Positive video deltas and negative RMS deltas favor the trial.
"""

import argparse
import hashlib
import json
import math
import re
import statistics
from pathlib import Path

import comparison

FIELDS = ("vmaf", "vmaf_neg", "xpsnr_y", "xpsnr_u", "xpsnr_v")
DEFAULTS = {"gpu": "gpu0", "npu_reference": "npu0", "fsr": "fsr20"}
CONTROL = {"rgss": "raw", "mixed": "aa"}
CURVES = {
    family + str(level)
    for family, levels in comparison.CURVES.items()
    for level in levels
}


def load(path, original_only=False, c9=False):
    data = path.read_bytes()
    raw = json.loads(data)

    def companion(name, key):
        data = (path.parent / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != raw[key]:
            raise ValueError(f"wrong companion evidence for {key}")
        return json.loads(data)

    replay = companion("continuous-26.json", "replay")
    slider = companion("../spatial/slider-26.json", "slider")
    results = join(raw, replay, slider, original_only=original_only)
    if c9:
        extra = json.loads((path.parent / "precursor-26.json").read_bytes())
        if extra["perception"] != hashlib.sha256(data).hexdigest():
            raise ValueError("wrong companion evidence for C9")
        add_c9(results, extra, raw, replay, slider)
    return results


def key(case):
    return case["group"], case["scene"], case["size"]


def digest(value):
    return isinstance(value, str) and re.fullmatch("[0-9a-f]{64}", value)


def finite(values):
    return all(type(x) in (int, float) and math.isfinite(x) for x in values)


def valid_video(reading):
    return (
        len(reading) == len(FIELDS) + 1
        and finite(reading[:-1])
        and all(0 <= x <= 100 for x in reading[:2])
        and digest(reading[-1])
    )


def add_c9(results, extra, raw, replay, slider):
    """Include the original continuous compositor at 20% sharpening.

    The core unjittered arms also appear in the slider sweep. Require their
    scores and actual output bytes to agree before using any additional rows.
    """
    if (
        extra["chain"] != slider["files"]["previous"]
        or extra["scorer"] != slider["files"]["scorer"]
        or extra["sharp"] != 20
        or extra["fields"] != [*replay["fields"][:4], *raw["fields"]]
    ):
        raise ValueError("wrong C9 profile or layout")
    controls = {key(c): c["tests"] for c in raw["cases"]}
    pending = {
        (*key(c), mode): ref
        for c in replay["cases"]
        if key(c) in results
        for mode, ref in c["tests"].items()
    }
    for row in extra["rows"]:
        label = tuple(row["key"])
        ref = pending.pop(label, None)
        if ref is None or any(ref[k] != row[k] for k in ("source", "labels")):
            raise ValueError(f"unpaired C9 input at {label}")
        votes, scores = row["votes"], row["scores"]
        # First locked frame is 7. Motion at frame 14 uses frame 13 too.
        if (
            len(votes) != ref["locked"]
            or len(votes[6:]) != ref["checked"]
            or any(type(v) is not int or not 0 <= v <= 3 for v in votes)
            or any(votes[6:])
            or not digest(row["trace"])
        ):
            raise ValueError(f"unverified C9 phase at {label}")
        if (
            not valid_video(scores[4:])
            or not finite(scores[:4])
            or min(scores[0], scores[1], scores[3]) <= 0
        ):
            raise ValueError(f"bad C9 scores at {label}")
        case, mode = label[:3], label[3]
        profiles = results[case][mode]
        values = [*scores[:3], *scores[4:-1]]
        if "previous20" in profiles and (
            values != profiles["previous20"]
            or scores[-1] != controls[case][mode]["previous20"][-1]
        ):
            raise ValueError(f"C9 slider disagreement at {label}")
        profiles["c9"] = values
    if pending:
        raise ValueError("missing C9 inputs")


def join(raw, replay, slider, original_only=False):
    """Join scores on the camera, dimensions, phase policy and profile.

    Lab 13 Full sometimes differs by a few pixels on replay. Only allow
    those explicit retakes, and support omitting them for sensitivity checks.
    """
    retakes, extra = [], []
    if (
        raw["fields"] != [*FIELDS, "output"]
        or replay["fields"] != ["err", "flick2", "detail", "flick", "output_sha256"]
        or slider["fields"] != comparison.FIELDS
    ):
        raise ValueError("unknown score layout")
    if replay["first"] != 14 or replay["output"] != "1920x1080":
        raise ValueError("expected 1080p after 14 frames")
    cases = [c for c in replay["cases"] if c["group"] != "neighbors"]
    source = {key(c): c for c in cases}
    if not source or len(source) != len(cases) or len(source) != len(raw["cases"]):
        raise ValueError("missing or duplicated cases")
    results = {}
    for row in raw["cases"]:
        case_key = key(row)
        case = source.pop(case_key, None)
        if case is None or row["tests"].keys() != case["tests"].keys():
            raise ValueError(f"unpaired tests at {case_key}")
        tests = {}
        for mode, readings in row["tests"].items():
            reference = case["tests"][mode]["results"]
            selected = {
                name: reference[name]
                for name in ("full", "lite", "gpu", "npu_reference")
            }
            if mode not in CONTROL:
                selected["fsr"] = reference["fsr"]
            scores = {DEFAULTS.get(k, k): v[:3] for k, v in selected.items()}
            if case["group"] == "core" and mode not in CONTROL:
                label = f"{case['seed']}/{case['size']}-{mode}"
                inputs = slider[mode][label]
                if any(inputs[k] != v for k, v in scores.items()):
                    raise ValueError(f"slider and render results differ at {label}")
                scores.update({k: inputs[k] for k in CURVES})
            if {DEFAULTS.get(k, k) for k in readings} != scores.keys() or any(
                k in readings for k in DEFAULTS.values()
            ):
                raise ValueError(
                    f"incomplete or duplicate profiles at {case_key} {mode}"
                )
            values = {}
            for arm, reading in readings.items():
                if not valid_video(reading):
                    raise ValueError(f"bad video scores for {arm}")
                if arm not in selected:
                    extra.append([*case_key, mode, arm, reading[-1]])
                elif reading[-1] != selected[arm][-1]:
                    if arm != "full" or case["size"] != "1280x720":
                        raise ValueError(f"different output for {arm}")
                    retakes.append([*case_key, mode, selected[arm][-1], reading[-1]])
                    if original_only:
                        continue
                name = DEFAULTS.get(arm, arm)
                values[name] = [*scores[name], *reading[:-1]]
            tests[mode] = values
        results[case_key] = tests
    if sorted(retakes) != raw["full_retakes"]:
        raise ValueError("unexpected Full retakes")
    encoded = json.dumps(sorted(extra), separators=(",", ":")).encode()
    if hashlib.sha256(encoded).hexdigest() != raw["slider_outputs"]:
        raise ValueError("changed slider output")
    return results


def pair(tests, mode, arm, baseline, match=False):
    if baseline == "single":
        if mode not in CONTROL or match:
            raise ValueError(
                "single compares jittered profiles with their own unshifted output"
            )
        ref = tests[CONTROL[mode]][arm]
    else:
        ref = tests[mode][baseline]
    trial = comparison.matched(tests[mode], arm, ref[2]) if match else tests[mode][arm]
    if trial is None:
        return None
    return (
        100 * (trial[0] / ref[0] - 1),
        100 * (trial[1] / ref[1] - 1),
        100 * (trial[2] - ref[2]),
        *(a - b for a, b in zip(trial[3:], ref[3:], strict=True)),
    )


def report(results, group, baseline, arms, match=False, size=None, each=False):
    chosen = {
        k: v for k, v in results.items() if k[0] == group and (not size or k[2] == size)
    }
    if not chosen:
        raise ValueError("no matching camera and size")
    if match and (
        group != "core"
        or baseline == "single"
        or any(a not in comparison.CURVES for a in arms)
    ):
        raise ValueError("matching requires core slider families and a fixed baseline")
    modes = (
        ("rgss", "mixed") if baseline == "single" else ("raw", "aa", "rgss", "mixed")
    )
    print(
        "input profile pairs image% motion% detail_pp",
        *FIELDS,
        "higher_vmaf higher_neg higher_y",
    )
    for arm in arms:
        found = False
        for mode in modes:
            pairs = []
            for k, tests in chosen.items():
                if mode not in tests:
                    continue
                vals = tests[mode]
                if baseline != "single" and baseline not in vals:
                    continue
                if baseline == "single" and arm not in tests[CONTROL[mode]]:
                    continue
                if match:
                    if mode in CONTROL:
                        continue
                elif arm not in vals:
                    continue
                delta = pair(tests, mode, arm, baseline, match)
                if each:
                    print(mode, arm, k[1], k[2], *(delta or ["unmatched"]))
                pairs.append(delta)
            if not pairs:
                continue
            found = True
            valid = [v for v in pairs if v is not None]
            label = f"{len(valid)}/{len(pairs)}"
            if not valid:
                print(mode, arm, label, "unmatched")
                continue
            cols = list(zip(*valid, strict=True))
            print(
                mode,
                arm,
                label,
                *(f"{statistics.fmean(v):+.3f}" for v in cols),
                *(sum(x > 0 for x in col) for col in cols[3:6]),
            )
        if not found:
            raise ValueError(f"no pairs for {arm} against {baseline}")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("evidence", type=Path)
    cli.add_argument(
        "--against",
        default="full",
        choices=sorted({"full", "lite", "single", "c9", *CURVES}),
    )
    cli.add_argument(
        "--profiles",
        nargs="+",
        help="profiles such as gpu0, npu10 or c9. With --match use family names",
    )
    cli.add_argument(
        "--group", default="core", choices=("core", "challenge", "moved", "pause")
    )
    cli.add_argument("--size")
    cli.add_argument("--each", action="store_true")
    cli.add_argument(
        "--match",
        action="store_true",
        help="interpolate at the baseline detail for each clip",
    )
    cli.add_argument(
        "--original-only",
        action="store_true",
        help="omit Lab 13 Full comparisons whose video was a different replay",
    )
    args = cli.parse_args()
    profiles = args.profiles or (["gpu", "npu"] if args.match else ["gpu0", "npu0"])
    report(
        load(
            args.evidence,
            args.original_only,
            c9=args.against == "c9" or "c9" in profiles,
        ),
        args.group,
        args.against,
        profiles,
        args.match,
        args.size,
        args.each,
    )
