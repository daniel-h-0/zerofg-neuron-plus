"""Pair video scores with the registered game replays at 1280 × 720.

The main recording table owns the known-phase controls, correspondence
checks and the first six scores. The extra rows for C9, Lab 13 NPU and FSR contain
their own six scores after the video columns. All use the readback
digest starting at frame 13. Frame 14 starts the measurement.
By default each current route is compared to its Lab 13 counterpart.
Both worker models use integer CPU inference. Jitter has known phase.
"""

import argparse
import hashlib
import json
import math
import statistics
from pathlib import Path

import recording_pairs as recordings
import video_scores

CONTROL = ("c9", "fsr", "npu13")
ROUTES = ("full", *recordings.ROUTES)
FIELDS = ["output", *video_scores.FIELDS]


def agreement(original, scores):
    """Compare the host Grid Lite reference with archived HTP output."""
    needed = {c["clip"]: c for c in original["cases"] if c["group"] == "device"}
    rows = {}
    seen = set()
    for case in scores["agreement"]:
        name = case["clip"]
        registered = needed.pop(name, None)
        if registered is None:
            raise ValueError("unpaired or repeated hardware sample")
        for mode in ("raw", "rgss"):
            sample = case[mode]
            old = registered[mode]
            baseline = old["scores"].get("npu13")
            recordings._hashes(
                *(
                    sample[k]
                    for k in (
                        "features",
                        "original",
                        "original_vote",
                        "votes",
                        "candidate",
                    )
                )
            )
            if sample["features"] in seen or sample["features"] == old["knots"]:
                raise ValueError("repeated or mislabeled worker output")
            seen.add(sample["features"])
            # A rejected physical replay stays out even if the CPU got every label right.
            if baseline is None:
                bad = old["rejected"]["npu13"]
                if (
                    sample["original"] != bad["output"]
                    or sample["original_wrong"] != bad["wrong"]
                    or sample["wrong"]
                    or "scores" in sample
                    or "rgb" in sample
                ):
                    raise ValueError("untracked phase rejection")
                continue
            cpu = sample["scores"]
            recordings.check_score(cpu)
            mean, p999, maximum = sample["rgb"]
            if (
                sample["original"] != baseline[-1]
                or sample["wrong"]
                or not 0 <= mean <= maximum <= 255
                or not 0 <= p999 <= maximum
                or type(p999) is not int
                or type(maximum) is not int
            ):
                raise ValueError("invalid Grid Lite check")
            rows[name, mode] = (
                *recordings.delta(cpu, baseline)[:3],
                mean,
                p999,
                maximum,
            )
    if needed:
        raise ValueError("incomplete Grid Lite checks")
    return rows


def check_video(values):
    if (
        len(values) != len(video_scores.FIELDS)
        or not all(map(math.isfinite, values))
        or not all(0 <= v <= 100 for v in values[:2])
        or min(values[2:]) <= 0
    ):
        raise ValueError("invalid game video score")


def joined(evidence, scores):
    if (
        hashlib.sha256(evidence).hexdigest() != scores["recordings"]
        or scores["first"] != 14
        or scores["output"] != "1280x720"
        or scores["fps"] != 30
        or scores["fields"] != FIELDS
        or scores["extra"] != recordings.FIELDS[:-1]
    ):
        raise ValueError("wrong reference, interval or columns")
    original = json.loads(evidence)
    recordings.validate(original)
    agreement(original, scores)
    systems = scores["chains"]
    for role in ("lab13", "lab13_known", "detector", "int8_reference"):
        if systems[role] != original["files"][role]:
            raise ValueError(f"wrong {role} replay")
    recordings._hashes(*systems.values())
    if (
        set(systems)
        != {
            "lab13",
            "lab13_known",
            "detector",
            "int8_reference",
            "c9",
            "c9_known",
            "feature_reference",
            "npu13",
            "npu13_known",
        }
        or len(set(systems.values())) != 9
    ):
        raise ValueError("expected nine distinct binaries")
    missing = {
        (c["clip"], c["size"]): c for c in original["cases"] if c["group"] == "sweep"
    }
    combined = {}
    features = set()
    for case in scores["cases"]:
        key = case["clip"], case["size"]
        ref = missing.pop(key, None)
        if ref is None:
            raise ValueError(f"unmatched or repeated case {key}")
        dest = combined[key] = {}
        for mode in ("raw", "rgss"):
            rows = case[mode]
            legacy = case["features"][mode]
            recordings._hashes(legacy)
            if legacy in features or legacy == ref[mode]["knots"]:
                raise ValueError("duplicate or wrong Grid Lite features")
            features.add(legacy)
            wanted = (*ROUTES, "c9", "npu13") if mode == "rgss" else (*ROUTES, *CONTROL)
            if set(rows) != set(wanted):
                raise ValueError(f"unexpected controls at {key} {mode}")
            dest[mode] = {}
            for name, row in rows.items():
                output, *values = row[: len(FIELDS)]
                extra = row[len(FIELDS) :]
                if len(row) != len(FIELDS) + (
                    len(recordings.FIELDS) - 1 if name in CONTROL else 0
                ):
                    raise ValueError(f"invalid video fields at {key} {mode} {name}")
                check_video(values)
                recordings._hashes(output)
                base = (
                    extra + [output] if name in CONTROL else ref[mode]["scores"][name]
                )
                recordings.check_score(base)
                if output != base[-1]:
                    raise ValueError(f"different pictures at {key} {mode} {name}")
                dest[mode][name] = (base, values)
    if missing:
        raise ValueError("incomplete video sweep")
    return combined


