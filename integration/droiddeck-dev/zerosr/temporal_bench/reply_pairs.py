"""Compare simulated NPU reply schedules with GPU or full NPU coverage.

The unit of comparison is one camera trajectory, paired at the same
resolution, input filter and jitter setting. Changes in coverage count
the transition into each scored frame, including the first one.
"""

import argparse
import hashlib
import json
import math
from pathlib import Path
from statistics import fmean

import replies
from recording_pairs import _hashes

GROUPS = ("direct", "coverage", "soft", "native")
MODES = ("raw", "rgss")
ORDER = (
    "all",
    "once",
    "sixteen",
    "eight",
    "scattered",
    "four",
    "half",
    "irregular",
    "burst",
    "quarter",
    "none",
)


def schedules(index, n):
    return {k: replies.mask(k, index // len(GROUPS), n) for k in ORDER}


def digest(patterns):
    return hashlib.sha256(
        json.dumps(patterns, sort_keys=True, separators=(",", ":")).encode()
    ).hexdigest()


def check(data, sources):
    """Verify matched controls and bind the masks to a known camera order."""
    _hashes(data["sources"], data["chain"], data["scorer"])
    if (
        sources["output"] != "1280x720"
        or sources["first"] != replies.FIRST
        or data["fields"] != sources["fields"]
        or data["fields"] != [*replies.FIELDS, "output_sha256"]
        or data["scorer"] != sources["binaries"]["scorer"]
        or len(sources["cases"]) != 96
    ):
        raise ValueError("wrong source sweep or scorer")
    patterns = []
    for i, (record, source) in enumerate(
        zip(data["cases"], sources["cases"], strict=True)
    ):
        if (
            record["index"] != i
            or source["group"] != GROUPS[i % len(GROUPS)]
            or set(record["tests"]) != set(MODES)
        ):
            raise ValueError("missing mode or misordered case")
        n = source["frames"]
        patterns.append(schedules(i, n))
        for mode in MODES:
            test = record["tests"][mode]
            ref = source["tests"][mode]
            expected = n - 7 if mode == "rgss" else 0
            if test["locked"] != expected or ref["locked"] != expected:
                raise ValueError("unexpected lock count")
            rows = test["results"]
            if (
                set(rows) != set(replies.CASES)
                or rows["all"] != ref["results"]["npu_reference"]
            ):
                raise ValueError("missing schedule or wrong full-coverage result")
            for image, motion, detail, flicker, sha in rows.values():
                _hashes(sha)
                if (
                    not all(map(math.isfinite, [image, motion, detail, flicker]))
                    or min(image, motion, flicker) <= 0
                ):
                    raise ValueError("invalid score")
    if digest(patterns) != data["masks"]:
        raise ValueError("schedule mismatch")


def load(path):
    data = json.loads(path.read_bytes())
    origin = path.with_name("sources-26.json")
    if replies.sha(origin) != data["sources"]:
        raise ValueError("source digest mismatch")
    sources = json.loads(origin.read_bytes())
    check(data, sources)
    return data, sources


def compare(data, sources, group, mode, name, against="gpu"):
    if group not in GROUPS or mode not in MODES or against not in ("gpu", "all"):
        raise ValueError("unknown comparison")
    changes, levels = [], []
    hits = total = switches = 0
    for case, source in zip(data["cases"], sources["cases"], strict=True):
        if source["group"] != group:
            continue
        rows = case["tests"][mode]["results"]
        ref = (
            rows["all"] if against == "all" else source["tests"][mode]["results"]["gpu"]
        )
        scores = rows[name]
        changes.append([100 * (scores[k] / ref[k] - 1) for k in (0, 1)])
        levels.append([ref[1], scores[1]])
        mask = replies.mask(name, case["index"] // len(GROUPS), source["frames"])
        for j in range(replies.FIRST, len(mask)):
            hits += mask[j] == "1"
            switches += mask[j] != mask[j - 1]
            total += 1
    return {
        "hits": hits,
        "total": total,
        "switches": switches,
        "pairs": len(changes),
        "delta": list(map(fmean, zip(*changes))),
        "lower": [sum(x < 0 for x in col) for col in zip(*changes)],
        "rms": list(map(fmean, zip(*levels))),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument("--against", choices=("gpu", "all"), default="gpu")
    parser.add_argument("--groups", choices=GROUPS, nargs="+", default=GROUPS)
    parser.add_argument("--schedules", choices=ORDER, nargs="+", default=ORDER)
    args = parser.parse_args()
    data, sources = load(args.path)
    print(
        "group mode schedule hits/scored switches image% motion% lower(image,motion)/pairs ref_RMS test_RMS"
    )
    for g in args.groups:
        for m in MODES:
            for s in args.schedules:
                out = compare(data, sources, g, m, s, args.against)
                a, b = out["delta"]
                u, v = out["lower"]
                x, y = out["rms"]
                print(
                    g,
                    m,
                    s,
                    f"{out['hits']}/{out['total']}",
                    out["switches"],
                    f"{a:+.2f} {b:+.2f} {u},{v}/{out['pairs']} {x:.3f} {y:.3f}",
                )


if __name__ == "__main__":
    main()
