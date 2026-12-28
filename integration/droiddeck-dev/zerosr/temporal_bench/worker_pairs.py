"""Pair the 1080p synthetic replays with Lab 13's worker or GPU Full.

Each row is a mean of paired percentages for RMS errors, and of paired
differences for detail (percentage points) and video scores. The device
check compares the release host reference to its own archived HTP output.
"""

import argparse
import hashlib
import json
import math
import statistics
from pathlib import Path

from recording_pairs import _hashes
from recording_video import check_video
from video_scores import FIELDS as VIDEO

SPECIAL = ("960x540", "1280x720")
MODES = ("raw", "rgss", "aa", "mixed")
PAIRS = {
    "gpu": ("gpu", "release_full"),
    "npu": ("npu_reference", "original"),
    "network-npu": ("npu_reference", "common"),
    "network-gpu": ("gpu", "full"),
    "filter-npu": ("common", "original"),
    "routes": ("npu_reference", "gpu"),
}
HOST = ["err", "flick2", "detail", "flick", "output_sha256"]


def check_render(record):
    if (
        len(record) != 11
        or not all(map(math.isfinite, record[:4]))
        or min(record[0], record[1], record[3]) <= 0
    ):
        raise ValueError("invalid render score")
    check_video(record[5:10])
    _hashes(record[4], record[10])


def device_check(row, test, hashes, n):
    if test is None:
        if "device" in row or "rgb" in row:
            raise ValueError("unpaired device result")
        return None
    counts = row["rgb"]
    if (
        row["device"] != test["audit"]["npu13"][0]
        or test["hashes"] != hashes
        or test["scored"] != n - 14
        or not 1 <= len(counts) <= 256
        or not counts[-1]
        or any(type(x) is not int or x < 0 for x in counts)
        or sum(counts) != (n - 13) * 1920 * 1080 * 3
    ):
        raise ValueError("wrong device output, interval or difference histogram")
    errors = [
        100 * (row["original"][i] / test["results"]["npu13"][i] - 1) for i in (0, 1)
    ]
    mean = sum(i * x for i, x in enumerate(counts)) / sum(counts)
    return (*errors, mean, len(counts) - 1, counts)


def join(data, continuous, perception, archive):
    if (
        data["fields"] != [*HOST, *VIDEO, "trace"]
        or continuous["fields"] != HOST
        or perception["fields"] != [*VIDEO, "output"]
        or perception["replay"] != data["sources"]["continuous"]
        or archive["fields"][:3] != HOST[:3]
        or any(
            t["first"] != 14 or t["output"] != "1920x1080"
            for t in (data, continuous, archive)
        )
    ):
        raise ValueError("wrong fields, output or interval")
    b = data["binaries"]
    _hashes(*b.values())
    plans = [h for size in SPECIAL for h in data["models"][size]]
    _hashes(*plans)
    if (
        len(plans) != 4
        or len(set(plans)) != 4
        or set(b) != {"original", "features", "common", "int8_reference", "scorer"}
        or len(set(b.values())) != 5
        or b["int8_reference"] != continuous["binaries"]["kernels"]
        or b["scorer"] != continuous["binaries"]["scorer"]
    ):
        raise ValueError("mismatched model, scorer or worker")
    prior = {
        (int(c["seed"].lstrip("xy")), c["size"], c["mode"]): c for c in archive["cases"]
    }
    videos = {
        (c["group"], c["scene"], c["size"], mode): v
        for c in perception["cases"]
        for mode, v in c["tests"].items()
    }
    needed = {
        (i, mode): c for i, c in enumerate(continuous["cases"]) for mode in c["tests"]
    }
    joined = []
    seen = set()
    retakes = []
    zero = set()

    for item in data["cases"]:
        key = item["index"], item["mode"]
        case = needed.pop(key, None)
        if case is None or item["mode"] not in MODES:
            raise ValueError(f"unmatched or repeated case {key}")
        mode = item["mode"]
        group, scene, size, n = (
            case["group"],
            case["scene"],
            case["size"],
            case["frames"],
        )
        ref = case["tests"][mode]
        hashes = {
            **case["reference"],
            "in.rgba": ref["source"],
            "labels.txt": ref["labels"],
        }
        raw = json.dumps(hashes, sort_keys=True, separators=(",", ":")).encode()
        lock = n - 7 if mode in ("rgss", "mixed") else 0
        if (
            item["inputs"] != hashlib.sha256(raw).hexdigest()
            or item["locked"] != lock
            or ref["locked"] != lock
            or item["corrected"] != n
            or item["original_reply"] != item["common_reply"]
        ):
            raise ValueError(f"changed inputs, coverage or replies {key}")
        _hashes(item["original_reply"])
        if item["original_reply"] in seen:
            raise ValueError("repeated correction payload")
        seen.add(item["original_reply"])
        test = prior.pop((case["seed"], size, mode), None)
        agreement = device_check(item, test, hashes, n)
        scores = {k: item[k] for k in ("original", "common", "full")}
        for values in scores.values():
            check_render(values)
        control = ref["results"].get("isolated_full")
        retake = control is not None and scores["full"][:5] != control
        if retake and (
            size != "1280x720"
            or max(abs(scores["full"][j] - control[j]) for j in range(4)) >= 0.00035
        ):
            raise ValueError(f"unexplained Full difference {key}")
        if "zero" in item:
            zero.add((scene, size, mode))
            _hashes(*item["zero"])
            if (
                len(item["zero"]) != 2
                or item["zero"][0] != ref["results"]["isolated_base"][-1]
            ):
                raise ValueError("zero-strength replay mismatch")
        metrics = videos.pop((group, scene, size, mode), None)
        if group == "neighbors":
            metrics = item["near"]
        elif "near" in item or metrics is None:
            raise ValueError("missing paired video")
        repeat = {"network-gpu"} if retake else set()
        for route in ("gpu", "npu_reference", "full"):
            v = metrics[route]
            base = ref["results"][route]
            if v[-1] != base[-1]:
                if route != "full" or size != "1280x720":
                    raise ValueError("video output does not match readback")
                retakes.append([group, scene, size, mode, base[-1], v[-1]])
                repeat.add("gpu")
            check_video(v[:-1])
            scores["release_full" if route == "full" else route] = base + v[:-1]
        joined.append((case, mode, scores, agreement, repeat))
    if sorted(retakes) != perception["full_retakes"]:
        raise ValueError("unrecognized Full video retakes")
    if zero != {
        (s, w, m)
        for s, w in (
            ("forest_walk", "960x540"),
            ("town_turn", "1280x720"),
            ("mix_strafe", "1365x767"),
        )
        for m in ("raw", "rgss")
    }:
        raise ValueError("incomplete zero-strength controls")
    if needed or prior or videos:
        raise ValueError("incomplete rendered or archived comparisons")
    return joined


