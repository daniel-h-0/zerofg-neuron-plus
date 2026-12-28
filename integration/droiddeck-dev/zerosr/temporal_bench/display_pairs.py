"""Compare post-history sharpening against the registered 20% displays.

Keep true motion on renders and estimated motion on resampled recordings
separate. Use paired percentage changes for the two errors and point or
dB differences for video scores. One vote per clip at a given size.
"""

import argparse
import hashlib
import json
import math
from pathlib import Path
from statistics import fmean

from recording_pairs import ROUTES, _hashes

FILES = (
    "continuous",
    "perception",
    "sources",
    "recordings",
    "game-video",
    "phase-recovery",
)
FIELDS = [
    "image",
    "motion",
    "vmaf",
    "vmaf_neg",
    "xpsnr_y",
    "xpsnr_u",
    "xpsnr_v",
    "output",
]
SIZES = ("640x360", "853x480", "1278x718")
LEVELS = ("0", "10", "30", "40")
GROUPS = ("core", "core-aa", "direct", "coverage", "soft", "native", *SIZES)


def references(folder):
    docs, hashes = {}, {}
    for name in FILES:
        content = (folder / f"{name}-26.json").read_bytes()
        docs[name] = json.loads(content)
        hashes[name] = hashlib.sha256(content).hexdigest()
    phase = docs["phase-recovery"]
    if (
        docs["perception"]["replay"] != hashes["continuous"]
        or docs["game-video"]["recordings"] != hashes["recordings"]
        or phase["unchanged"]["replay"] != hashes["continuous"]
        or phase["sources"]["ledger"] != hashes["sources"]
        or phase["recordings"]["ledger"] != hashes["recordings"]
    ):
        raise ValueError("unmatched display controls")
    bins = docs["sources"]["binaries"]
    return docs, {
        "files": hashes,
        "chain": phase["executable"],
        "reference": bins["reference"],
        "scorer": bins["scorer"],
    }


def controls(docs):
    core = {
        (c["scene"], c["size"]): c["tests"]
        for c in docs["perception"]["cases"]
        if c["group"] == "core"
    }
    for c in docs["continuous"]["cases"]:
        if c["group"] != "core":
            continue
        key = c["scene"], c["size"]
        for mode, name in (("rgss", "core"), ("mixed", "core-aa")):
            for r in ROUTES:
                scores = c["tests"][mode]["results"][r]
                video = core[key][mode][r]
                if scores[-1] != video[-1]:
                    raise ValueError("wrong reference picture")
                yield (name, *key, r), scores[:2] + video
    for c in docs["sources"]["cases"]:
        test = c["tests"]["rgss"]
        for r in ROUTES:
            scores = test["results"][r]
            yield (
                (c["group"], c["scene"], c["size"], r),
                scores[:2] + test["video"][r] + scores[-1:],
            )
    game = {(c["clip"], c["size"]): c["rgss"] for c in docs["game-video"]["cases"]}
    for c in docs["recordings"]["cases"]:
        if c["size"] not in SIZES:
            continue
        key = c["clip"], c["size"]
        for r in ROUTES:
            scores = c["rgss"]["scores"][r]
            video = game[key][r]
            if scores[-1] != video[0]:
                raise ValueError("wrong recording")
            yield (c["size"], *key, r), [scores[0], scores[2]] + video[1:] + scores[-1:]


def check(data, docs, meta):
    if data["fields"] != FIELDS or data["control"] != meta:
        raise ValueError("wrong sources or score fields")
    ref = dict(controls(docs))
    if len(ref) != 360 or len(data["cases"]) != len(ref):
        raise ValueError("incomplete reference or display sweep")
    for row in data["cases"]:
        key = tuple(row["key"])
        if key not in ref or set(row["tests"]) != set(LEVELS):
            raise ValueError("invalid or repeated case or incomplete levels")
        base = ref.pop(key)
        if base[-1] != row["control"]:
            raise ValueError("mispaired 20 percent output")
        for scores in [base, *row["tests"].values()]:
            if (
                len(scores) != len(FIELDS)
                or not all(map(math.isfinite, scores[:-1]))
                or min(scores[:2]) <= 0
            ):
                raise ValueError("invalid score")
            _hashes(scores[-1])
        yield key, base, row["tests"]


def load(path):
    return list(check(json.loads(path.read_bytes()), *references(path.parent)))


def compare(records, group, route, level):
    if group not in GROUPS or route not in ROUTES or level not in LEVELS:
        raise ValueError("unknown comparison")
    rows = []
    for (kind, _, _, action), base, tests in records:
        if action == route and kind == group:
            rows.append(
                [
                    100 * (a / b - 1) if i < 2 else a - b
                    for i, (a, b) in enumerate(
                        zip(tests[level][:-1], base[:-1], strict=True)
                    )
                ]
            )
    if len(rows) != (12 if group in SIZES else 24):
        raise ValueError("wrong number of pairs")
    return list(map(fmean, zip(*rows))), [sum(t[i] < 0 for t in rows) for i in range(2)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument("--groups", nargs="+", choices=GROUPS, default=GROUPS)
    parser.add_argument("--levels", nargs="+", choices=LEVELS, default=LEVELS)
    args = parser.parse_args()
    records = load(args.path)
    print("group route level image% motion% VMAF NEG Y U V lower-image lower-motion")
    for group in args.groups:
        for route in ROUTES:
            for level in args.levels:
                changes, lower = compare(records, group, route, level)
                print(group, route, level, *(f"{x:+.3f}" for x in changes), *lower)


if __name__ == "__main__":
    main()
