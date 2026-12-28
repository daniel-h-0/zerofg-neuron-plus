"""Compare indexed short stays before and after the NPU source timing fix."""

import argparse
import json
import math
import re
from pathlib import Path
from statistics import fmean

from settling import SIZES
from paired import references

EVIDENCE = Path(__file__).resolve().parents[1] / "measurements/evidence/temporal"
SCENES = {"town_turn": 24, "forest_pan": 30, "mix_stopgo": 60, "scrub_walk": 120}
LEN = 64


def old_age(ms, hold, temporal):
    """First size lasts one draw. History can resume before the timer."""
    bits = ["0"]
    for i in range(LEN - 1):
        kept = i % hold
        was_ready = kept > 0 and (kept - 1) * ms >= 100
        early_history = temporal and i < hold and kept >= 2
        bits.append("1" if was_ready or early_history else "0")
    return "".join(bits)


def _hashes(*values):
    if not all(isinstance(v, str) and re.fullmatch("[0-9a-f]{64}", v) for v in values):
        raise ValueError("invalid replay digest")


def index(data, arms, old=False):
    if data["fields"] != ["err", "flick2", "detail"] or data["first"] != 1:
        raise ValueError("different scoring window")
    _hashes(*(data["binaries"][k] for k in ("chain", "render", "score")))
    sources = {}
    cases = {}
    inputs = {
        f"{w}x{h}-{j}" for sizes in SIZES.values() for w, h in sizes for j in (0, 1)
    }
    for row in data["rows"]:
        s = row["scene"]
        files = inputs | set(references(row["sources"]))
        if s in sources or SCENES.get(s) != row["fps"] or set(row["sources"]) != files:
            raise ValueError("unexpected trajectory or exposure")
        _hashes(*row["sources"].values())
        sources[s] = row["sources"]
        for case in row["cases"]:
            name, hold = case["sizes"], case["hold"]
            key = (s, name, hold)
            tests = case["tests"]
            if (
                name not in SIZES
                or hold not in range(1, 8)
                or key in cases
                or set(tests) != set(arms)
            ):
                raise ValueError("duplicate or unmatched short stay")
            for arm, r in tests.items():
                expected = (
                    old_age(round(1000 / row["fps"]), hold, arm == "temporal")
                    if old
                    else "0" * LEN
                )
                if r["delays"] != expected:
                    raise ValueError("unexpected source age")
                _hashes(r["output"])
                x, y, z = r["values"]
                if min(x, y) <= 0 or not all(map(math.isfinite, (x, y, z))):
                    raise ValueError("invalid reconstruction or motion score")
            cases[key] = tests
    if len(cases) != len(SCENES) * len(SIZES) * 7:
        raise ValueError("incomplete trajectory set")
    return sources, cases


def compare(before, after):
    """Require identical input bytes, reference, motion, classes and scoring tool."""
    targets = ("npu", "temporal")
    original, old = index(before, targets, old=True)
    current, new = index(after, (*targets, "gpu"))
    if original != current or any(
        before["binaries"][k] != after["binaries"][k] for k in ("render", "score")
    ):
        raise ValueError("incompatible input or scorer")
    result = {}
    for key, tests in old.items():
        for arm, ref in tests.items():
            updated = new[key][arm]
            count = ref["delays"].count("1")
            if not count and ref != updated:
                raise ValueError("unexpected change on an undelayed sequence")
            result[(*key, arm)] = (count, ref["values"], updated["values"])
    return result


def stats(rows):
    a, b, c = zip(*rows, strict=True)
    image = fmean((y[0] / x[0] - 1) * 100 for x, y in zip(b, c, strict=True))
    motion = fmean((y[1] / x[1] - 1) * 100 for x, y in zip(b, c, strict=True))
    return len(a), sum(a), image, motion


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--before", type=Path, default=EVIDENCE / "holds-before.json")
    p.add_argument("--after", type=Path, default=EVIDENCE / "holds-after.json")
    args = p.parse_args()
    paired = compare(
        json.loads(args.before.read_bytes()), json.loads(args.after.read_bytes())
    )
    print("mode input | pairs | delayed before | image% | motion%")
    for mode in ("npu", "temporal"):
        for group in ("all", "affected", *SCENES):
            values = [
                v
                for (s, _, _, a), v in paired.items()
                if a == mode and (group in ("all", s) or (group == "affected" and v[0]))
            ]
            n, count, img, motion = stats(values)
            print(mode, group, n, count, f"{img:+.2f}", f"{motion:+.2f}")


if __name__ == "__main__":
    main()
