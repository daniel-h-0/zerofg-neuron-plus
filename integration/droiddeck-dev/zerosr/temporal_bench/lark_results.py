"""Check Smooth and Lark against Wren, including the matched loss controls."""

import argparse
import math
from pathlib import Path

import finch_results as compare
import lark_control as fresh
import lark_cost
import recurrent_lark as lark
import surf_results
import wren_grain
import wren_results as prior

directions = prior.directions
audit = prior.audit
require = prior.require
read = prior.read
RECORD = prior.RECORD.with_name("lark.json")
BOTH = ("lark_gpu", "lark_worker")
SMOOTH = ("smooth_gpu", "smooth_worker")
WORKERS = (SMOOTH[1], BOTH[1])
ALL = (prior.BOTH[1], *WORKERS)
BANKS = (*prior.BANKS, *fresh.BANKS)
EVENTS = prior.EVENTS
NEW = prior.NEW
REPEAT = (*EVENTS, NEW, *prior.BANKS)
PANELS = ("wide", "opposite", "diagonal", "sizes")
SUPPLEMENT = ("orders", "ratios", "spacing", "reverse", *REPEAT)


def programs():
    return {**prior.programs(), "lark": lark.profile()["executable"]}


def extend_smooth(extra, base, refs):
    """Keep the original Smooth motion observations, supplement only missing runs."""
    require(set(extra) == set(SUPPLEMENT))
    # The Wren verifier already joined Smooth's four panels. Recheck them
    # through the same comparison as Lark without inserting any arm twice.
    panel = base["smooth"]
    controls = dict(refs)
    for g in PANELS:
        controls[g] = [
            {**r, "results": {k: v for k, v in r["results"].items() if k not in SMOOTH}}
            for r in refs[g]
        ]
    combined = {
        **extra,
        **{g: panel[g] for g in PANELS},
        "compiler": {"phase": base["compiler"]["phase"], **panel["compiler"]},
    }
    data = compare.join_trial(
        combined,
        prior.smooth.profile(),
        base,
        controls,
        SMOOTH,
        prior.BOTH,
        prior.BANKS,
    )
    for g in PANELS:
        require(data[g] == refs[g])
    return data


def check_grain(rows, base, data):
    for row, old, new in zip(
        directions(data), base["smooth"]["grain"], rows, strict=True
    ):
        require(set(new) == {"truth", "count", "rms", "tiles", "grid"})
        require(new["truth"] == row["truth"] == old["truth"])
        require(type(new["count"]) is int and new["count"] == old["count"])
        require(type(new["tiles"]) is int and 0 < new["tiles"] <= 12 * 192)
        require(set(new["grid"]) == {*prior.BOTH, *SMOOTH, *BOTH})
        phases = {}
        for arm, pair in new["grid"].items():
            require(isinstance(pair, list) and len(pair) == 2)
            require(all(type(x) is float and math.isfinite(x) and x >= 0 for x in pair))
            require(phases.setdefault(row["results"][arm]["picture"], pair) == pair)
        require(set(new["rms"]) == {*old["rms"], *BOTH})
        seen = {}
        for arm, val in new["rms"].items():
            require(type(val) is float and math.isfinite(val) and val >= 0)
            require(arm in BOTH or old["rms"][arm] == val)
            require(seen.setdefault(row["results"][arm]["picture"], val) == val)


def check_fresh(obj, data):
    tokens = {r["inputs"]["input"] for rows in data.values() for r in rows}
    for group in fresh.BANKS:
        rows = obj[group]
        require(len(rows) == fresh.COUNT)
        for i, row in enumerate(rows):
            event, (info, times, start, _) = fresh.schedule(group, i)
            require(set(row) == {"event", "info", "offset", "inputs", "results"})
            require((row["event"], row["info"], row["offset"]) == (event, info, times))
            audit.crest.check_recovery(row, ALL, start)
            audit.prism_results.check_scores(row["results"])
            token = row["inputs"]["input"]
            require(token not in tokens)
            tokens.add(token)
        data[group] = rows
    # Both clocks and both skip lengths have the same track before the jump.
    four = [
        row
        for pair in zip(*(data[g] for g in fresh.BANKS), strict=True)
        for row in pair
    ]
    surf_results.shared_starts(four, 4, ALL)