def load(path):
    data = json.loads(path.read_bytes())

    def companion(name, file):
        source = (path.parent / file).read_bytes()
        if hashlib.sha256(source).hexdigest() != data["sources"][name]:
            raise ValueError(f"wrong {name} evidence")
        return json.loads(source)

    return join(
        data,
        companion("continuous", "continuous-26.json"),
        companion("perception", "perception-26.json"),
        companion("archive", "lab13-device.json"),
    )


def changes(rows, pair, mode, group=None, size=None, original_only=False):
    trial, control = PAIRS[pair]
    for case, name, scores, _, retake in rows:
        if (
            group
            and case["group"] != group
            or mode != name
            or original_only
            and pair in retake
        ):
            continue
        if size == "special":
            if case["size"] not in SPECIAL:
                continue
        elif size == "general":
            if case["size"] in SPECIAL:
                continue
        elif size and case["size"] != size:
            continue
        a, b = scores[trial], scores[control]
        yield (
            case,
            (
                100 * (a[0] / b[0] - 1),
                100 * (a[1] / b[1] - 1),
                100 * (a[2] - b[2]),
                *(a[j] - b[j] for j in range(5, 10)),
            ),
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    parser.add_argument("--pair", choices=PAIRS, default="npu")
    parser.add_argument(
        "--group", choices=["core", "moved", "pause", "neighbors", "challenge"]
    )
    parser.add_argument("--size", help="special, general or a widthxheight")
    parser.add_argument(
        "--original-only", action="store_true", help="omit rerenders of Full"
    )
    parser.add_argument("--cases", action="store_true")
    parser.add_argument(
        "--agreement", action="store_true", help="report the entire device check"
    )
    args = parser.parse_args()
    rows = load(args.file)
    if args.agreement:
        for special in (True, False):
            checks = [
                v for c, _, _, v, _ in rows if v and (c["size"] in SPECIAL) == special
            ]
            print(
                "special" if special else "general",
                len(checks),
                "maximum absolute differences, image %, motion %, mean RGB, max RGB",
                *(
                    f"{max(map(abs, col)):.5f}"
                    for col in list(zip(*checks, strict=True))[:4]
                ),
            )
            bins = [0] * 256
            for _, _, _, _, counts in checks:
                for j, x in enumerate(counts):
                    bins[j] += x
            total = sum(bins)
            mass = 0
            for j, x in enumerate(bins):
                mass += x
                if mass * 1000 >= 999 * total:
                    break
            print(
                "pooled RGB mean and p99.9",
                f"{sum(i * x for i, x in enumerate(bins)) / total:.5f}",
                j,
            )
        return
    print(
        "mode cases image% motion% detail-pp VMAF NEG XPSNR-Y U V lower-image lower-motion"
    )
    found = False
    for mode in MODES:
        samples = list(
            changes(rows, args.pair, mode, args.group, args.size, args.original_only)
        )
        if not samples:
            continue
        found = True
        if args.cases:
            for case, delta in samples:
                print(
                    case["group"],
                    case["scene"],
                    case["size"],
                    mode,
                    *(f"{v:+.3f}" for v in delta),
                )
        cols = list(zip(*(d for _, d in samples), strict=True))
        print(
            mode,
            len(samples),
            *(f"{statistics.fmean(c):+.2f}" for c in cols),
            *(sum(v < 0 for v in c) for c in cols[:2]),
        )
    if not found:
        parser.error("no matching cases")


if __name__ == "__main__":
    main()
