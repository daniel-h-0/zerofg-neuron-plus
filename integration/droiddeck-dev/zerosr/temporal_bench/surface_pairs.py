"""Compare ZeroSR surface noise with detail on known images.

One archive keeps measurements from several tests. The camera crops
have no high-resolution truth. The charts have known frequencies.
Frozen and moving renders have truth. The resampled recordings have
estimated motion. Never average across these tests.
"""

import argparse
import hashlib
import json
import math
import statistics
from pathlib import Path

import camera_controls
import camera_pairs as camera
import recording_pairs as video
from recording_video import joined

PARENTS = ("camera-26", "camera-truth", "sources-26", "recordings-26", "game-video-26")
ROUTES = tuple(m + "-" + a for m in camera.MODES for a in camera.ROUTES)
PROFILES = (
    *ROUTES,
    *(m + "-" + a for m in camera.MODES for a in ("full", "npu13")),
    *("after-" + r for r in ROUTES),
)
STAGES = tuple(k + "-" + a for k in ("before", "after") for a in camera.ROUTES)
SIZES = ("512x288", "454x255", "384x216", "614x346", "580x327", "690x386")
REGIONS = {"live-ac7k_w1": [947, 713, 970, 749], "live-ac7j_p1": [1316, 370, 1428, 431]}
FILES = {
    "worker",
    "chain",
    "prior",
    "full",
    "full_jitter",
    "zsr_weights.h",
    "jsr_acc_half_frag.h",
    "zsr_temporal_weights.glsl",
    "npu_sr/knot_weights.h",
    "jsr_acc_any_frag.h",
    "zsr_out_frag.h",
    "zsr_spatial.h",
}


def nonnegative(values, n):
    if len(values) != n or not all(math.isfinite(x) and x >= 0 for x in values):
        raise ValueError("invalid surface measurement")


def by(rows, fields):
    result = {tuple(c[k] for k in fields): c for c in rows}
    if len(result) != len(rows):
        raise ValueError("duplicate replay")
    return result


def paired(rows, controls, *keys):
    a, b = by(rows, keys), by(controls, keys)
    if not a or a.keys() != b.keys():
        raise ValueError("incomplete replay set")
    return ((a[k], b[k]) for k in a)


def check_camera(report, original):
    if report["metrics"] != ["high", "grid", "change", "red_blue", "cycle"] or report[
        "groups"
    ] != ["quiet", "phase", "flat"]:
        raise ValueError("unexpected tile columns")
    for r, q in paired(report["camera"], original["cases"], "clip", "size"):
        if (
            r["source"] != q["source"]
            or r["labels"] != q["labels"]
            or r["packet"] != q["packets"]["npu"]
            or set(r["scores"]) != set(ROUTES)
            or set(r["totals"]) != set(PROFILES)
        ):
            raise ValueError("unmatched camera sample")
        video._hashes(r["surface_source"], r["surface_mask"])
        if len(r["counts"]) != 3 or any(
            type(n) is not int or not 0 <= n <= 14400 for n in r["counts"]
        ):
            raise ValueError("invalid tile count")
        for table in r["totals"].values():
            for count, v in zip(r["counts"], table, strict=True):
                nonnegative(v, 5)
                if (not count and any(v)) or v[1] > v[0] + 1e-5 * max(1, v[0]):
                    raise ValueError("impossible tile energy")
        for score in r["scores"].values():
            video._hashes(score[-1])
            if len(score) != len(camera.COLUMNS) or not all(
                math.isfinite(x) and (k.endswith("_contrast") or x > 0)
                for k, x in zip(camera.COLUMNS[:-1], score[:-1])
            ):
                raise ValueError("invalid camera score")
    regions = by(report["regions"], ("clip",))
    if set(regions) != {(n,) for n in REGIONS}:
        raise ValueError("missing inspected region")
    names = {
        m + "-" + a
        for m in camera.MODES
        for a in ("full", "gpu", "npu", "revised-gpu", "revised-npu")
    }
    for (name,), r in regions.items():
        if (
            r["size"] != "1280x720"
            or r["box"] != REGIONS[name]
            or set(r["scores"]) != names
        ):
            raise ValueError("different inspected region or profiles")
        if set(r["ablation"]) != {
            "jitter-same_gpu",
            "jitter-same_npu",
            "old",
            "plain",
            "pick.0",
            "trust",
        }:
            raise ValueError("missing diagnostic control")
        nonnegative(r["source_means"], 12)
        nonnegative([r["repeat_rms"]], 1)
        for v in (*r["scores"].values(), *r["ablation"].values()):
            nonnegative(v, 6)


