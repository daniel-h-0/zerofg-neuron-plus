"""Verify Swell against matched Tide observations and separate the new rapid replays."""

import argparse
from pathlib import Path

import recurrent_swell as swell
import swell_control as extra
import tide_results as prior

audit = prior.audit
control = prior.control
require = prior.require
read = prior.read
directions = prior.directions
RECORD = prior.RECORD.with_name("swell.json")
BOTH = ("swell_gpu", "swell_worker")
WORKERS = (prior.BOTH[1], BOTH[1])
EVENTS = (*prior.EVENTS, "rapid")
NEW = "unseen"
CROSS = "paired"
HOLDOUT = "held"
REPEAT = "confirm"
FINAL = "final"
CHALLENGE = "challenge"
# Ordered by collection. Only the last bank remained unobserved when
# the final motion and recovery rules were chosen.
BANKS = (CROSS, HOLDOUT, REPEAT, FINAL, CHALLENGE)
SCHEDULES = (extra.paired, extra.held, extra.confirm, extra.final, extra.challenge)


def programs():
    return {**prior.programs(), "swell": swell.profile()["executable"]}


def check_diagonal(row, ref):
    # Tide recorded these on the worker route. Pair the additional GPU
    # controls with their own worker votes, allowing different pictures.
    values = audit.arc_results.join(ref, row)
    audit.glide.check_votes(row, (*BOTH, "balanced_gpu", "tide_gpu"))
    scores = {}
    for route in ("balanced", "tide", "swell"):
        pair = [values["results"][route + "_" + arm] for arm in ("worker", "gpu")]
        require(pair[0]["phase"] == pair[1]["phase"])
        for a in pair:
            require(scores.setdefault(a["picture"], a["metrics"]) == a["metrics"])
    audit.crest.wide_metrics(values, ref["results"]["tide_worker"]["metrics"][5])
    return values


def verify(obj):
    swell.sources(swell.profile())
    base = read(prior.RECORD)
    refs = prior.verify(base)
    require(
        set(obj)
        == {
            "programs",
            "compiler",
            NEW,
            *BANKS,
            "double_only",
            "disputed",
            *refs,
        }
    )
    require(obj["programs"] == programs())
    modules = swell.profile()["shaders"]
    require(set(obj["compiler"]) == {"phase", "any", "show_any"})
    for key, rec in obj["compiler"].items():
        require(set(rec) == {"vert", "frag", *audit.COUNTERS})
        require(rec["frag"] == modules[key])
        prev = base["compiler"][key]
        if key == "phase":
            require(rec["vert"] == prev["vert"])
        else:
            require(rec["vert"] == modules["quad"] and rec["frag"] == prev["frag"])
        for i, name in enumerate(audit.COUNTERS):
            require(type(rec[name]) is int and rec[name] >= int(i < 3))
    data = {
        g: list(
            audit.focal_results.paired(
                obj[g], refs[g], g, arms=BOTH, control=prior.BOTH
            )
        )
        for g in ("wide", "orders", "ratios")
    }
    for g in ("reverse", "spacing", "opposite"):
        data[g] = [
            prior.check_motion(row, ref, BOTH)
            for row, ref in zip(obj[g], refs[g], strict=True)
        ]
    data["diagonal"] = [
        check_diagonal(row, ref)
        for row, ref in zip(obj["diagonal"], refs["diagonal"], strict=True)
    ]
    used = set()
    for group in EVENTS:
        data[group] = []
        for r, ref in zip(obj[group], refs[group], strict=True):
            start = 32 - len(ref["results"][WORKERS[0]]["ms"])
            audit.crest.check_recovery(r, (WORKERS[1],), start)
            both = audit.arc_results.join(ref, r)
            audit.prism_results.check_scores(both["results"])
            data[group].append(both)
            used.update(r["info"]["ids"])
    for group in ("resume", "exchange"):
        audit.shared_prefixes(data[group])

    seen = {r["inputs"]["input"] for rows in data.values() for r in rows}
    for g, count, schedule, width in (
        (NEW, extra.COUNT, extra.schedule, 1),
        *(
            (k, extra.PAIRED, f, extra.PER_SET)
            for k, f in zip(BANKS, SCHEDULES, strict=True)
        ),
    ):
        require(len(obj[g]) == count)
        for i, row in enumerate(obj[g]):
            event, (info, times, start, _) = schedule(i)
            require((row["event"], row["info"], row["offset"]) == (event, info, times))
            audit.crest.check_recovery(row, WORKERS, start)
            audit.prism_results.check_scores(row["results"])
            if i % width == 0:
                ids = info["ids"]
                require(len(set(ids)) == 12 and used.isdisjoint(ids))
                used.update(ids)
            else:
                # These trajectories first diverge at the event. Each
                # route must reconstruct the same prefix on all six.
                first = obj[g][i - i % width]
                require(first["inputs"]["labels"] == row["inputs"]["labels"])
                for arm in WORKERS:
                    a, b = first["results"][arm], row["results"][arm]
                    require(a["phase"][: start - 7] == b["phase"][: start - 7])
            token = row["inputs"]["input"]
            require(token not in seen)
            seen.add(token)
        data[g] = obj[g]
    verify_pilot(
        obj["disputed"], data, modules["phase"], ("rapid", NEW, CROSS, HOLDOUT, REPEAT)
    )
    verify_pilot(obj["double_only"], data, modules["phase"], (FINAL,))
    return data


