"""Verify the frozen Merlin builds and recompute clock and detail comparisons."""

import argparse
import hashlib
import json
import math

import kestrel_sweep as sweep
import kestrel_vulkan as rtx
import merlin_pairs as pairs
import merlin_starts as starts
import recurrent_merlin as trial
from recurrent_checks import digest, require

ROOT = rtx.RECORD.parent
INDEX = ROOT / "merlin.json"
CANDIDATES = ("kestrel", "merlin")
ROUTES = ("gpu", "worker")
PANS = rtx.PAN
SPLIT = (4, 22, 51)
GRAIN = (4, 22, 13, 31)
PANELS = ("short", "pairs", "detail", "grain")


def read(panel):
    if panel not in PANELS:
        raise ValueError("unknown panel")
    raw = (ROOT / f"merlin_{panel}.json").read_bytes()
    require(hashlib.sha256(raw).hexdigest() == manifest()["hashes"][panel])
    return json.loads(raw)


def manifest():
    obj = json.loads(INDEX.read_bytes())
    require(
        obj.keys()
        == {"programs", "cached", "driver", "hashes", "shaders", "baseline", "compiler"}
    )
    require(set(obj["hashes"]) == set(PANELS))
    require(obj["programs"].keys() == {"worker", "kestrel", *trial.VARIANTS})
    require(obj["cached"].keys() == {"kestrel", *trial.VARIANTS})
    for values in ("programs", "cached", "hashes"):
        for value in obj[values].values():
            digest(value)
    for name in trial.VARIANTS:
        require(obj["programs"][name] == trial.profile(name)["executable"])
    require(obj["programs"]["kestrel"] == trial.kestrel.profile()["executable"])
    require(obj["programs"]["worker"] == rtx.audit.programs()["worker"])
    require(obj["shaders"] == trial.profile()["shaders"])
    digest(obj["baseline"])
    require(obj["cached"]["clock"] == obj["programs"]["clock"])
    require(set(obj["compiler"]) == {"phase", "any", "show_any", "tally"})
    for stage, record in obj["compiler"].items():
        require(record["frag"] == obj["shaders"][stage])
        stats = record["stats"]
        for key in (
            "Instruction Count",
            "Registers used",
            "Max Waves Per Core",
            "STP Count",
            "LDP Count",
        ):
            require(type(stats[key]) is int and stats[key] >= 0)
    return obj


def names(keys):
    return {key + "_" + route for key in keys for route in ROUTES}


def versions(index):
    return (*CANDIDATES, "display", "clock") if index in SPLIT else CANDIDATES


def check_routes(arms, keys):
    require(set(arms) == names(keys))
    for name in keys:
        phase = arms[name + "_gpu"]["phase"]
        require(
            isinstance(phase, str) and len(phase) == 25 and not set(phase) - set("0123")
        )
        require(phase == arms[name + "_worker"]["phase"])


def verify_pair(rows, index):
    require(set(rows) == set(pairs.EVENTS))
    _, _, _, _, start = pairs.parameters(index)
    for event, row in rows.items():
        require(
            row.keys()
            == {"index", "event", "offset", "truth", "signatures", "inputs", "results"}
        )
        clock = pairs.schedule(index, event)[3]
        require(
            type(row["index"]) is int
            and row["index"] == index
            and row["event"] == event
        )
        require(row["offset"] == clock and all(type(t) is int for t in row["offset"]))
        require(len(row["signatures"]) == 3)
        require(row["inputs"].keys() == {"labels", "input", "replies"})
        for v in (*row["signatures"], row["truth"], *row["inputs"].values()):
            digest(v)
        check_routes(row["results"], CANDIDATES)
        rtx.audit.audit.prism_results.check_scores(row["results"])
        for result in row["results"].values():
            require(result.keys() == {"ms", "phase", "picture", "wrong"})
            digest(result["picture"])
            require(result["wrong"] == starts.skip.wrong(result["phase"], clock))
            require(all(type(x) is int for x in result["wrong"]))
            require(
                len(result["ms"]) == 32 - start
                and all(
                    type(x) in (int, float) and 0 <= x <= 255**2 for x in result["ms"]
                )
            )
    a, b = (rows[k] for k in pairs.EVENTS)
    require(a["truth"] == b["truth"])
    require(a["inputs"]["labels"] == b["inputs"]["labels"])
    require(a["signatures"][0] == b["signatures"][0])
    require(a["signatures"][1] != b["signatures"][1])
    for name, r in a["results"].items():
        require(r["phase"][: start - 7] == b["results"][name]["phase"][: start - 7])


def verify_pan(row, index, reference):
    require(rtx.visible(row) == rtx.visible(reference))
    arms = row["results"]
    check_routes(arms, versions(index))
    for route in ROUTES:
        key = "kestrel_" + route
        require(arms[key] == reference["results"][key])
        if index in SPLIT:
            for left, right in (("display", "kestrel"), ("merlin", "clock")):
                require(
                    arms[left + "_" + route]["phase"]
                    == arms[right + "_" + route]["phase"]
                )
    truth = reference["results"]["kestrel_gpu"]["metrics"][5]
    scores = {}
    for r in arms.values():
        require(scores.setdefault(r["picture"], r["metrics"]) == r["metrics"])
        require(r.keys() == {"picture", "phase", "metrics"})
        digest(r["picture"])
        require(len(r["metrics"]) == 6 and r["metrics"][5] == truth)
        for j, n in enumerate((12, 11, 8, 12, 12, 12)):
            sweep.glide.vector(r["metrics"][j], n, signed=j == 4)


