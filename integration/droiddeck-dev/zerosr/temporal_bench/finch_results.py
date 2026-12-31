"""Compare Finch and Cove on matched motion, acceleration and loss."""

import argparse
from functools import partial
from pathlib import Path

import cove_results as prior
import finch_control as fresh
import finch_fit as training
import recurrent_finch as finch
import recurrent_reverse as reverse
import recurrent_spacing as spacing
import tide_results as tide

audit = prior.audit
control = prior.control
require = prior.require
read = prior.read
directions = prior.directions
RECORD = prior.RECORD.with_name("finch.json")
BOTH = ("finch_gpu", "finch_worker")
WORKERS = (prior.BOTH[1], BOTH[1])
EVENTS = prior.EVENTS
NEW = prior.NEW
BANKS = (*prior.BANKS, *fresh.BANKS)
MOTION = ("wide", "orders", "ratios", "reverse", "spacing", "opposite", "diagonal")
REPEAT = (*MOTION, *EVENTS, NEW, *prior.BANKS)


def programs():
    return {
        **prior.programs(),
        "finch": finch.profile()["executable"],
    }


def verify(obj):
    profile = finch.profile()
    finch.sources(profile)
    base = read(prior.RECORD)
    refs = prior.verify(base)
    require(set(obj) == {"programs", "compiler", "sizes", *fresh.BANKS, *REPEAT})
    require(obj["programs"] == programs())
    data = join_trial(obj, profile, base, refs, BOTH, prior.BOTH, prior.BANKS)
    # New trajectories reuse training-bank patches in a different arrangement.
    used = set()
    seen = {r["inputs"]["input"] for rows in data.values() for r in rows}
    arms = WORKERS
    for g in fresh.BANKS:
        require(len(obj[g]) == fresh.COUNT)
        for i, row in enumerate(obj[g]):
            require(set(row) == {"event", "info", "offset", "inputs", "results"})
            event, (info, times, start, _) = fresh.schedule(g, i)
            require((row["event"], row["info"], row["offset"]) == (event, info, times))
            audit.crest.check_recovery(row, arms, start)
            audit.prism_results.check_scores(row["results"])
            if i % fresh.PER_SET == 0:
                ids = info["ids"]
                require(len(set(ids)) == 12 and used.isdisjoint(ids))
                used.update(ids)
            token = row["inputs"]["input"]
            require(token not in seen)
            seen.add(token)
        data[g] = obj[g]
    shared_starts(data, arms)
    return data


def join_trial(obj, profile, base, refs, arms, baseline, banks):
    """Check a new trial against the same motion, cadence and compiler records."""
    workers = (baseline[1], arms[1])
    modules = profile["shaders"]
    require(set(obj["compiler"]) == {"phase", "any", "show_any"})
    for k, row in obj["compiler"].items():
        require(set(row) == {"vert", "frag", *audit.COUNTERS})
        require(row["frag"] == modules[k])
        old = base["compiler"][k]
        if k == "phase":
            require(row["vert"] == old["vert"])
        else:
            require(row["vert"] == modules["quad"])
        for i, n in enumerate(audit.COUNTERS):
            require(type(row[n]) is int and row[n] >= int(i < 3))

    data = {
        g: list(
            audit.focal_results.paired(obj[g], refs[g], g, arms=arms, control=baseline)
        )
        for g in MOTION[:3]
    }
    for g in MOTION[3:6]:
        data[g] = [
            tide.check_motion(r, ref, arms)
            for r, ref in zip(obj[g], refs[g], strict=True)
        ]
    for g, controls in (("diagonal", refs["diagonal"]), ("sizes", refs["sizes"])):
        data[g] = []
        for r, ref in zip(obj[g], controls, strict=True):
            audit.glide.check_votes(r, arms)
            joined = audit.arc_results.join(ref, r)
            require(r["results"][arms[0]]["phase"] == r["results"][arms[1]]["phase"])
            audit.crest.wide_metrics(joined, ref["results"][baseline[1]]["metrics"][5])
            seen = {}
            for a in joined["results"].values():
                require(seen.setdefault(a["picture"], a["metrics"]) == a["metrics"])
            data[g].append(joined)

    for g in (*EVENTS, NEW, *banks):
        data[g] = []
        for r, ref in zip(obj[g], refs[g], strict=True):
            start = 32 - len(ref["results"][workers[0]]["ms"])
            audit.crest.check_recovery(r, (workers[1],), start)
            joined = audit.arc_results.join(ref, r)
            audit.prism_results.check_scores(joined["results"])
            data[g].append(joined)
    for group in ("resume", "exchange"):
        audit.shared_prefixes(data[group])
    return data


def shared_starts(data, arms):
    surf = prior.prior.prior.prior
    for groups, width in (
        (surf.prior.BANKS, surf.prior.extra.PER_SET),
        (surf.fresh.BANKS, surf.fresh.PER_SET),
        (prior.prior.prior.fresh.BANKS, prior.prior.prior.fresh.PER_SET),
        (prior.prior.fresh.BANKS, prior.prior.fresh.PER_SET),
        (prior.fresh.BANKS, prior.fresh.PER_SET),
        (fresh.BANKS, fresh.PER_SET),
    ):
        for g in groups:
            surf.shared_starts(data[g], width, arms)


def training_overlap(data, selected):
    """Count distinct fitted tiles per clip or set, once per ID across both clocks."""
    cases = {
        f"{g} {i}": [data[g][i]]
        for g, i in (("held", 30), ("advance", 59), ("channel", 55))
    }
    cases.update({g: data[g] for g in fresh.BANKS})
    result = {}
    for name, rows in cases.items():
        ids = {i for r in rows for i in r["info"]["ids"]}
        result[name] = (len(ids.intersection(selected)), len(ids))
    return result