EXACT = "852x480"
NEAR = ("851x480", "853x480", "852x479", "852x481")


def cropped(original, scores, crop, recovery):
    """On a centred 1278x720 crop, 852x480 is exactly 1.5x on both axes."""
    required = {
        k: original["files"][k] for k in ("generic", "generic_known", "shared_known")
    }
    required.update(scores["chains"], recovery=recovery["executable"])
    recordings._hashes(crop["traces"], crop["captures"], *required.values())
    if (
        crop["output"] != "1278x720"
        or crop["first"] != 14
        or crop["fps"] != 30
        or crop["recordings"] != scores["recordings"]
        or crop["recordings"] != recovery["recordings"]["ledger"]
        or crop["binaries"] != required
        or crop["fields"] != recordings.FIELDS + list(video_scores.FIELDS)
    ):
        raise ValueError("unexpected crop or comparator")
    source = {
        c["clip"]: c
        for c in original["cases"]
        if c["group"] == "sweep" and c["size"] == EXACT
    }
    if len(source) != 12 or set(crop["clips"]) != set(source):
        raise ValueError("missing source clips")
    expected = {(clip, size) for clip in source for size in (EXACT, *NEAR)}
    used = set()
    combined = {}

    def remember(*values):
        recordings._hashes(*values)
        for v in values:
            if v in used:
                raise ValueError("repeated crop or reply")
            used.add(v)

    for name, clip in crop["clips"].items():
        remember(clip["truth"], clip["correspondence"])
        uncropped = original["clips"][name]
        if (
            not 0 < clip["accepted"] <= (uncropped["frames"] - 14) * 639 * 360
            or clip["truth"] == uncropped["truth"]
            or clip["opencv"] != uncropped["opencv"]
        ):
            raise ValueError("invalid registered reference")
    for case in crop["cases"]:
        name, size = key = case["clip"], case["size"]
        if key not in expected:
            raise ValueError("unexpected or repeated crop")
        expected.remove(key)
        n = original["clips"][name]["frames"]
        wrong = case["lab13_wrong"]
        if wrong != sorted(set(wrong)) or any(
            type(i) is not int or not 7 <= i < n for i in wrong
        ):
            raise ValueError("invalid release phase failures")
        combined[key] = {}
        for mode in ("raw", "rgss"):
            t = case[mode]
            remember(t["input"], t["knots"], t["features"])
            if (
                t["labels"] != source[name][mode]["labels"]
                or t["input"] == source[name][mode]["input"]
            ):
                raise ValueError("wrong crop input or labels")
            controls = {*ROUTES, "npu13", "c9"}
            if mode == "raw":
                controls.add("fsr")
            if size == EXACT:
                controls.add("general")
            if set(t["scores"]) != controls:
                raise ValueError("incomplete crop sweep")
            dest = combined[key][mode] = {}
            for arm, row in t["scores"].items():
                base = row[: len(recordings.FIELDS)]
                recordings.check_score(base)
                values = row[len(base) :]
                check_video(values)
                dest[arm] = (base, values)
            if size == EXACT and dest["general"][0][-1] == dest["full"][0][-1]:
                raise ValueError("1.5x specialist did not change the output")
    if expected:
        raise ValueError("missing crop cases")
    return combined