def check_charts(report):
    if (
        report["chart_rows"] != ["phase", "grain", "weak", "strong"]
        or report["chart_columns"] != ["rms", "high", "change", "tint", "gain", "extra"]
        or set(by(report["charts"], ("mode", "size")))
        != {(m, s) for m in camera.MODES for s in SIZES}
    ):
        raise ValueError("incomplete chart")
    sources, packets, references = set(), set(), set()
    for case in report["charts"]:
        video._hashes(case["source"], case["labels"], case["packet"], case["ref"])
        sources.add(case["source"])
        packets.add(case["packet"])
        references.add(case["ref"])
        if set(case["trials"]) != {"full", *STAGES}:
            raise ValueError("wrong chart routes")
        for digest, table in case["trials"].values():
            video._hashes(digest)
            if len(table) != 4 or any(len(line) != 4 for line in table):
                raise ValueError("missing chart patch")
            for line in table:
                for values in line:
                    nonnegative(values, 6)
    if len(sources) != 12 or len(packets) != 12 or len(references) != 1:
        raise ValueError("reused chart or unmatched target")


def check_previous(report, previous):
    """Hold inputs, tile selection and controls fixed across surface revisions."""
    for row, ref in paired(report["camera"], previous["camera"], "clip", "size"):
        if any(
            row[k] != ref[k] for k in ("surface_source", "surface_mask", "counts")
        ) or any(
            row["totals"][k] != ref["totals"][k]
            for k in PROFILES
            if not k.startswith("after-")
        ):
            raise ValueError("changed camera tile selection or baseline")
    for row, ref in paired(report["regions"], previous["regions"], "clip"):
        if row["ablation"] != ref["ablation"] or any(
            v != ref["scores"][k]
            for k, v in row["scores"].items()
            if "-revised-" not in k
        ):
            raise ValueError("different inspected controls")
    for row, ref in paired(report["charts"], previous["charts"], "size", "mode"):
        if any(row[k] != ref[k] for k in ("source", "labels", "ref", "packet")) or any(
            row["trials"][k] != ref["trials"][k]
            for k in ("full", "before-gpu", "before-npu")
        ):
            raise ValueError("changed chart inputs or controls")
    for row, ref in paired(report["clean"], previous["clean"], "seed", "size", "kind"):
        if any(
            row["scores"][k] != ref["scores"][k] for k in ("before-gpu", "before-npu")
        ):
            raise ValueError("changed frozen scene baseline")


def check_motion_charts(report, previous):
    """Require seven aligned replays at every size, including both earlier builds."""
    files = report["files"]
    originals = previous["files"]
    if any(files[k] != originals[k] for k in ("prior", "worker", "full_jitter")):
        raise ValueError("wrong reference executables")
    versions = {"first": files["prior"], "r2": originals["chain"], "r3": files["chain"]}
    if len(set(versions.values())) != 3:
        raise ValueError("expected three distinct replay builds")
    routes = {"full": files["full_jitter"]}
    routes.update({f"{r}-{k}": v for k, v in versions.items() for r in camera.ROUTES})
    dimensions = {"384x216", "512x288", "454x255", "632x357"}
    charts = {
        "chart": [
            "bias",
            "bias_noise",
            "weak",
            "track",
            "reveal",
            "colour",
            "step",
            "pulse",
            "loop",
            "wire",
            "pan",
            "hud",
        ],
        "lights": [2, 3, 3.5, 3.9, 4, 4.1, 4.5, 5, 6, 8, 12, 24],
    }
    sources, references, packets, labels = {}, {}, {}, set()
    if report["motion_charts"].keys() != charts.keys():
        raise ValueError("missing motion chart")
    for chart, rows in charts.items():
        runs = report["motion_charts"][chart]
        if runs.keys() != routes.keys():
            raise ValueError("incomplete route set")
        for route, chain in routes.items():
            worker = files["worker"] if route.startswith("npu-") else None
            run = runs[route]
            if (
                run["fields"]
                != ["image", "change", "high", "red_blue", "fall", "peak_change"]
                or run["rows"] != rows
                or run["chain"] != chain
                or run["worker"] != worker
                or run["full"] is not (route == "full")
                or run["cases"].keys() != dimensions
            ):
                raise ValueError("wrong chart configuration")
            for size, case in run["cases"].items():
                video._hashes(
                    case["source"], case["labels"], case["reference"], case["output"]
                )
                key = chart, size
                labels.add(case["labels"])
                if worker:
                    video._hashes(case["packet"])
                    packets.setdefault(key, case["packet"])
                if (
                    sources.setdefault(key, case["source"]) != case["source"]
                    or references.setdefault(chart, case["reference"])
                    != case["reference"]
                    or case["packet"] != (packets[key] if worker else None)
                    or len(case["metrics"]) != len(rows)
                ):
                    raise ValueError("unmatched chart replay")
                for values in case["metrics"]:
                    nonnegative(values, 6)
    # The 44 frames start at phase zero. Catch an entirely rotated set too.
    offsets = ("-0.125 -0.375", "0.375 -0.125", "-0.375 0.125", "0.125 0.375")
    ledger = "".join(f"{t} {t % 4} {offsets[t % 4]}\n" for t in range(44))
    if (
        labels != {hashlib.sha256(ledger.encode()).hexdigest()}
        or len(set(references.values())) != len(charts)
        or len(set(sources.values())) != len(sources)
        or len(set(packets.values())) != len(sources)
    ):
        raise ValueError("inconsistent phase, input or reference")