def check_training(data, imgs):
    from hashlib import sha256

    selected = training.tiles(imgs)
    require(
        sha256(selected.astype("<i4").tobytes()).hexdigest()
        == "71e729688005bf7400d2ed7a5280d492aa32a4d5fed2d62ba2dfa6da4bd06917"
    )
    overlap = training_overlap(data, set(selected.ravel()))
    require(
        overlap
        == {
            "held 30": (0, 12),
            "advance 59": (0, 12),
            "channel 55": (4, 12),
            "sound": (49, 384),
            "shoal": (0, 384),
        }
    )
    for name, (used, total) in overlap.items():
        print(name, "tiles shared with detail fit", used, "/", total)


def replay(paths, data):
    bank, worker, cove, trial = paths
    pins = programs()
    for name, path in zip(("worker", "cove", "finch"), paths[1:], strict=True):
        require(control.pan.digest(path) == pins[name])
    programs_by_name = {"finch": trial}
    replay_trial(bank, worker, trial, data, programs_by_name, BOTH, cove=cove)


def replay_trial(
    bank, worker, trial, data, programs_by_name, arms_to_check, *, cove=None
):
    prior.prior.prior.replay_sizes(bank, worker, programs_by_name, data["sizes"])
    control.verify_motion(
        bank,
        worker,
        programs_by_name,
        data["wide"] + data["opposite"] + data["diagonal"],
    )
    imgs = fresh.skip.load(bank)
    check_training(data, imgs)
    for group in ("ratios", "orders"):
        prior.prior.replay_small(imgs, worker, programs_by_name, group, data[group])
    for group, module in (("spacing", spacing), ("reverse", reverse)):
        for i, ref in enumerate(data[group]):
            row = module.replay(imgs, worker, programs_by_name, i)
            require(
                row == {**ref, "results": {a: ref["results"][a] for a in arms_to_check}}
            )
    control.verify_cadence(bank, worker, trial, data, arm=arms_to_check[1])
    arms = {arms_to_check[1]: (trial, "worker")}
    surf = prior.prior.prior.prior
    for group, schedule in (
        ("rapid", tide.extra.schedule),
        (NEW, surf.prior.extra.schedule),
        *zip(surf.prior.BANKS, surf.prior.SCHEDULES, strict=True),
        *(
            (g, partial(module.schedule, g))
            for module in (
                surf.fresh,
                prior.prior.prior.fresh,
                prior.prior.fresh,
                prior.fresh,
                fresh,
            )
            for g in module.BANKS
        ),
    ):
        selected = (
            {**arms, WORKERS[0]: (cove, "worker")}
            if cove is not None and group in fresh.BANKS
            else arms
        )
        for i, ref in enumerate(data[group]):
            row = fresh.skip.replay_schedule(imgs, worker, selected, *schedule(i))
            require(row == {**ref, "results": {a: ref["results"][a] for a in selected}})


def paired_counts(rows, workers=WORKERS):
    """Score both projections at distinct phases, including the first affected arrival."""
    counts = [0, 0]
    first = [0, 0]
    pairs = eligible = 0
    for skip, fast in zip(rows[::2], rows[1::2], strict=True):
        require(fast["event"] == skip["event"] + "-speed")
        start = 32 - len(skip["results"][workers[1]]["ms"])
        missed = [
            set(skip["results"][k]["wrong"]) | set(fast["results"][k]["wrong"])
            for k in workers
        ]
        if any(i < start for errors in missed for i in errors):
            continue
        pairs += 1
        require((skip["offset"][start] - fast["offset"][start]) % 4 != 0)
        for i in range(start, 32):
            if (skip["offset"][i] - fast["offset"][i]) % 4:
                eligible += 1
                for j, errors in enumerate(missed):
                    first[j] += i == start and i not in errors
                    counts[j] += i not in errors
    return pairs, first, eligible, counts


def report(data, arms=BOTH, baseline=prior.BOTH, label="Cove"):
    workers = (baseline[1], arms[1])
    for row in directions(data) + data["diagonal"] + data["sizes"]:
        print(row["case"], row["step"], row.get("size", [1280, 720]))
        for key in (*tide.ORIGINAL, *baseline, *arms, "coast_worker"):
            if key in row["results"]:
                print(
                    key,
                    audit.glide.pool([row], key, "wide").round(5),
                    round(audit.crest.contrast([row], key), 5),
                )
    for foot in (False, True):
        for name, rows in audit.pans(data, foot):
            for key in (*baseline, *arms):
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
            for s, t in zip(arms, baseline, strict=True)
            if s in r["results"]
        ]
        print(group, "exact vs " + label, sum(matches), "/", len(matches))
    for g in (*EVENTS, NEW):
        for key in workers:
            print(g, key, *audit.recovery(data[g], key))
    triples = [
        row
        for g in BANKS
        for row in data[g]
        if row["event"] in ("triple", "triple-speed")
    ]
    print("Triple skips", paired_counts(triples, workers))
    for key in workers:
        print("lost", key, *audit.recovery(triples[::2], key))
        print("speed", key, *audit.recovery(triples[1::2], key))
    for g in BANKS:
        print(g, "joint", paired_counts(data[g], workers))
        for offset in (0, 1):
            for key in workers:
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
        nargs=4,
        type=Path,
        metavar=("BANK", "WORKER", "COVE", "FINCH"),
    )
    p.add_argument(
        "--check-training",
        type=Path,
        metavar="BANK",
        help="verify fitted tile order and its overlap with the recovery cases",
    )
    args = p.parse_args()
    data = verify(read(RECORD))
    report(data)
    if args.check_training:
        check_training(data, fresh.skip.load(args.check_training))
    if args.replay:
        replay(args.replay, data)
