"""Check the matched Tide observations, then report detail and recovery separately."""

import argparse
import json
from pathlib import Path

import coast_control as control
import recurrent_tide as tide
import tide_control as extra

audit = control.audit
require = audit.require
RECORD = audit.RECORD.with_name("tide.json")
BOTH = ("tide_gpu", "tide_worker")
WORKERS = ("coast_worker", "tide_worker")
ORIGINAL = ("balanced_gpu", "balanced_worker", "full")
EVENTS = control.EVENTS


def read(path):
    return json.loads(path.read_bytes())


def programs():
    controls = read(audit.glide.RECORD)["programs"]
    return {
        "tide": tide.profile()["executable"],
        "recovery": audit.coast.profile(True)["executable"],
        **{k: controls[k] for k in ("full", "balanced", "worker")},
    }


def check_motion(row, ref, arms):
    audit.glide.check_votes(row, arms)
    both = audit.arc_results.join(ref, row)
    results = both["results"]
    require(len({row["results"][a]["phase"] for a in arms}) == 1)
    audit.crest.wide_metrics(both, ref["results"]["flint_worker"]["metrics"][5])
    scores = {}
    for result in results.values():
        require(
            scores.setdefault(result["picture"], result["metrics"]) == result["metrics"]
        )
    return both


def verify(obj):
    tide.sources(tide.profile())
    base = read(audit.RECORD)
    refs = audit.verify(base)
    signed = control.directions(refs, read(control.RECORD))
    require(
        set(obj) == {"programs", "compiler", "opposite", "rapid", "diagonal", *refs}
    )
    require(obj["programs"] == programs())
    # The same stage names and counters are used for both generations.
    audit.check_compiler(
        {"coast": obj["compiler"], "flint": base["compiler"]["flint"]},
        tide.profile(),
        base,
    )
    data = {
        g: list(
            audit.focal_results.paired(
                obj[g], refs[g], g, arms=BOTH, control=audit.prior.BOTH
            )
        )
        for g in ("wide", "orders", "ratios")
    }
    for group in ("reverse", "spacing"):
        data[group] = [
            check_motion(r, ref, BOTH)
            for r, ref in zip(obj[group], refs[group], strict=True)
        ]
    data["opposite"] = [
        check_motion(
            r, {k: v for k, v in ref.items() if k != "info"}, (*BOTH, *ORIGINAL)
        )
        for r, ref in zip(obj["opposite"], signed[1::2], strict=True)
    ]
    for group in EVENTS:
        data[group] = []
        for r, ref in zip(obj[group], refs[group], strict=True):
            start = 32 - len(ref["results"][WORKERS[0]]["ms"])
            audit.crest.check_recovery(r, (WORKERS[1],), start)
            both = audit.arc_results.join(ref, r)
            audit.prism_results.check_scores(both["results"])
            data[group].append(both)
    for group in ("resume", "exchange"):
        audit.shared_prefixes(data[group])

    seen = {r["inputs"]["input"] for rows in data.values() for r in rows}
    for group in ("rapid", "diagonal"):
        data[group] = obj[group]
        for r in data[group]:
            token = r["inputs"]["input"]
            require(token not in seen)
            seen.add(token)
    require(len(data["rapid"]) == extra.COUNT)
    for i, r in enumerate(data["rapid"]):
        name, (info, times, start, _) = extra.schedule(i)
        require((r["event"], r["info"], r["offset"]) == (name, info, times))
        audit.crest.check_recovery(r, WORKERS, start)
        audit.prism_results.check_scores(r["results"])
    require(len(data["diagonal"]) == len(extra.PANS) * 2)
    for i, r in enumerate(data["diagonal"]):
        index, step = extra.scene(i)
        require(r["case"] == [index, False] and r["step"] == step)
        require(
            r["source"]
            == next(v["source"] for v in refs["wide"] if v["case"] == r["case"])
        )
        audit.glide.small.digest(r["truth"])
        audit.glide.check_votes(r, ("balanced_worker", *WORKERS))
        values = r["results"]
        audit.crest.wide_metrics(r, values[WORKERS[0]]["metrics"][5])
        if i % 2:
            require(r["truth"] != data["diagonal"][i - 1]["truth"])
    return data


def directions(data):
    return [
        r
        for foot, rev in enumerate(data["opposite"])
        for r in (
            next(v for v in data["wide"] if v["case"] == [control.SHEET, bool(foot)]),
            rev,
        )
    ]


def replay(paths, data):
    bank, worker, full, balanced, recovery, trial = paths
    pins = programs()
    for name, path in zip(
        ("worker", "full", "balanced", "recovery", "tide"), paths[1:], strict=True
    ):
        require(control.pan.digest(path) == pins[name])
    control.verify_motion(
        bank, worker, {"tide": trial}, data["wide"] + data["opposite"]
    )
    control.verify_motion(
        bank, worker, {"balanced": balanced, "full": full}, data["opposite"]
    )
    imgs = control.pan.load_validation(bank)
    for i, ref in enumerate(data["diagonal"]):
        require(
            extra.replay(
                imgs,
                worker,
                {"balanced": balanced, "coast": recovery, "tide": trial},
                i,
            )
            == ref
        )
    control.verify_cadence(bank, worker, trial, data, arm="tide_worker")
    imgs = extra.skip.load(bank)
    arms = {WORKERS[0]: (recovery, "worker"), WORKERS[1]: (trial, "worker")}
    for i, ref in enumerate(data["rapid"]):
        require(
            extra.skip.replay_schedule(imgs, worker, arms, *extra.schedule(i)) == ref
        )


def report(data):
    for row in directions(data) + data["diagonal"]:
        print(row["case"], row["step"])
        for key in (*ORIGINAL, *audit.prior.BOTH, *BOTH, "coast_worker"):
            if key in row["results"]:
                print(
                    key,
                    audit.glide.pool([row], key, "wide").round(5),
                    round(audit.crest.contrast([row], key), 5),
                )
    for foot in (False, True):
        for name, rows in audit.pans(data, foot):
            for key in (*audit.prior.BOTH, *BOTH):
                print(
                    foot,
                    name,
                    key,
                    audit.glide.pool(rows, key, "wide").round(5),
                    round(audit.crest.contrast(rows, key), 5),
                )
    for group in ("spacing", "reverse", "ratios", "orders"):
        rows = data[group]
        print(
            group,
            "exact vs Flint",
            sum(
                row["results"][new] == row["results"][old]
                for row in rows
                for new, old in zip(BOTH, audit.prior.BOTH, strict=True)
                if new in row["results"]
            ),
        )
    for g in (*EVENTS, "rapid"):
        for key in WORKERS:
            print(g, key, *audit.recovery(data[g], key))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        "--replay",
        nargs=6,
        type=Path,
        metavar=("BANK", "WORKER", "FULL", "BALANCED", "RECOVERY", "TIDE"),
    )
    args = p.parse_args()
    data = verify(read(RECORD))
    report(data)
    if args.replay:
        replay(args.replay, data)
