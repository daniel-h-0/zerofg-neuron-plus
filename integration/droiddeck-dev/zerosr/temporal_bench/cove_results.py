"""Compare Cove and Reef on matched motion, acceleration and loss."""

import argparse
import hashlib
import tempfile
from functools import partial
from pathlib import Path

import cove_control as fresh
import recurrent_cove as cove
import recurrent_reverse as reverse
import recurrent_spacing as spacing
import reef_results as prior
import tide_results as tide

audit = prior.audit
control = prior.control
require = prior.require
read = prior.read
directions = prior.directions
RECORD = prior.RECORD.with_name("cove.json")
BOTH = ("cove_gpu", "cove_worker")
WORKERS = (prior.BOTH[1], BOTH[1])
EVENTS = prior.EVENTS
NEW = prior.NEW
BANKS = (*prior.BANKS, *fresh.BANKS)
MOTION = ("wide", "orders", "ratios", "reverse", "spacing", "opposite", "diagonal")
REPEAT = (*MOTION, *EVENTS, NEW, *prior.BANKS)


# An isolated host diagnostic on fast diagonal motion. No native payload.
CUBIC_EXE = "343228e120b0aaecbe58c58d3d8a555925ff891d8225864882c7130964504a7c"
CUBIC_MODULES = {
    "any": "00b1ec6d4fd0071b9a80c7d4d224cea6f7dcb23149e59039aa061fe08ed19e3b",
    "show_any": "cd62f525dd4105790040c737564047506ade081ffb90b02948beb20852197da3",
}
CUBIC_ARMS = ("cubic_gpu", "cubic_worker")


def cubic_sources():
    files = cove.sources(cove.profile())
    source = "jsr_acc.frag"
    key = "cubic += .54 * stableFlow * (cubic - M);"
    files[source] = cove.flint.once(
        files[source],
        key,
        key + "\n            cubic += .22 * (sweep - fastLock) * (cubic-M);",
    )
    require(
        hashlib.sha256(files[source].encode()).hexdigest()
        == "0364a292bd71fd542c9160a9997dff6dc91f1b6eb451680a883edb51423e5f55"
    )
    return files


