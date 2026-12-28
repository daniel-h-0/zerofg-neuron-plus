"""Check matched lighting replays and changes from the R3 camera tests.

Only changed replays carry a second set of scores. Bind the complete
ordered output, including unchanged sequences, to the R3 report.
"""

import argparse
import hashlib
import json
import statistics
from pathlib import Path

import phase_motion as chart
import surface_pairs as surfaces
from recording_pairs import _hashes


def routes(revision):
    return ("full", "gpu-r3", "npu-r3", "gpu-" + revision, "npu-" + revision)


ROUTES = routes("r4")
ROWS = {
    "chart": list(chart.REGIONS),
    "lights": list(chart.PERIODS),
    "pulses": [list(x) for x in zip(chart.PULSES, chart.AMPLITUDES, strict=True)],
    "drift": [[r, n] for r in (False, True) for n in chart.NOISE],
}
COUNTS = {"camera": 126, "clean": 144, "moving": 96, "recorded": 192}


def controls(parent, group):
    """Yield scores and output digest in archive order, GPU before NPU."""
    for row in parent[group]:
        if group == "moving":
            yield row["scores"]
            continue
        for arm in ("gpu", "npu"):
            if group == "recorded":
                s = row["rgss"]["scores"][arm]
                yield [s[i] for i in (0, 1, 2, 5, 6)]
            else:
                prefix = "jitter-" if group == "camera" else "after-"
                yield row["scores"][prefix + arm]


def check_replays(replays, parent):
    if replays.keys() != COUNTS.keys():
        raise ValueError("missing replay set")
    for group, report in replays.items():
        new = report["changes"]
        if not new.keys() <= {str(i) for i in range(COUNTS[group])}:
            raise ValueError("unknown replay")
        out = hashlib.sha256()
        refs = list(controls(parent, group))
        if len(refs) != COUNTS[group]:
            raise ValueError("wrong number of controls")
        for i, ref in enumerate(refs):
            row = new.get(str(i), ref)
            if str(i) in new and row[-1] == ref[-1]:
                raise ValueError("scores changed for identical pixels")
            surfaces.nonnegative(row[:-1], len(ref) - 1)
            _hashes(row[-1])
            out.update(bytes.fromhex(row[-1]))
        if report["outputs"] != out.hexdigest():
            raise ValueError("missing or reordered output")


def checked(data, parent, *, revision="r4"):
    names = routes(revision)
    files = data["files"]
    _hashes(*files.values())
    if data["charts"].keys() != ROWS.keys():
        raise ValueError("incomplete lighting charts")
    old = parent["files"]
    chains = {"full": old["full_jitter"], "r3": old["chain"], revision: files["chain"]}
    if len(set(chains.values())) != 3:
        raise ValueError("same executable for different builds")
    check_replays(data["replays"], parent)
    labels = next(iter(parent["motion_charts"]["chart"]["full"]["cases"].values()))[
        "labels"
    ]
    merged = {}
    sources, references, packets = {}, {}, {}
    for name, rows in ROWS.items():
        base = parent["motion_charts"].get(name, {})
        runs = data["charts"][name]
        if set(runs) != set(names) - base.keys():
            raise ValueError("incomplete or replaced control")
        group = merged[name] = {arm: runs.get(arm, base.get(arm)) for arm in names}
        sizes = chart.SIZES if base else chart.EXTRA_SIZES
        for arm, record in group.items():
            worker = old["worker"] if arm.startswith("npu-") else None
            if (
                record["chain"] != chains[arm.split("-")[-1]]
                or record["worker"] != worker
                or record["full"] is not (arm == "full")
                or record["rows"] != rows
                or record["fields"] != list(chart.FIELDS)
                or record["cases"].keys() != {f"{w}x{h}" for w, h in sizes}
            ):
                raise ValueError("wrong lighting setup")
            for size, case in record["cases"].items():
                _hashes(case["source"], case["reference"], case["output"])
                key = (name, size)
                if worker:
                    _hashes(case["packet"])
                    packets.setdefault(key, case["packet"])
                if (
                    case["source"] != sources.setdefault(key, case["source"])
                    or case["reference"]
                    != references.setdefault(key, case["reference"])
                    or case["packet"] != (packets[key] if worker else None)
                    or case["labels"] != labels
                    or len(case["metrics"]) != len(rows)
                ):
                    raise ValueError("unpaired lighting test")
                for cell in case["metrics"]:
                    surfaces.nonnegative(cell, len(chart.FIELDS))
    if (
        len(set(sources.values())),
        len(set(packets.values())),
        len(set(references.values())),
    ) != (16, 16, 7):
        raise ValueError("unexpected reuse of inputs, replies or references")
    return merged


def load(path):
    data = json.loads(path.read_bytes())
    previous = path.with_name("placement-26.json")
    if hashlib.sha256(previous.read_bytes()).hexdigest() != data["placement"]:
        raise ValueError("wrong parent report")
    parent = surfaces.load(previous)[0]
    return checked(data, parent), data, parent


def mean(trial, column=0, row=None):
    return statistics.mean(
        values[column]
        for case in trial["cases"].values()
        for i, values in enumerate(case["metrics"])
        if row is None or i == row
    )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("path", type=Path)
    p.add_argument("--field", choices=chart.FIELDS, default="image")
    args = p.parse_args()
    groups, data, _ = load(args.path)
    column = chart.FIELDS.index(args.field)
    print(args.field, *ROUTES)
    for title, group in groups.items():
        for r, name in enumerate(ROWS[title]):
            print(title, name, *(f"{mean(group[a], column, r):.4f}" for a in ROUTES))
        print(title, "mean", *(f"{mean(group[a], column):.4f}" for a in ROUTES))
    for group, count in COUNTS.items():
        print(group, len(data["replays"][group]["changes"]), "changed of", count)


if __name__ == "__main__":
    main()
