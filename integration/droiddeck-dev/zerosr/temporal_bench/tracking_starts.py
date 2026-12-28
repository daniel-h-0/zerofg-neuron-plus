"""Score wrong initial labels and missing submissions using the registered windows.

A submission gap is visible in both label and picture order. It differs
from an unreported skip, where a new picture still carries the next label.
Play all registered trials with the same input rates and no feedback from
the labels used for scoring. The initial response counts from lock onward.
"""

import argparse
import json
import subprocess
import tempfile
from pathlib import Path

import phase_trace
import tracking_replay as replay
from specialist_window import WINDOWS, convert

OPTIONS = {
    "offset": [(j, 0) for j in (1, 2, 3)],
    "gap": [(0, k) for k in (4, 7, 11)],
    "both": [(j, 7) for j in (1, 2, 3)],
}


def order(count, advance, drop):
    if (advance, drop) not in [item for rows in OPTIONS.values() for item in rows]:
        raise ValueError("unknown start test")
    # chain_replay applies the offset before dropping submissions. The
    # period is measured in submitted labels, including a nonzero lead.
    rows = [
        i for i in range(advance, advance + count) if not (drop and i and i % drop == 0)
    ]
    if len(rows) <= phase_trace.LOCK + 1:
        raise ValueError("not enough pictures")
    return rows, str(-advance % 4) * (len(rows) - phase_trace.LOCK)


def key(advance, drop):
    return f"{advance}/{drop}"


def run(chains, folder, window):
    mode = window["rgss"]
    dims = WINDOWS[window["size"]]
    w, h = dims.input_size
    ledger = (folder / "labels.txt").resolve()
    raw = folder / "in.rgba"
    if replay.digest(raw) != mode["input"] or replay.digest(ledger) != mode["labels"]:
        raise ValueError("wrong input window")
    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / "in.rgba"
        with raw.open("rb") as a, source.open("wb") as b:
            count = convert(dims, a, b)
        if count != mode["corrected"] or replay.digest(source) != mode["padded"]:
            raise ValueError("different specialist placement")
        votes = {}
        for cases in OPTIONS.values():
            for advance, gap in cases:
                labels, _ = order(count, advance, gap)
                results = votes[key(advance, gap)] = []
                for i, exe in enumerate(chains):
                    ops = [f"lead={advance}", f"drop={gap}"]
                    args = [
                        exe.resolve(),
                        source,
                        ledger,
                        "/dev/null",
                        f"size={w}x{h}",
                        "out=1920x1080",
                        "sharp=0.20",
                        "temporal=1",
                        "grid=full" if i == 0 else "grid=any",
                        *ops,
                    ]
                    p = subprocess.run(
                        args, cwd=tmp, text=True, check=True, capture_output=True
                    )
                    if (
                        f"Grid dispatches or matched responses: {len(labels)}"
                        not in p.stderr.splitlines()
                    ):
                        raise ValueError("missing output in arrival test")
                    results.append(
                        replay.decisions(p.stdout, labels, phase_trace.LOCK + 1)
                    )
    return votes


def audit(data, windows, chains):
    if (
        data.keys() != {"chains", "votes"}
        or data["chains"] != chains
        or len(set(chains)) != 3
        or data["votes"].keys() != windows.keys()
    ):
        raise ValueError("wrong builds or recordings in start test")
    summary = {}
    for name, record in data["votes"].items():
        expected = {key(*case) for group in OPTIONS.values() for case in group}
        if record.keys() != expected:
            raise ValueError("unknown start schedule")
        count = windows[name]["rgss"]["corrected"]
        for group, cases in OPTIONS.items():
            total = summary.setdefault(group, [{} for _ in chains])
            for spec in cases:
                _, truth = order(count, *spec)
                for row, sequence in zip(total, record[key(*spec)], strict=True):
                    values = phase_trace.score(sequence, truth, phase_trace.LOCK)
                    for field, n in zip(phase_trace.FIELDS, values, strict=True):
                        row[field] = row.get(field, 0) + n
    return summary


def main():
    from tracking_pairs import panel_map

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("panel", type=Path, help="panel-placement-26.json")
    parser.add_argument("full", type=Path)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument(
        "footage",
        nargs=2,
        type=Path,
        help="two roots with <clip>/<size>/rgss, in order of increasing input size",
    )
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    windows = panel_map(json.loads(args.panel.read_bytes()))
    sources = dict(zip(("640x360", "852x480"), args.footage, strict=True))
    chains = [args.full, args.before, args.after]
    files = list(map(replay.digest, chains))
    cases = {}
    for i, (name, row) in enumerate(windows.items(), 1):
        path = sources[row["size"]] / row["clip"] / row["size"] / "rgss"
        cases[name] = run(chains, path, row)
        print(i, name, flush=True)
    results = {"chains": files, "votes": cases}
    print(audit(results, windows, files))
    with args.out.open("x") as dst:
        json.dump(results, dst, separators=(",", ":"))
        dst.write("\n")


if __name__ == "__main__":
    main()