def summarize(rows, arm, kind, delay=0):
    correct = errors = late = end = 0
    first = []
    tail = []
    for pair in rows:
        v = pair[kind]["results"][arm]
        start = 32 - len(v["ms"]) + delay
        require(7 <= start < 32)
        first.append(v["ms"][delay])
        tail.extend(v["ms"][delay:])
        correct += int(start not in v["wrong"])
        errors += len(v["wrong"])
        late += sum(t >= start for t in v["wrong"])
        end += int(31 in v["wrong"])
    return {
        "arrival": correct,
        "wrong": errors,
        "from_event": late,
        "ended_wrong": end,
        "arrival_rms": math.sqrt(math.fsum(first) / len(first)),
        "remaining_rms": math.sqrt(math.fsum(tail) / len(tail)),
    }


def comparison(rows, keys, events):
    result = {}
    for kind in events:
        delay = 3 if kind == "second-triple" else 0
        result[kind] = {k: summarize(rows, k, kind, delay) for k in keys}
    return result


def verify_grain(stats, arms):
    """Hold the smooth-pixel and flat-tile masks fixed across all four outputs."""
    require(stats.keys() == {"count", "tiles", "rms", "grid"})
    require(type(stats["count"]) is int and 0 < stats["count"] <= 12 * 192 * 58 * 70)
    require(type(stats["tiles"]) is int and 0 < stats["tiles"] <= 12 * 192)
    keys = names(CANDIDATES)
    require(stats["rms"].keys() == stats["grid"].keys() == keys)
    seen = {}
    for key in keys:
        values = [stats["rms"][key], *stats["grid"][key]]
        require(
            len(values) == 3
            and all(type(x) in (int, float) and 0 <= x <= 510 for x in values)
        )
        require(seen.setdefault(arms[key]["picture"], values) == values)


def load():
    meta = manifest()
    baseline = rtx.RECORD.read_bytes()
    require(hashlib.sha256(baseline).hexdigest() == meta["baseline"])
    prior = json.loads(baseline)
    for name in ("kestrel", "worker"):
        require(prior["programs"][name] == meta["programs"][name])
    require(meta["driver"] == prior["driver"])
    for mode in trial.VARIANTS:
        trial.sources(trial.profile(mode), mode)
    short = read("short")
    large = read("pairs")
    pans = read("detail")
    grain = read("grain")
    require(set(grain) == set(map(str, GRAIN)))
    require(len(short) == starts.SCENES and len(large) == pairs.CASES)
    require(set(pans) == set(map(str, PANS)))
    for i, scene in enumerate(short):
        starts.verify(scene, CANDIDATES, i)
    for i, scene in enumerate(large):
        verify_pair(scene, i)
    merged = {}
    for i in PANS:
        ref = prior["pan"][rtx.PAN.index(i)]
        row = pans[str(i)]
        verify_pan(row, i, ref)
        merged[i] = {**row, "results": {**ref["results"], **row["results"]}}
    for i in GRAIN:
        verify_grain(grain[str(i)], merged[i]["results"])
        merged[i]["grain"] = grain[str(i)]
    return short, large, merged


def retained_by_lead(rows, full):
    """Compare true skips with matched speed changes in each clean-history bin."""
    bins = {}
    for i, pair in enumerate(rows):
        if full:
            *_, onset, event = pairs.parameters(i)
            lead = event - onset
        else:
            lead = starts.trajectory(i)[2]
        bins.setdefault(lead, []).append(pair)
    return {
        n: {
            name: starts.paired(
                items, name + ("_gpu" if full else ""), "triple", "triple-speed"
            )
            for name in CANDIDATES
        }
        for n, items in sorted(bins.items())
    }


def report(short, large, pans):
    result = {
        "short": comparison(short, CANDIDATES, starts.PROBES),
        "full": comparison(large, sorted(names(CANDIDATES)), pairs.EVENTS),
        "pairs": {},
        "grain": {str(i): pans[i]["grain"] for i in GRAIN},
        "detail": {},
        "lead": {
            "short": retained_by_lead(short, False),
            "full": retained_by_lead(large, True),
        },
    }
    for tag, rows, arm, a, b, dt in (
        ("first", short, "", "triple", "triple-speed", 0),
        ("full", large, "_gpu", "triple", "triple-speed", 0),
        ("full_next", large, "_gpu", "triple", "triple-speed", 1),
        ("first_next", short, "", "triple", "triple-speed", 1),
        ("onset", short, "", "moving-start", "moving-twin", 0),
        ("next", short, "", "moving-start", "moving-twin", 1),
        ("second", short, "", "second-triple", "triple", 3),
    ):
        result["pairs"][tag] = {
            k: starts.paired(rows, k + arm, a, b, dt) for k in CANDIDATES
        }
    for i, row in pans.items():
        result["detail"][str(i)] = {
            name: sweep.metrics(row, name).tolist() for name in row["results"]
        }
    # Aggregate frame errors and target energy before taking roots or a ratio.
    # The original set is the first six sheets, not the six most favorable pans.
    result["pooled"] = {}
    for begin, foot in ((0, "sharp"), (9, "average")):
        for count in (6, 9):
            group = [pans[i] for i in range(begin, begin + count)]
            require(
                [row["case"] for row in group]
                == [[i, begin == 9] for i in range(count)]
            )
            result["pooled"][f"{foot}-{count}"] = {
                name: rtx.audit.pooled(group, name).tolist()
                for name in (*rtx.audit.EIGHTHS, "merlin_gpu", "merlin_worker")
            }
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args()
    value = report(*load())
    if not args.quiet:
        print(json.dumps(value, indent=2, allow_nan=False))
