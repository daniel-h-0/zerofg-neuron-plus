"""Audit phase decisions and registered errors on the independent camera renders.

The JSON Lines output of tracking_holdout.py can be repacked with --collect.
Each source pair shares the same projection and the same warm-up for every
build. A dropped picture still affects image RMS but supplies no motion pair.
"""

import argparse
import json
import math
import statistics
from pathlib import Path

import tracking_holdout as test
from recording_pairs import _hashes
from tracking_pairs import parent


def collect(files, tracking):
    rows = {}
    builds = None
    for path in files:
        for line in path.read_text().splitlines():
            row = json.loads(line)
            if builds is None:
                builds = row["files"]
            if builds != row.pop("files"):
                raise ValueError("different binaries across runs")
            key = (row["index"], row["covered"], row["event"])
            if key in rows:
                raise ValueError("repeated trial")
            rows[key] = row
    return {
        "tracking": test.hitches.sha(tracking),
        "files": builds,
        "rows": [rows[k] for k in sorted(rows)],
    }


def check_results(values, event, index):
    roles = {k for k, _, _ in test.entries(event)}
    if values.keys() != roles:
        raise ValueError("incomplete arm set")
    order = test.mapping(event, index)
    count = len(order)
    shared = None
    matched = {}
    for key, (output, votes, scores, n) in values.items():
        _hashes(output)
        if len(votes) != (0 if event == "centered" else count - 7) or not set(
            votes
        ) <= set("0123"):
            raise ValueError("invalid phase trace")
        if shared is None:
            shared = n
        if (
            type(n) is not int
            or not 0 < n <= (count - test.hitches.FIRST) * math.prod(test.OUT)
            or n != shared
        ):
            raise ValueError("different or missing motion samples")
        if len(scores) != len(test.OUTPUT) or any(
            not math.isfinite(x) or x <= 0 for x in scores
        ):
            raise ValueError("invalid image statistics")
        if scores != matched.setdefault(output, scores):
            raise ValueError("same pictures with different errors")
        if key.endswith("_npu") and values[key.replace("_npu", "_gpu")][1] != votes:
            raise ValueError("tracker depends on correction route")


def audit(data, folder):
    tracking = parent(folder, "tracking-27.json", data["tracking"])
    early = parent(folder, "extinction-27.json", tracking["parent"])
    sparse = parent(folder, "sparse-26.json", tracking["sparse"])
    panel = parent(folder, "panel-placement-26.json", sparse["padded"])
    links = {
        "r7": tracking["files"]["chain"],
        "r6": early["files"]["chain"],
        "full": panel["binaries"]["release"],
        "worker": panel["binaries"]["kernels"],
    }
    builds = data["files"]
    _hashes(*builds.values())
    if set(builds) != set(links) | {"scorer", "render"} or any(
        builds[k] != v for k, v in links.items()
    ):
        raise ValueError("different build on the independent renders")
    cases = {
        (j, c, e): (i, list(s)) for i, s, c, j in test.scenarios() for e in test.EVENTS
    }
    controls = {}
    inputs = {}
    labels = {}
    for row in data["rows"]:
        j, c, e = row["index"], row["covered"], row["event"]
        if type(c) is not bool or type(j) is not int or type(row["camera"]) is not int:
            raise ValueError("unexpected render key")
        if cases.pop((j, c, e), None) != (row["camera"], row["size"]):
            raise ValueError("incomplete or duplicate render schedule")
        control = row["reference"]
        source = row["input"]
        if len(control) != 3 or control != controls.setdefault(row["camera"], control):
            raise ValueError("unmatched motion, object ID or reference image")
        if set(source) != {"in.rgba", "labels.txt", "knots"}:
            raise ValueError("missing source, ledger or reply")
        _hashes(*control, *source.values())
        if inputs.setdefault((j, c, e == "centered"), source) != source:
            raise ValueError("different inputs or replies across arrival schedules")
        ledger = source["labels.txt"]
        if labels.setdefault(e == "centered", ledger) != ledger:
            raise ValueError("different label sequence")
        check_results(row["results"], e, j)
    if cases or len({v[0] for v in controls.values()}) != len(test.CAMERAS):
        raise ValueError("missing or repeated scene")
    if len(set(labels.values())) != 2 or any(
        len({src[f] for src in inputs.values()}) != len(inputs)
        for f in ("in.rgba", "knots")
    ):
        raise ValueError("reused ledger, input or response")
    return data["rows"]


def compare(rows, event, route, baseline, covered=None):
    """Report RMS deltas in percent. Count actual changes to rendered bytes separately."""
    if baseline == "centered" and event != "clean":
        raise ValueError("history control needs consecutive pictures")
    ref = {
        (r["index"], r["covered"]): r["results"][route]
        for r in rows
        if r["event"] == "centered"
    }
    deltas = []
    prior = wrong = changed = total = 0
    for r in rows:
        if r["event"] != event or (covered is not None and covered != r["covered"]):
            continue
        values = r["results"]
        a = values[route]
        b = (
            ref[r["index"], r["covered"]]
            if baseline == "centered"
            else values[baseline]
        )
        mapping = test.mapping(event, r["index"])
        changed += a[0] != b[0]
        wrong += len(test.mistakes(a[1], mapping))
        prior += len(test.mistakes(b[1], mapping))
        total += len(a[1])
        deltas.append(
            [(a[2][i] / b[2][i] - 1) * 100 for i in (0, 1)]
            + [(a[2][2] - b[2][2]) * 100]
        )
    image, motion, detail = zip(*deltas, strict=True)
    return {
        "streams": len(deltas),
        "changed": changed,
        "votes": total,
        "wrong": wrong,
        "before": None if baseline == "centered" else prior,
        "image": statistics.mean(image),
        "motion": statistics.mean(motion),
        "detail": statistics.mean(detail),
        "image_wins": sum(x < 0 for x in image),
        "motion_wins": sum(x < 0 for x in motion),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument(
        "--collect",
        nargs="+",
        type=Path,
        help="rebuild with the complete JSON Lines set",
    )
    opts = parser.parse_args()
    target = opts.path
    data = (
        collect(opts.collect, target.with_name("tracking-27.json"))
        if opts.collect
        else json.loads(target.read_bytes())
    )
    rows = audit(data, target.parent)
    if opts.collect:
        target.write_text(
            json.dumps(data, separators=(",", ":"), allow_nan=False) + "\n"
        )
    for route in ("r7_gpu", "r7_npu"):
        for event in test.EVENTS:
            for other in (
                ["full"] if event == "centered" else ["full", route.replace("r7", "r6")]
            ):
                print(route, event, other, compare(rows, event, route, other))
        for covered in (False, True):
            print(
                route,
                "coverage" if covered else "direct",
                "add jitter",
                compare(rows, "clean", route, "centered", covered),
            )


if __name__ == "__main__":
    main()