def stage_cubic(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "cubic"
        cove.flint.beam.stage(trial, tools)
        modules = cove.flint.base.compile_files(
            "cubic", trial / "compositor", tools, cubic_sources()
        )
        require(modules == {**cove.profile()["shaders"], **CUBIC_MODULES})
        trial.rename(output)


def cubic_pans(data):
    return directions(data) + data["diagonal"]


def check_cubic(rows, data):
    cubic_sources()
    for row, ref in zip(rows, cubic_pans(data), strict=True):
        audit.glide.check_votes(row, CUBIC_ARMS)
        joined = audit.arc_results.join(ref, row)
        audit.crest.wide_metrics(joined, ref["results"][BOTH[1]]["metrics"][5])
        seen = {}
        for a in joined["results"].values():
            require(seen.setdefault(a["picture"], a["metrics"]) == a["metrics"])
        for a, b in zip(BOTH, CUBIC_ARMS, strict=True):
            require(ref["results"][a]["phase"] == row["results"][b]["phase"])
        ref["results"].update(row["results"])


def programs():
    return {
        **prior.programs(),
        "cubic": CUBIC_EXE,
        "cove": cove.profile()["executable"],
    }


def verify(obj):
    profile = cove.profile()
    cove.sources(profile)
    base = read(prior.RECORD)
    refs = prior.verify(base)
    require(
        set(obj) == {"programs", "compiler", "sizes", "cubic", *fresh.BANKS, *REPEAT}
    )
    require(obj["programs"] == programs())
    modules = profile["shaders"]
    require(set(obj["compiler"]) == {"phase", "any", "show_any"})
    for k, row in obj["compiler"].items():
        require(set(row) == {"vert", "frag", *audit.COUNTERS})
        require(row["frag"] == modules[k])
        old = base["compiler"][k]
        if k == "phase":
            require(row["vert"] == old["vert"])
        else:
            require(row["vert"] == modules["quad"] and row["frag"] == old["frag"])
        for i, n in enumerate(audit.COUNTERS):
            require(type(row[n]) is int and row[n] >= int(i < 3))

    data = {
        g: list(
            audit.focal_results.paired(
                obj[g], refs[g], g, arms=BOTH, control=prior.BOTH
            )
        )
        for g in MOTION[:3]
    }
    for g in MOTION[3:6]:
        data[g] = [
            tide.check_motion(r, ref, BOTH)
            for r, ref in zip(obj[g], refs[g], strict=True)
        ]
    for g, controls in (("diagonal", refs["diagonal"]), ("sizes", refs["sizes"])):
        data[g] = []
        for r, ref in zip(obj[g], controls, strict=True):
            audit.glide.check_votes(r, BOTH)
            joined = audit.arc_results.join(ref, r)
            require(r["results"][BOTH[0]]["phase"] == r["results"][BOTH[1]]["phase"])
            audit.crest.wide_metrics(
                joined, ref["results"][prior.BOTH[1]]["metrics"][5]
            )
            seen = {}
            for a in joined["results"].values():
                require(seen.setdefault(a["picture"], a["metrics"]) == a["metrics"])
            data[g].append(joined)

    for g in (*EVENTS, NEW, *prior.BANKS):
        data[g] = []
        for r, ref in zip(obj[g], refs[g], strict=True):
            start = 32 - len(ref["results"][WORKERS[0]]["ms"])
            audit.crest.check_recovery(r, (WORKERS[1],), start)
            joined = audit.arc_results.join(ref, r)
            audit.prism_results.check_scores(joined["results"])
            data[g].append(joined)
    for group in ("resume", "exchange"):
        audit.shared_prefixes(data[group])
    # New trajectories reuse validation patches in a different arrangement.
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
    surf = prior.prior.prior
    for groups, width in (
        (surf.prior.BANKS, surf.prior.extra.PER_SET),
        (surf.fresh.BANKS, surf.fresh.PER_SET),
        (prior.prior.fresh.BANKS, prior.prior.fresh.PER_SET),
        (prior.fresh.BANKS, prior.fresh.PER_SET),
        (fresh.BANKS, fresh.PER_SET),
    ):
        for g in groups:
            surf.shared_starts(data[g], width, arms)
    check_cubic(obj["cubic"], data)
    return data


def replay(paths, data):
    bank, worker, reef, trial = paths
    pins = programs()
    for name, path in zip(("worker", "reef", "cove"), paths[1:], strict=True):
        require(control.pan.digest(path) == pins[name])
    programs_by_name = {"cove": trial}
    prior.prior.replay_sizes(bank, worker, programs_by_name, data["sizes"])
    control.verify_motion(
        bank,
        worker,
        programs_by_name,
        data["wide"] + data["opposite"] + data["diagonal"],
    )
    imgs = fresh.skip.load(bank)
    for group in ("ratios", "orders"):
        prior.replay_small(imgs, worker, programs_by_name, group, data[group])
    for group, module in (("spacing", spacing), ("reverse", reverse)):
        for i, ref in enumerate(data[group]):
            row = module.replay(imgs, worker, programs_by_name, i)
            require(row == {**ref, "results": {a: ref["results"][a] for a in BOTH}})
    control.verify_cadence(bank, worker, trial, data, arm=WORKERS[1])
    arms = {WORKERS[1]: (trial, "worker")}
    surf = prior.prior.prior
    for group, schedule in (
        ("rapid", tide.extra.schedule),
        (NEW, surf.prior.extra.schedule),
        *zip(surf.prior.BANKS, surf.prior.SCHEDULES, strict=True),
        *(
            (g, partial(module.schedule, g))
            for module in (surf.fresh, prior.prior.fresh, prior.fresh, fresh)
            for g in module.BANKS
        ),
    ):
        selected = (
            {**arms, WORKERS[0]: (reef, "worker")} if group in fresh.BANKS else arms
        )
        for i, ref in enumerate(data[group]):
            row = fresh.skip.replay_schedule(imgs, worker, selected, *schedule(i))
            require(row == {**ref, "results": {a: ref["results"][a] for a in selected}})


def paired_counts(rows):
    """Score both projections at distinct phases, including the first affected arrival."""
    counts = [0, 0]
    first = [0, 0]
    pairs = eligible = 0
    for skip, fast in zip(rows[::2], rows[1::2], strict=True):
        require(fast["event"] == skip["event"] + "-speed")
        start = 32 - len(skip["results"][BOTH[1]]["ms"])
        missed = [
            set(skip["results"][k]["wrong"]) | set(fast["results"][k]["wrong"])
            for k in WORKERS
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


def report(data):
    for row in directions(data) + data["diagonal"] + data["sizes"]:
        print(row["case"], row["step"], row.get("size", [1280, 720]))
        for key in (*tide.ORIGINAL, *prior.BOTH, *BOTH, *CUBIC_ARMS, "coast_worker"):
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
        print(group, "exact vs Reef", sum(matches), "/", len(matches))
    for g in (*EVENTS, NEW):
        for key in WORKERS:
            print(g, key, *audit.recovery(data[g], key))
    triples = [
        row
        for g in BANKS
        for row in data[g]
        if row["event"] in ("triple", "triple-speed")
    ]
    print("Triple skips", paired_counts(triples))
    for key in WORKERS:
        print("lost", key, *audit.recovery(triples[::2], key))
        print("speed", key, *audit.recovery(triples[1::2], key))
    for g in BANKS:
        print(g, "joint", paired_counts(data[g]))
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
        nargs=4,
        type=Path,
        metavar=("BANK", "WORKER", "REEF", "COVE"),
    )
    p.add_argument("--stage-cubic", type=Path)
    p.add_argument("--tools", type=Path)
    p.add_argument(
        "--replay-cubic", nargs=3, type=Path, metavar=("BANK", "WORKER", "CUBIC")
    )
    args = p.parse_args()
    if bool(args.stage_cubic) != bool(args.tools):
        p.error("supply --stage-cubic and --tools together")
    if args.stage_cubic:
        if args.replay or args.replay_cubic:
            p.error("stage before replay")
        stage_cubic(args.stage_cubic, args.tools)
        raise SystemExit
    data = verify(read(RECORD))
    report(data)
    if args.replay_cubic:
        bank, worker, exe = args.replay_cubic
        require(control.pan.digest(worker) == programs()["worker"])
        require(control.pan.digest(exe) == CUBIC_EXE)
        control.verify_motion(bank, worker, {"cubic": exe}, cubic_pans(data))
    if args.replay:
        replay(args.replay, data)