def changes(games, mode, route, control, size=None):
    """Change from a fixed control or from this route's own single frame."""
    if control == "single" and mode != "rgss":
        raise ValueError("choose four phases to compare with a single frame")
    if (
        mode not in ("raw", "rgss")
        or route not in (*ROUTES, "npu13", "c9")
        or control not in ("full", *CONTROL, "single", "lab", "general")
    ):
        raise ValueError("unknown mode, route or control")
    if mode == "rgss" and control == "fsr":
        raise ValueError("FSR requires the unshifted input")
    before, ref = ("raw", route) if control == "single" else (mode, control)
    if control == "lab":
        if route not in recordings.ROUTES:
            raise ValueError("route has no matched Lab 13 control")
        ref = "npu13" if route == "npu_reference" else "full"
    for key, modes in games.items():
        if size and key[1] != size:
            continue
        if ref not in modes[before]:
            raise ValueError("missing comparison for this size")
        b, y = modes[before][ref]
        a, x = modes[mode][route]
        delta = recordings.delta(a, b)
        yield (
            key,
            (delta[0], delta[2], delta[5], *(u - v for u, v in zip(x, y, strict=True))),
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recordings", type=Path)
    parser.add_argument("video", type=Path)
    parser.add_argument(
        "--against",
        choices=("full", *CONTROL, "single", "lab", "general"),
        default="lab",
    )
    parser.add_argument("--size")
    parser.add_argument(
        "--crop",
        type=Path,
        help="1.5x comparison, use --size neighbors for all four surrounding inputs",
    )
    parser.add_argument(
        "--agreement",
        action="store_true",
        help="check Lab 13 NPU against archived HTP replays",
    )
    parser.add_argument("--each", action="store_true")
    opts = parser.parse_args()
    raw, extra = opts.recordings.read_bytes(), json.loads(opts.video.read_bytes())
    games = joined(raw, extra)
    if opts.crop:
        if opts.agreement:
            parser.error("the agreement check uses the full frame")
        recovery = opts.crop.with_name("phase-recovery-26.json")
        games = cropped(
            json.loads(raw),
            extra,
            json.loads(opts.crop.read_bytes()),
            json.loads(recovery.read_bytes()),
        )
        opts.size = opts.size or EXACT
        if opts.size == "neighbors":
            games = {k: v for k, v in games.items() if k[1] in NEAR}
            opts.size = None
    if opts.against == "general" and not (opts.crop and opts.size == EXACT):
        parser.error("the general control runs on the exact 1.5x crop")
    if opts.agreement:
        if opts.size:
            parser.error("the archived check uses only 852x480")
        rows = agreement(json.loads(raw), extra)
        print("input pairs max_abs_image% screen% motion% rgb_mean rgb_p99.9 rgb_max")
        for mode in ("raw", "rgss"):
            values = [v for (clip, m), v in rows.items() if m == mode]
            maxima = [max(map(abs, c)) for c in zip(*values, strict=True)]
            print(mode, len(values), *(f"{x:.4f}" for x in maxima))
            if opts.each:
                for (clip, m), v in rows.items():
                    if mode == m:
                        print(clip, mode, *(f"{x:+.4f}" for x in v))
        return
    control = opts.against
    print(
        "input route pairs image% motion% detail_pp VMAF NEG XPSNR_Y U V lower_image lower_motion higher_VMAF higher_NEG"
    )
    for mode in ("raw", "rgss"):
        if (mode == "raw" and control == "single") or (
            mode == "rgss" and control == "fsr"
        ):
            continue
        routes = recordings.ROUTES if control == "lab" else (*ROUTES, "c9", "npu13")
        for route in routes:
            if route == control:
                continue
            pairs = list(changes(games, mode, route, control, opts.size))
            if not pairs:
                parser.error("no matching size")
            columns = list(zip(*(v for _, v in pairs), strict=True))
            print(
                mode,
                route,
                len(pairs),
                *(f"{statistics.fmean(c):+.3f}" for c in columns),
                *(sum(v < 0 for v in c) for c in columns[:2]),
                *(sum(v > 0 for v in c) for c in columns[3:5]),
            )
            if opts.each:
                for key, v in pairs:
                    print(*key, *(f"{x:+.4f}" for x in v))


if __name__ == "__main__":
    main()
