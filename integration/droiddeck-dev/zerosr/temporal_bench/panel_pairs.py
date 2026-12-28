"""Compare exact-ratio game windows on a 1920 × 1080 replay.

Single-frame and known-phase inputs are identical across all six arms.
Use --control common to give the two Lab 13 networks today's reconstruction,
or --control single to measure adding jitter to each current route.
"""

import argparse
import hashlib
import json
import math
import statistics
from pathlib import Path

import recording_pairs as registered
from recording_video import check_video
from video_scores import FIELDS as VIDEO

SIZES = {"640x360": "960x540", "852x480": "1280x720"}
MODES = ("raw", "rgss")
OLD = {"gpu": "full", "npu_reference": "npu13"}
COMMON = {"gpu": "same_gpu", "npu_reference": "same_npu"}
ARMS = (*OLD, *OLD.values(), *COMMON.values())
CONTROLS = ("release", "common", "full", "gpu", "single")
FIELDS = [
    *registered.FIELDS,
    *VIDEO,
    "inner_image",
    "inner_motion",
    "panel",
    "crop",
    "trace",
]


def validate(original, specialist, data, *, parent=None):
    """Join the stored inputs and reference correspondences before pairing."""
    full = json.loads(original)
    inset = json.loads(specialist)
    if (
        data["recordings"] != hashlib.sha256(original).hexdigest()
        or inset["recordings"] != data["recordings"]
        or data["specialist"] != hashlib.sha256(specialist).hexdigest()
        or data["panel"] != "1920x1080"
        or data["fields"] != FIELDS
        or (data["first"], data["fps"], data["margin"]) != (14, 30, 24)
    ):
        raise ValueError("wrong reference, fields, geometry or scoring interval")
    binaries = data["binaries"]
    registered._hashes(*binaries.values())
    if (
        set(binaries)
        != {
            "release",
            "release_known",
            "current",
            "current_known",
            "common",
            "common_known",
            "kernels",
        }
        or len(set(binaries.values())) != 7
        or binaries["kernels"] != full["files"]["int8_reference"]
    ):
        raise ValueError("wrong replay binaries")
    if parent is None:
        if "parent" in data or binaries["current_known"] != full["files"]["shared_known"]:
            raise ValueError("expected the original replay")
    else:
        previous = json.loads(parent)
        validate(original, specialist, previous)
        if (
            data.get("parent") != hashlib.sha256(parent).hexdigest()
            or data["models"] != previous["models"]
            or any(
                (binaries[k] == previous["binaries"][k])
                != (k in {"kernels", "release", "release_known"})
                for k in binaries
            )
        ):
            raise ValueError("changed control binaries, plans or parent")
        check_controls(data, previous)
    plans = [h for size in SIZES.values() for h in data["models"][size]]
    registered._hashes(*plans)
    if len(set(plans)) != 4 or any(len(v) != 2 for v in data["models"].values()):
        raise ValueError("incomplete or repeated worker plan")
    refs = {"640x360": full, "852x480": inset}
    needed = {
        (c["clip"], size): c
        for size, ref in refs.items()
        for c in ref["cases"]
        if c["size"] == size
    }
    if set(needed) != {(clip, size) for clip in inset["clips"] for size in SIZES}:
        raise ValueError("different sets of recordings")
    used = set()
    for case in data["cases"]:
        name, size = case["clip"], case["size"]
        key = name, size
        ref = needed.pop(key, None)
        if ref is None:
            raise ValueError(f"unpaired or repeated window {key}")
        clip = refs[size]["clips"][name]
        n = full["clips"][name]["frames"]
        if case["motion"] != clip["correspondence"]:
            raise ValueError("wrong correspondence")
        for mode in MODES:
            block = case[mode]
            lock = n - 7 if mode == "rgss" else 0
            if (
                block["input"] != ref[mode]["input"]
                or block["labels"] != ref[mode]["labels"]
                or block["corrected"] != n
                or block["locked"] != lock
                or not 0 < block["interior"] < clip["accepted"]
                or block["interior"] != case["raw"]["interior"]
            ):
                raise ValueError(f"mismatched registration or coverage {key} {mode}")
            replies = block["replies"]
            if (
                set(replies) != {"npu13", "same_npu", "npu_reference"}
                or replies["npu13"] != replies["same_npu"]
                or set(block["scores"]) != set(ARMS)
            ):
                raise ValueError(f"missing scores or changed corrections {key} {mode}")
            for h in (block["padded"], replies["npu13"], replies["npu_reference"]):
                registered._hashes(h)
                if h in used or h in (block["input"], ref[mode]["knots"]):
                    raise ValueError("repeated or unpadded payload")
                used.add(h)
            for score in block["scores"].values():
                registered.check_score(score[:7])
                check_video(score[7:12])
                if len(score) != len(FIELDS) or not all(
                    math.isfinite(v) and v > 0 for v in score[12:14]
                ):
                    raise ValueError("invalid interior error")
                registered._hashes(*score[14:])
                if len({score[6], *score[14:]}) != 4:
                    raise ValueError(
                        "expected distinct display, crop, tail and trace hashes"
                    )
    if needed:
        raise ValueError("incomplete window sweep")