def check_renders(report, truth, moving):
    for row, ref in paired(report["clean"], truth["cases"], "seed", "size", "kind"):
        if set(row["scores"]) != set(STAGES):
            raise ValueError("missing frozen scene route")
        for name, x in row["scores"].items():
            nonnegative(x[:-1], 4)
            video._hashes(x[-1])
            if name.startswith("before-"):
                q = ref["scores"]["jitter-" + name.split("-")[1]]
                if x[-1] != q[-1] or abs(x[0] - q[2]) > 0.0001:
                    raise ValueError("changed frozen control")
    if len(report["moving"]) != len(moving["cases"]) or len(report["moving"]) != 96:
        raise ValueError("incomplete motion test")
    for row, ref in zip(report["moving"], moving["cases"]):
        if row["source"] != ref["tests"]["rgss"]["source"]:
            raise ValueError("unmatched moving source")
        nonnegative(row["scores"][:-1], 4)
        video._hashes(row["scores"][-1])


def check_recordings(report, registered):
    if report["video_columns"] != video.FIELDS:
        raise ValueError("unexpected video columns")
    sweep = [c for c in registered["cases"] if c["group"] == "sweep"]
    for trial, ref in paired(report["recorded"], sweep, "clip", "size"):
        for mode in ("raw", "rgss"):
            test = trial[mode]
            if any(
                test[k] != ref[mode][k] for k in ("input", "knots", "labels")
            ) or set(test["scores"]) != set(camera.ROUTES):
                raise ValueError("unmatched recording input, phase or packet")
            for v in test["scores"].values():
                video.check_score(v)


def load(path, folder=camera.EVIDENCE):
    report = json.loads(path.read_bytes())
    raw = [(folder / (k + ".json")).read_bytes() for k in PARENTS]
    if report["version"] not in (1, 2) or report["parents"] != {
        n: hashlib.sha256(b).hexdigest() for n, b in zip(PARENTS, raw)
    }:
        raise ValueError("wrong archive or parent measurements")
    original, truth, moving, registered, scores = map(json.loads, raw)
    camera.validate(original)
    camera_controls.validate_truth(truth)
    controls = joined(raw[3], scores)
    f = report["files"]
    video._hashes(*f.values())
    required = FILES | ({"zsr_placement.glsl"} if report["version"] == 2 else set())
    if (
        set(f) != required
        or f["zsr_weights.h"] != registered["files"]["compositor/zsr_weights.h"]
        or f["npu_sr/knot_weights.h"] != registered["files"]["npu_sr/knot_weights.h"]
        or f["worker"] != registered["files"]["int8_reference"]
        or f["worker"] != original["tools"]["knot"]
        or f["full"] != original["tools"]["exact-old"]
        or f["full_jitter"] != original["tools"]["exact-fix"]
        or f["chain"] == f["prior"]
    ):
        raise ValueError("wrong model controls")
    check_camera(report, original)
    check_charts(report)
    check_renders(report, truth, moving)
    check_recordings(report, registered)
    if report["version"] == 2:
        prev = (folder / "surfaces-26.json").read_bytes()
        if report["previous"] != hashlib.sha256(prev).hexdigest():
            raise ValueError("wrong previous revision")
        previous = json.loads(prev)
        check_previous(report, previous)
        check_motion_charts(report, previous)
    return report, controls, moving


