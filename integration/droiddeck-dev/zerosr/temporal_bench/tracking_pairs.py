"""Recompute automatic and labelled comparisons, tracking failures and recovery.

The centered control and the known-order Full run come from the same 1080p
windows. They answer different questions from image scores with tracking
enabled on both sides. Every count below comes from a decision string.
"""

import argparse
import hashlib
import json
import math
import statistics
from pathlib import Path

import phase_trace
import sparse_phase
import tracking_replay as replay
import tracking_starts
from recording_pairs import ROUTES, _hashes

FILES = {"chain", "header", "shader", "arm64", "library", "pixel"}


def parent(folder, name, expected):
    raw = (folder / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != expected:
        raise ValueError(f"wrong parent {name}")
    return json.loads(raw)


def checksums(charts, revision):
    h = hashlib.sha256()
    for key, rows in sorted(charts.items()):
        for arm in ("gpu-", "npu-"):
            cases = rows[arm + revision]["cases"]
            for size, case in sorted(cases.items()):
                h.update(json.dumps([key, arm, size, case["output"]]).encode())
    return h.hexdigest()


def panel_map(panel):
    rows = {q["clip"] + "-" + q["size"]: q for q in panel["cases"]}
    if len(rows) != len(panel["cases"]):
        raise ValueError("repeated recording")
    return rows


def check_natural(samples, earlier, rows):
    if samples.keys() != rows.keys() or samples.keys() != earlier.keys():
        raise ValueError("wrong automatic comparison set")
    for key, case in rows.items():
        trial = samples[key]
        current = case["rgss"]
        names = {"full", *ROUTES}
        if case["size"] == "852x480":
            names.add("pixel")
            if trial.get("pixel", [None, None])[1] != trial["full"][1]:
                raise ValueError("alternate read changed the tracker")
        if names != trial.keys() or trial["gpu"][1] != trial["npu_reference"][1]:
            raise ValueError("missing route or different phase decisions")
        locked = current["locked"]
        full = current["scores"]["full"]
        checked = {full[6]: [full[i] for i in (0, 1, 2, 5)]}
        for arm in ROUTES:
            previous, _, scores = earlier[key][arm]
            checked[previous] = scores
        for output, votes, scores in trial.values():
            _hashes(output)
            phase_trace.score(votes, "0" * locked, phase_trace.LOCK)
            if len(scores) != 4 or not all(math.isfinite(k) and k > 0 for k in scores):
                raise ValueError("invalid automatic error or detail")
            if not all(
                math.isclose(a, b, rel_tol=0, abs_tol=1e-8)
                for a, b in zip(scores, checked.setdefault(output, scores), strict=True)
            ):
                raise ValueError("same picture with different scores")


def counts(groups):
    """Each pair contains before and after. For 'clean', score the entire stream."""
    summary = {}
    for votes, count, at, events in groups:
        if set(votes) != set(events):
            raise ValueError("wrong set of faults")
        for event, pair in votes.items():
            if len(pair) != 2:
                raise ValueError("expected two chains")
            target = replay.timeline(count, at, event)[2]
            cut = phase_trace.LOCK if event == "clean" else at
            for idx, sequence in enumerate(pair):
                values = phase_trace.score(sequence, target, cut)
                row = summary.setdefault(event, [{}, {}])[idx]
                for field, value in zip(phase_trace.FIELDS, values, strict=True):
                    row[field] = row.get(field, 0) + value
    return summary


def camera_cases(cameras):
    specs = list(replay.cases())
    if cameras.keys() != {replay.key(s) for s in specs}:
        raise ValueError("incomplete motion suite")
    seen = set()
    for spec in specs:
        record = cameras[replay.key(spec)]
        _hashes(record["source"])
        if record["source"] in seen:
            raise ValueError("repeated camera trajectory")
        seen.add(record["source"])
        yield record["votes"], replay.N, 15 + spec[-1] % 4, replay.CAMERA


def faults(samples, rows, schedule):
    if samples.keys() != rows.keys():
        raise ValueError("different recordings in the fault test")
    for key, case in rows.items():
        n = case["rgss"]["corrected"]
        yield samples[key], n, replay.schedules(n)[schedule], replay.FAULTS


def small_cases(changes, previous):
    if not changes.keys() <= set(map(str, range(len(previous)))):
        raise ValueError("unknown small region")
    wrong = [0, 0]
    total = [0, 0]
    for i, trial in enumerate(previous):
        control = trial["votes"]["sparse"]
        votes = changes.get(str(i), control)
        if votes.keys() != control.keys() or (str(i) in changes and votes == control):
            raise ValueError("incomplete or redundant vote change")
        for shift, sequence in votes.items():
            k = int(shift != "0")
            errors = sparse_phase.errors(sequence, int(shift))
            start = sparse_phase.SHIFT if k else phase_trace.LOCK
            if any(i < start for i in errors):
                raise ValueError("early error in sparse recovery")
            wrong[k] += len(errors)
            total[k] += len(sequence) + phase_trace.LOCK - start
    return list(zip(wrong, total, strict=True))


def ratios(samples, rows, size, arm, comparison):
    """Return image and motion errors in percent by recording, lower is better."""
    for key, case in rows.items():
        if case["size"] != size:
            continue
        sample = samples[key]
        if comparison == "centered":
            direct = case["raw"]["scores"]
            current, control = direct[arm], direct["full"]
        else:
            current = sample[arm][2]
            if comparison == "automatic":
                control = sample["full"][2]
            elif comparison == "labelled Full":
                control = case["rgss"]["scores"]["full"]
            elif comparison == "add jitter":
                control = case["raw"]["scores"][arm]
            else:
                raise ValueError("unknown comparison")
        yield tuple(100 * (current[i] / control[i] - 1) for i in (0, 2))


def audit(data, folder):
    before = parent(folder, "extinction-27.json", data["parent"])
    sparse = parent(folder, "sparse-26.json", data["sparse"])
    panel = parent(folder, "panel-placement-26.json", sparse["padded"])
    if before["sparse"] != data["sparse"] or data["files"].keys() != FILES:
        raise ValueError("unrelated build")
    _hashes(*data["files"].values())
    if data["files"]["chain"] in (
        before["files"]["chain"],
        panel["binaries"]["release"],
        data["files"]["pixel"],
    ):
        raise ValueError("same binary for different builds")
    controls = {k: v["outputs"] for k, v in before["replays"].items()}
    if data["replays"] != controls or data["charts"] != checksums(
        before["charts"], "r6"
    ):
        raise ValueError("control output changed")
    rows = panel_map(panel)
    check_natural(data["automatic"], before["automatic"], rows)
    if data["faults"].keys() != replay.schedules(48).keys():
        raise ValueError("incomplete fault schedule")
    table, _ = phase_trace.audit_data(data, folder)
    return {
        "natural": {
            arm: sum(
                len(v[arm][1]) - v[arm][1].count("0")
                for v in data["automatic"].values()
            )
            for arm in ("full", *ROUTES)
        },
        "faults": {s: counts(faults(r, rows, s)) for s, r in data["faults"].items()},
        "camera": counts(camera_cases(data["camera"])),
        "starts": tracking_starts.audit(
            data["starts"],
            rows,
            [
                panel["binaries"]["release"],
                before["files"]["chain"],
                data["files"]["chain"],
            ],
        ),
        "small": small_cases(data["small"], sparse["small"]),
        "broad": phase_trace.totals(table),
    }, rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    args = parser.parse_args()
    data = json.loads(args.path.read_bytes())
    summary, rows = audit(data, args.path.parent)
    print(json.dumps(summary, indent=2))
    print(
        "Window, route, comparison, mean % image / motion error, clips with lower error"
    )
    for size in ("640x360", "852x480"):
        for arm in ROUTES:
            for comparison in ("centered", "labelled Full", "automatic", "add jitter"):
                deltas = ratios(data["automatic"], rows, size, arm, comparison)
                columns = list(zip(*deltas, strict=True))
                print(
                    size,
                    arm,
                    comparison,
                    *[round(statistics.mean(v), 3) for v in columns],
                    *[sum(x < 0 for x in v) for v in columns],
                )


if __name__ == "__main__":
    main()