def check_controls(data, previous):
    """Only the reconstruction builds and their measured outputs can change."""
    def controls(row):
        return {
            **row,
            "scores": {key: row["scores"][key] for key in OLD.values()},
        }

    controls_by_clip = {(r["clip"], r["size"]): r for r in previous["cases"]}
    for case in data["cases"]:
        before = controls_by_clip.get((case["clip"], case["size"]))
        if before is None or any(
            controls(case[mode]) != controls(before[mode]) for mode in MODES
        ):
            raise ValueError("changed inputs, replies, coverage or Lab 13 results")


def changes(data, size, mode, route, control):
    if (
        size not in SIZES
        or mode not in MODES
        or route not in ARMS
        or control not in CONTROLS
    ):
        raise ValueError("unknown comparison")
    if control == "single" and mode != "rgss":
        raise ValueError("single-frame baseline requires jitter")
    if control in ("release", "common") and route not in OLD:
        raise ValueError("choose a current route")
    arm = {
        "release": OLD.get(route),
        "common": COMMON.get(route),
        "single": route,
        "full": "full",
        "gpu": "gpu",
    }[control]
    other = "raw" if control == "single" else mode
    for row in data["cases"]:
        if row["size"] != size:
            continue
        a = row[mode]["scores"][route]
        b = row[other]["scores"][arm]
        yield (
            row["clip"],
            (
                100 * (a[0] / b[0] - 1),
                100 * (a[2] / b[2] - 1),
                a[7] - b[7],
                a[8] - b[8],
                a[9] - b[9],
                100 * (a[5] - b[5]),
                100 * (a[12] / b[12] - 1),
                100 * (a[13] / b[13] - 1),
            ),
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, help="measurements/evidence/temporal")
    parser.add_argument("--control", choices=CONTROLS, default="release")
    parser.add_argument(
        "--placement", action="store_true", help="compare the R3 placement build"
    )
    parser.add_argument("--clips", action="store_true")
    args = parser.parse_args()

    def read(stem):
        return (args.folder / (stem + "-26.json")).read_bytes()

    data = json.loads(read("panel-placement" if args.placement else "panel"))
    validate(
        read("recordings"),
        read("specialist"),
        data,
        parent=read("panel") if args.placement else None,
    )
    print(
        "window mode route n image% motion% VMAF NEG XPSNR-Y detail-pp inner% inner-motion% lower-image lower-motion"
    )
    for size in SIZES:
        for mode in MODES[1:] if args.control == "single" else MODES:
            for route in ("npu_reference",) if args.control == "gpu" else OLD:
                pairs = list(changes(data, size, mode, route, args.control))
                if args.clips:
                    for name, values in pairs:
                        print(name, *(f"{v:+.3f}" for v in values))
                columns = list(zip(*(v for _, v in pairs), strict=True))
                print(
                    size,
                    mode,
                    route,
                    len(pairs),
                    *(f"{statistics.fmean(c):+.2f}" for c in columns),
                    *(sum(v < 0 for v in c) for c in columns[:2]),
                )


if __name__ == "__main__":
    main()