def verify_pilot(pilot, data, phase, groups):
    """Compare rejected variants on the development sets they actually used."""
    require(set(pilot) == {"phase", "executable", *groups})
    for field in ("phase", "executable"):
        audit.glide.small.digest(pilot[field])
    require(pilot["phase"] != phase)
    require(pilot["executable"] != programs()["swell"])
    for g in groups:
        for row, sample in zip(data[g], pilot[g], strict=True):
            require(sample["input"] == row["inputs"]["input"])
            start = 32 - len(row["results"][WORKERS[0]]["ms"])
            result = {"pilot": sample["result"]}
            audit.crest.check_recovery({**row, "results": result}, ("pilot",), start)
            audit.prism_results.check_scores({**row["results"], **result})


def replay(paths, data):
    bank, worker, balanced, tide, trial = paths
    pins = programs()
    for name, path in zip(
        ("worker", "balanced", "tide", "swell"), paths[1:], strict=True
    ):
        require(control.pan.digest(path) == pins[name])
    control.verify_motion(
        bank, worker, {"swell": trial}, data["wide"] + data["opposite"]
    )
    control.verify_motion(
        bank,
        worker,
        {"swell": trial, "tide": tide, "balanced": balanced},
        data["diagonal"],
    )
    control.verify_cadence(bank, worker, trial, data, arm=WORKERS[1])
    imgs = extra.skip.load(bank)
    arms = {WORKERS[0]: (tide, "worker"), WORKERS[1]: (trial, "worker")}
    for group, schedule in (
        ("rapid", prior.extra.schedule),
        (NEW, extra.schedule),
        *zip(BANKS, SCHEDULES, strict=True),
    ):
        for i, ref in enumerate(data[group]):
            expected = {k: ref["results"][k] for k in WORKERS}
            require(
                extra.skip.replay_schedule(imgs, worker, arms, *schedule(i))
                == {**ref, "results": expected}
            )


def report(data):
    for row in directions(data) + data["diagonal"]:
        print(row["case"], row["step"])
        for key in (*prior.ORIGINAL, *prior.BOTH, *BOTH, "coast_worker"):
            if key in row["results"]:
                print(
                    key,
                    audit.glide.pool([row], key, "wide").round(5),
                    round(audit.crest.contrast([row], key), 5),
                )
    for foot in (False, True):
        for name, rows in audit.pans(data, foot):
            for key in (*prior.BOTH, *BOTH):
                print(
                    foot,
                    name,
                    key,
                    audit.glide.pool(rows, key, "wide").round(5),
                    round(audit.crest.contrast(rows, key), 5),
                )
    for group in ("spacing", "reverse", "ratios", "orders"):
        rows = data[group]
        matches = [
            r["results"][s] == r["results"][t]
            for r in rows
            for s, t in zip(BOTH, prior.BOTH, strict=True)
            if s in r["results"]
        ]
        print(group, "exact vs Tide", sum(matches), "/", len(matches))
    for g in (*EVENTS, NEW):
        for key in WORKERS:
            print(g, key, *audit.recovery(data[g], key))
    for g in BANKS:
        for offset in (0, 1):
            for key in WORKERS:
                print(
                    g,
                    "speed" if offset else "skip",
                    key,
                    *audit.recovery(data[g][offset::2], key),
                )


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        "--replay",
        nargs=5,
        type=Path,
        metavar=("BANK", "WORKER", "BALANCED", "TIDE", "SWELL"),
    )
    args = p.parse_args()
    data = verify(read(RECORD))
    report(data)
    if args.replay:
        replay(args.replay, data)
