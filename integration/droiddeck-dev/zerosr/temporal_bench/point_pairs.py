"""Verify paired point-light runs, including every single-frame control."""

import numpy as np
import point_chart as chart
from recording_pairs import _hashes

SIZES = {f"{w}x{h}": (w, h) for w, h in chart.SIZES}


def routes(mode):
    versions = ("r5", "r6") if mode == "single" else ("sparse", "r5", "r6")
    return ("full", *(arm + "-" + v for v in versions for arm in ("gpu", "npu")))


def check_scores(scores):
    if len(scores) != len(chart.SIGMA):
        raise ValueError("missing light width")
    for row in scores:
        if len(row) != len(chart.MOTION):
            raise ValueError("missing light movement")
        for motion, values in zip(chart.MOTION, row, strict=True):
            n = len(chart.FIELDS) if motion == "blink" else 6
            if len(values) != n or not np.isfinite(values).all():
                raise ValueError("invalid light measurements")
            # Peak bias and the peak bias immediately after reappearance are signed.
            if any(x < 0 for i, x in enumerate(values) if i not in (3, 9)):
                raise ValueError("negative light error")


def check(points, chains, worker, *, regenerate=False):
    """Require identical pixels, labels and correction packets within a pair."""
    _hashes(*chains.values(), worker)
    if len(set(chains.values())) != 4 or set(points) != {"single", "jitter"}:
        raise ValueError("wrong point-light comparison")
    sources, packets = set(), set()
    for mode, entries in points.items():
        temporal = mode == "jitter"
        labels = chart.digest(chart.ledger(temporal).encode())
        if entries.keys() != {str(seed) for seed in chart.NOISE}:
            raise ValueError("incomplete seed set")
        for seed, group in entries.items():
            if group.keys() != set(routes(mode)):
                raise ValueError("incomplete light comparison")
            expected, responses, seen = {}, {}, {}
            for name, row in group.items():
                npu = name.startswith("npu-")
                if (
                    row["exe"] != chains[name.split("-")[-1]]
                    or row["worker"] != (worker if npu else None)
                    or row["temporal"] is not temporal
                    or row["full"] is not (name == "full")
                    or row["seed"] != int(seed)
                    or row["cases"].keys() != SIZES.keys()
                ):
                    raise ValueError("wrong point-light replay")
                for size, case in row["cases"].items():
                    source, out, packet = case["source"], case["output"], case["worker"]
                    _hashes(source, out)
                    if npu:
                        _hashes(packet)
                        responses.setdefault(size, packet)
                    if regenerate and size not in expected:
                        frame, _ = chart.generate(SIZES[size], int(seed), temporal)
                        expected[size] = chart.digest(frame)
                    if (
                        case["labels"] != labels
                        or source != expected.setdefault(size, source)
                        or packet != (responses[size] if npu else None)
                    ):
                        raise ValueError("different input, phase or correction")
                    check_scores(case["scores"])
                    if seen.setdefault((size, out), case["scores"]) != case["scores"]:
                        raise ValueError("different scores for the same light output")
            if not temporal:
                for arm in ("gpu", "npu"):
                    if group[arm + "-r5"]["cases"] != group[arm + "-r6"]["cases"]:
                        raise ValueError("single-frame light response changed")
            sources.update(expected.values())
            packets.update(responses.values())
    count = len(points) * len(chart.NOISE) * len(SIZES)
    if len(sources) != count or len(packets) != count:
        raise ValueError("repeated light input")


def means(points, mode, name, seeds=tuple(chart.NOISE), motion=None):
    """Give each width, size, motion and seed the same weight.

    Switch metrics are defined only in the blink column.
    """
    cells, events = [], []
    for seed in seeds:
        for item in points[mode][str(seed)][name]["cases"].values():
            for row in item["scores"]:
                for k, values in zip(chart.MOTION, row, strict=True):
                    if motion is None or k == motion:
                        cells.append(values[:6])
                        if k == "blink":
                            events.append(values[6:])
    if not cells:
        raise ValueError("no point-light observations")
    return np.r_[np.mean(cells, axis=0), np.mean(events, axis=0) if events else []]


def report(points):
    for title, seeds in (
        ("all", tuple(chart.NOISE)),
        ("last three", (90497, 56493, 22961)),
    ):
        print(title, *chart.FIELDS)
        for mode in ("single", "jitter"):
            for arm in routes(mode):
                print(mode, arm, means(points, mode, arm, seeds).round(4))
        for motion in chart.MOTION:
            for name in ("full", "npu-r5", "npu-r6"):
                print(
                    motion, name, means(points, "jitter", name, seeds, motion).round(4)
                )