def pool(rows, profile, group):
    """Root of pooled tile MSE. An empty group contributes no weight."""
    n = sum(row["counts"][group] for row in rows)
    if not n:
        raise ValueError("no observations")
    return n, [
        math.sqrt(math.fsum(r["totals"][profile][group][j] for r in rows) / n)
        for j in range(5)
    ]


def columns(rows):
    return [statistics.fmean(column) for column in zip(*rows, strict=True)]


def replay_deltas(rows, controls, mode, route, baseline):
    for row in rows:
        trial = row[mode]["scores"][route]
        if baseline == "single":
            if mode != "rgss":
                raise ValueError("expected a temporal trial")
            ref = row["raw"]["scores"][route]
        else:
            ref = controls[row["clip"], row["size"]][mode][baseline][0]
        yield video.delta(trial, ref)


def render_deltas(report, source, route):
    """Frozen image/phase/detail/extra and moving image/motion/detail/change."""

    def delta(x, y):
        return [
            100 * (a - b) if j == 2 else 100 * (a / b - 1)
            for j, (a, b) in enumerate(zip(x[:4], y[:4], strict=True))
        ]

    if route == "moving":
        return [
            delta(r["scores"], c["tests"]["rgss"]["results"]["npu_reference"])
            for r, c in zip(report["moving"], source["cases"], strict=True)
        ]
    return [
        delta(c["scores"]["after-" + route], c["scores"]["before-" + route])
        for c in report["clean"]
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    args = parser.parse_args()
    report, controls, source = load(args.path)

    def show(title, values):
        print(title, " ".join(f"{v:.5f}" for v in values))

    for r in report["regions"]:
        print(r["clip"], r["box"], "high grid red_blue change frame5_high frame5_grid")
        for name, v in r["scores"].items():
            show(name, v)
        show("aligned means", r["source_means"])
        show("same phase RMS", [r["repeat_rms"]])
        for name, v in r["ablation"].items():
            show(name, v)
    print("Pooled RMS", *report["metrics"])
    for size in camera.SIZES:
        subset = [r for r in report["camera"] if r["size"] == size]
        for index, group in enumerate(report["groups"]):
            for p in PROFILES:
                n, scores = pool(subset, p, index)
                show(f"{size} {group} {n} {p}", scores)
    print("Chart", *report["chart_columns"])
    for mode in camera.MODES:
        for n in ("full", *STAGES):
            for i, kind in enumerate(report["chart_rows"]):
                scores = columns(
                    [
                        v
                        for c in report["charts"]
                        if c["mode"] == mode
                        for v in c["trials"][n][1][i]
                    ]
                )
                show(f"{mode} {n} {kind}", scores)
    for chart, runs in report.get("motion_charts", {}).items():
        print(chart, *runs["full"]["fields"])
        for arm, run in runs.items():
            for index, row in enumerate(run["rows"]):
                show(
                    f"{arm} {row}",
                    columns([v["metrics"][index] for v in run["cases"].values()]),
                )
    print("Frozen/moving deltas, detail in percentage points")
    for name in (*camera.ROUTES, "moving"):
        values = render_deltas(report, source, name)
        show(name, columns(values))
        show(name + " maximum", map(max, zip(*values)))
    print("Recorded deltas", *video.FIELDS[:-1], "image and motion wins")
    for mode in ("raw", "rgss"):
        for route, prior in zip(camera.ROUTES, video.ROUTES):
            targets = [prior, "full"]
            if route == "npu":
                targets.append("npu13")
            if mode == "rgss":
                targets.append("single")
            for ref in targets:
                v = list(replay_deltas(report["recorded"], controls, mode, route, ref))
                show(
                    f"{mode} {route} v {ref}",
                    [*columns(v), *(sum(x[k] < 0 for x in v) for k in (0, 2))],
                )


if __name__ == "__main__":
    main()
