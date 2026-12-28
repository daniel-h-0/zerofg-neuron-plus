"""Compare registered replays of frame repeats, skips and delayed catch-up.

One vote per submitted picture once locked. Motion deltas exclude
transitions across skips. Image error still counts every scored picture.
The "before" control uses the same network and the previous phase shader.
"""

import argparse
import json
import math
import statistics
from pathlib import Path

import hitches
from recording_pairs import _hashes

FIELDS = ["wrong", "err", "flick2", "detail", "flick", "output"]
ROUTES = ("gpu", "npu_reference")
ARMS = ("full", "before_gpu", "before_npu_reference", *ROUTES)


def _scores(scores, arms, n):
    if set(scores) != set(arms):
        raise ValueError("incomplete hitch comparison")
    for wrong, image, motion, detail, flicker, output in scores.values():
        _hashes(output)
        if (
            not all(map(math.isfinite, [image, motion, detail, flicker]))
            or min(image, motion, flicker) <= 0
            or wrong != sorted(set(wrong))
            or any(type(x) is not int or not 7 <= x < n for x in wrong)
        ):
            raise ValueError("invalid score or wrong-vote list")


def _secondary(data, sources):
    """Keep the two unused schedules and the 720p render set separate."""
    reference = sources["cases"]
    if (
        len(reference) != 96
        or sources["first"] != hitches.FIRST
        or sources["output"] != "1280x720"
    ):
        raise ValueError("wrong secondary set")
    old = sources["binaries"]
    chains = data["binaries"]
    if old["chain"] != chains["before_gpu"] or old["lab13"] != chains["full"]:
        raise ValueError("wrong control binaries")
    _hashes(data["secondary_traces"])
    needed = {(i, event) for i in range(len(reference)) for event in hitches.SECONDARY}
    for run in data["validation"]:
        i, event = run["index"], run["event"]
        if type(i) is not int or (i, event) not in needed:
            raise ValueError("repeated or invalid secondary case")
        needed.remove((i, event))
        source = reference[i]
        if source["group"] != ("direct", "coverage", "soft", "native")[i % 4]:
            raise ValueError("wrong filter order")
        ref = source["tests"]["rgss"]
        n = len(hitches.secondary(event, i // 4, source["frames"]))
        _hashes(run["input"], run["labels"])
        if (
            run["locked"] != n - 7
            or run["share"] != (n - hitches.FIRST) * 1280 * 720
            or not 0 < run["tracked"] <= run["share"]
            or run["labels"] != ref["labels"]
            or run["input"] == ref["source"]
        ):
            raise ValueError("invalid secondary coverage, input or ledger")
        _scores(run["results"], ("gpu", "before_gpu", "full"), n)
    if needed:
        raise ValueError("missing secondary schedules")


def check(data, matrix, phase, recovery, sources):
    """Bind the fault tests to the same binaries and unperturbed inputs."""
    if data["fields"] != FIELDS:
        raise ValueError("unexpected hitch score fields")
    _secondary(data, sources)
    bins = data["binaries"]
    _hashes(data["trace_digest"], *bins.values())
    systems = phase["systems"]
    if (
        recovery["phase"] != data["phase"]
        or recovery["unchanged"]["replay"] != data["continuous"]
        or recovery["sources"]["ledger"] != data["sources"]
        or bins["knots"] != sources["binaries"]["reference"]
        or bins["full"] != systems["lab13"]["executable"]
        or bins["before_gpu"] != bins["before_npu_reference"]
        or bins["before_gpu"] != systems["revision"]["executable"]
        or bins["gpu"] != bins["npu_reference"]
        or bins["gpu"] != recovery["executable"]
    ):
        raise ValueError("unrecognized replay build")
    original = [x for x in matrix["cases"] if x["group"] == "challenge"]
    if (
        len(original) != 24
        or matrix["first"] != hitches.FIRST
        or matrix["output"] != "1920x1080"
    ):
        raise ValueError("unexpected size sweep")
    needed = {(i, event) for i in range(len(original)) for event in hitches.EVENTS}
    retake = data["retake"]
    _hashes(retake["reference"], retake["observed"])
    if retake["reference"] == retake["observed"]:
        raise ValueError("missing legacy retake")
    for run in data["cases"]:
        i, event = run["index"], run["event"]
        if type(i) is not int or (i, event) not in needed:
            raise ValueError("repeated or invalid schedule")
        needed.remove((i, event))
        source = original[i]
        ref = source["tests"]["rgss"]
        n = len(hitches.timeline(event, i))
        _hashes(run["input"], run["labels"], run["knots"])
        if (
            run["locked"] != n - 7
            or run["share"] != (n - hitches.FIRST) * hitches.PIXELS
            or not 0 < run["tracked"] <= run["share"]
            or source["frames"] != hitches.COUNT
            or (n == source["frames"] and run["labels"] != ref["labels"])
            or (event == "normal") != (run["input"] == ref["source"])
        ):
            raise ValueError("incorrect coverage or ledger")
        scores = run["results"]
        _scores(scores, ARMS, n)
        for route, row in scores.items():
            wrong, output = row[0], row[-1]
            if event == "normal":
                base = ref["results"][route.removeprefix("before_")]
                # The legacy Full 1.5x kernel can vary on replay. Keep
                # both hashes. All four metrics must still match exactly.
                legacy = (
                    route == "full"
                    and source["size"] == "1280x720"
                    and source["scene"] == "mix_rest"
                )
                expected = base[-1]
                if legacy:
                    if retake != {
                        "index": i,
                        "arm": route,
                        "reference": expected,
                        "observed": output,
                    }:
                        raise ValueError("unexpected legacy retake")
                    expected = retake["observed"]
                if wrong or row[1:5] != base[:4] or output != expected:
                    raise ValueError("ordinary replay changed")
        for prefix in ("", "before_"):
            if scores[prefix + "gpu"][0] != scores[prefix + "npu_reference"][0]:
                raise ValueError("phase disagrees across correction routes")
    if needed:
        raise ValueError("missing hitch cases")


def compare(cases, route, control):
    """Equal weight per scene and schedule, regardless of sequence length."""
    ref = "full" if control == "full" else "before_" + route
    if control not in ("full", "before") or route not in ROUTES or not cases:
        raise ValueError("unknown or empty comparison")
    wrong = [0, 0]
    terminal = [0, 0]
    changed, saved, lost = 0, 0, 0
    errors, motion = [], []
    for run in cases:
        a, b = (run["results"][k] for k in (ref, route))
        for j, v in enumerate((a, b)):
            wrong[j] += len(v[0])
            terminal[j] += int(run["locked"] + 6 in v[0])
        changed += a[-1] != b[-1]
        errors.append(100 * (b[1] / a[1] - 1))
        motion.append(100 * (b[2] / a[2] - 1))
        saved += b[1] < a[1]
        lost += b[1] > a[1]
    return {
        "runs": len(cases),
        "wrong": wrong,
        "terminal": terminal,
        "image": statistics.fmean(errors),
        "motion": statistics.fmean(motion),
        "best": min(errors),
        "worst": max(errors),
        "changed": changed,
        "wins": saved,
        "losses": lost,
    }


def load(path):
    data = json.loads(path.read_bytes())

    def read(label, name):
        file = path.with_name(name + "-26.json")
        if hitches.sha(file) != data[label]:
            raise ValueError(f"mismatched {name} records")
        return json.loads(file.read_bytes())

    matrix = read("continuous", "continuous")
    phase = read("phase", "phase")
    recovery = read("recovery", "phase-recovery")
    check(data, matrix, phase, recovery, read("sources", "sources"))
    return data


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("data", type=Path)
    p.add_argument("--against", choices=("before", "full"), default="before")
    args = p.parse_args()
    data = load(args.data)
    print(
        "event route cases wrong-before/after end-before/after image% motion% best% worst% wins/losses"
    )
    for event in (*hitches.EVENTS, "faults", *hitches.SECONDARY, "validation"):
        secondary = event in (*hitches.SECONDARY, "validation")
        runs = data["validation" if secondary else "cases"]
        cases = [
            r
            for r in runs
            if (
                r["event"] != "normal"
                if event in ("faults", "validation")
                else r["event"] == event
            )
        ]
        for route in ("gpu",) if secondary else ROUTES:
            d = compare(cases, route, args.against)
            print(
                event,
                route,
                d["runs"],
                *("/".join(map(str, d[k])) for k in ("wrong", "terminal")),
                *(f"{d[k]:+.2f}" for k in ("image", "motion", "best", "worst")),
                f"{d['wins']}/{d['losses']}",
            )


if __name__ == "__main__":
    main()