def verify(obj):
    profile = lark.profile()
    lark.sources(profile)
    require(profile["shaders"]["quad"] == prior.direction.QUAD)
    require(
        set(obj)
        == {
            "programs",
            "compiler",
            "grain",
            "work",
            "smooth",
            *PANELS,
            *SUPPLEMENT,
            *fresh.BANKS,
        }
    )
    require(obj["programs"] == programs())
    base = read(prior.RECORD)
    refs = extend_smooth(obj["smooth"], base, prior.verify(base))
    data = compare.join_trial(obj, profile, base, refs, BOTH, SMOOTH, prior.BANKS)
    compare.shared_starts(data, ALL)
    for g in prior.fresh.BANKS:
        surf_results.shared_starts(data[g], prior.fresh.PER_SET, ALL)
    check_fresh(obj, data)
    for g in (*REPEAT, *fresh.BANKS):
        for row in data[g]:
            a, b = (row["results"][k] for k in ALL[:2])
            require(a["phase"] == b["phase"] and a["wrong"] == b["wrong"])
    tile_overlap(data)
    check_grain(obj["grain"], base, data)
    lark_cost.check(obj["work"], data)
    return data


def replay(paths, data, *, grain_only=False):
    bank, worker, wren, smooth, trial = paths
    names = {"wren": wren, "smooth": smooth, "lark": trial}
    pins = programs()
    for name, path in dict(worker=worker, **names).items():
        require(fresh.skip.pan.digest(path) == pins[name])
    if grain_only:
        wren_grain.replay_rows(
            bank, worker, names, directions(data), read(RECORD)["grain"]
        )
        return
    for name, arms in (("smooth", SMOOTH), ("lark", BOTH)):
        compare.replay_trial(bank, worker, names[name], data, {name: names[name]}, arms)
    imgs = fresh.skip.load(bank)
    for module in (prior.fresh, fresh):
        for group in module.BANKS:
            arms = {name + "_worker": (path, "worker") for name, path in names.items()}
            for i, row in enumerate(data[group]):
                actual = fresh.skip.replay_schedule(
                    imgs, worker, arms, *module.schedule(group, i)
                )
                require(
                    actual == {**row, "results": {a: row["results"][a] for a in arms}}
                )


def tile_overlap(data):
    """Track reuse at patch level separately from new schedules and mosaics."""

    def ids(groups):
        return {i for g in groups for row in data[g] for i in row["info"]["ids"]}

    tiles = ids(fresh.BANKS)
    counts = (
        len(tiles),
        len(tiles.intersection(fresh.skip.tile_order()[210:420].ravel())),
        len(tiles & ids(prior.fresh.BANKS)),
        len(tiles & ids(REPEAT)),
    )
    require(counts == (384, 0, 0, 384))
    return counts


def report(data):
    print(
        "patches, fit pool, Two or Three, any earlier disruption", *tile_overlap(data)
    )
    compare.report(data, BOTH, SMOOTH, "Smooth")
    for label, groups in (("repeat", REPEAT), ("fresh", fresh.BANKS)):
        rows = [r for g in groups for r in data[g]]
        for arm in ALL:
            print(label, len(rows), arm, *audit.recovery(rows, arm))
    for group in (*prior.fresh.BANKS, *fresh.BANKS):
        print(group, "joint", compare.paired_counts(data[group], WORKERS))
    for g in (*REPEAT, *fresh.BANKS):
        for i, r in enumerate(data[g]):
            a, b = (r["results"][k]["wrong"] for k in WORKERS)
            if a != b:
                print("changed", g, i, a, b)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("--replay", "--grain"):
        p.add_argument(
            name,
            nargs=5,
            type=Path,
            metavar=("BANK", "WORKER", "WREN", "SMOOTH", "LARK"),
        )
    p.add_argument("--check-training", type=Path, metavar="BANK")
    args = p.parse_args()
    raw = read(RECORD)
    data = verify(raw)
    report(data)
    for arm, (invocations, points, matches) in lark_cost.check(
        raw["work"], data
    ).items():
        print(
            arm,
            invocations,
            "invocations",
            points,
            "change samples",
            matches,
            "matches",
            points + 192 * matches,
            "pair samples",
        )
    for item in raw["grain"]:
        print(item["count"], item["rms"], item["tiles"], item["grid"])
    if args.check_training:
        compare.check_training(data, fresh.skip.load(args.check_training))
    if args.replay:
        replay(args.replay, data)
    if args.grain:
        replay(args.grain, data, grain_only=True)
