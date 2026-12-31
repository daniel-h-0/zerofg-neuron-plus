"""Verify Surf on the Swell controls and three paired trajectory banks."""

import argparse
import tempfile
from pathlib import Path

import recurrent_surf as surf
import surf_control as fresh
import swell_results as prior

audit = prior.audit
control = prior.control
require = prior.require
read = prior.read
directions = prior.directions
RECORD = prior.RECORD.with_name("surf.json")
BOTH = ("surf_gpu", "surf_worker")
WORKERS = (prior.BOTH[1], BOTH[1])
EVENTS = prior.EVENTS
NEW = prior.NEW
BANKS = (*prior.BANKS, *fresh.BANKS)


def programs():
    return {**prior.programs(), "surf": surf.profile()["executable"]}


def check_diagonal(row, ref):
    audit.glide.check_votes(row, BOTH)
    values = audit.arc_results.join(ref, row)
    results = values["results"]
    require(results[BOTH[0]]["phase"] == results[BOTH[1]]["phase"])
    scores = {}
    for a in results.values():
        require(scores.setdefault(a["picture"], a["metrics"]) == a["metrics"])
    audit.crest.wide_metrics(values, ref["results"][WORKERS[0]]["metrics"][5])
    return values


def shared_starts(rows, width, arms=WORKERS):
    """Every schedule for this mosaic starts with the same frames."""
    require(len(rows) % width == 0)
    for i, row in enumerate(rows):
        first = rows[i - i % width]
        require(row["info"] == first["info"])
        require(row["inputs"]["labels"] == first["inputs"]["labels"])
        for arm in arms:
            a, b = first["results"][arm], row["results"][arm]
            require(len(a["ms"]) == len(b["ms"]))
            # The first phase decision is at arrival seven.
            prior_frames = 32 - len(b["ms"]) - 7
            require(a["phase"][:prior_frames] == b["phase"][:prior_frames])


# Keep the sampling changes in both controls. Remove one recovery rule.
OMIT = {"pace": surf.FAST, "triple": surf.PACE}


def isolation_rows(records, data, group):
    for rec, row in zip(records[group], data[group], strict=True):
        require(
            set(rec) == {"input", "results"} and rec["input"] == row["inputs"]["input"]
        )
        start = 32 - len(row["results"][BOTH[1]]["ms"])
        sample = {**row, "results": rec["results"]}
        audit.crest.check_recovery(sample, tuple(OMIT), start)
        audit.prism_results.check_scores({**row["results"], **rec["results"]})
        yield sample


def verify_controls(records, data):
    require(set(records) == {"phase", "executable", *fresh.BANKS})
    for tag, pin in (
        ("phase", surf.profile()["shaders"]["phase"]),
        ("executable", programs()["surf"]),
    ):
        hashes = records[tag]
        require(hashes.keys() == OMIT.keys())
        for v in hashes.values():
            audit.glide.small.digest(v)
        require(len({pin, *hashes.values()}) == len(OMIT) + 1)
    for group in fresh.BANKS:
        shared_starts(
            list(isolation_rows(records, data, group)), fresh.PER_SET, tuple(OMIT)
        )


def stage_control(records, label, output, tools):
    """Stage a replay control only. The Android build always uses both rules."""
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    src = surf.sources(surf.profile())
    phase = surf.flint.base.m.PHASE
    src[phase] = surf.flint.once(src[phase], OMIT[label], "")
    with tempfile.TemporaryDirectory(dir=output.parent) as folder:
        stage = Path(folder) / "source"
        surf.flint.beam.stage(stage, tools)
        actual = surf.flint.base.compile_files("surf", stage / "compositor", tools, src)
        require(
            actual == {**surf.profile()["shaders"], "phase": records["phase"][label]}
        )
        stage.rename(output)


def replay_controls(records, data, paths):
    bank, worker, *exes = paths
    require(control.pan.digest(worker) == programs()["worker"])
    arms = {}
    for label, path in zip(OMIT, exes, strict=True):
        require(control.pan.digest(path) == records["executable"][label])
        arms[label] = (path, "worker")
    imgs = fresh.skip.load(bank)
    for group in fresh.BANKS:
        for i, expected in enumerate(isolation_rows(records, data, group)):
            require(
                fresh.skip.replay_schedule(
                    imgs, worker, arms, *fresh.schedule(group, i)
                )
                == expected
            )


def verify(obj):
    surf.sources(surf.profile())
    base = read(prior.RECORD)
    refs = prior.verify(base)
    require(set(obj) == {"programs", "compiler", "isolation", *fresh.BANKS, *refs})
    require(obj["programs"] == programs())
    modules = surf.profile()["shaders"]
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
            prior.prior.check_motion(row, ref, BOTH)
            for row, ref in zip(obj[g], refs[g], strict=True)
        ]
    data["diagonal"] = [
        check_diagonal(row, ref)
        for row, ref in zip(obj["diagonal"], refs["diagonal"], strict=True)
    ]
    used = set()
    for group in (*EVENTS, NEW, *prior.BANKS):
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
    width = fresh.PER_SET
    for g in fresh.BANKS:
        require(len(obj[g]) == fresh.COUNT)
        for i, row in enumerate(obj[g]):
            require(set(row) == {"event", "info", "offset", "inputs", "results"})
            event, (info, times, start, _) = fresh.schedule(g, i)
            require((row["event"], row["info"], row["offset"]) == (event, info, times))
            audit.crest.check_recovery(row, WORKERS, start)
            audit.prism_results.check_scores(row["results"])
            if i % width == 0:
                ids = info["ids"]
                require(len(set(ids)) == 12 and used.isdisjoint(ids))
                used.update(ids)
            token = row["inputs"]["input"]
            require(token not in seen)
            seen.add(token)
        data[g] = obj[g]
    for g in prior.BANKS:
        shared_starts(data[g], prior.extra.PER_SET)
    for g in fresh.BANKS:
        shared_starts(data[g], fresh.PER_SET)
    verify_controls(obj["isolation"], data)
    return data


def replay(paths, data):
    bank, worker, swell, trial = paths
    pins = programs()
    for name, path in zip(("worker", "swell", "surf"), paths[1:], strict=True):
        require(control.pan.digest(path) == pins[name])
    control.verify_motion(
        bank,
        worker,
        {"surf": trial},
        data["wide"] + data["opposite"] + data["diagonal"],
    )
    control.verify_cadence(bank, worker, trial, data, arm=WORKERS[1])
    imgs = fresh.skip.load(bank)
    arms = {WORKERS[1]: (trial, "worker")}
    for group, schedule in (
        ("rapid", prior.prior.extra.schedule),
        (NEW, prior.extra.schedule),
        *zip(prior.BANKS, prior.SCHEDULES, strict=True),
    ):
        for i, ref in enumerate(data[group]):
            require(
                fresh.skip.replay_schedule(imgs, worker, arms, *schedule(i))
                == {**ref, "results": {WORKERS[1]: ref["results"][WORKERS[1]]}}
            )
    arms[WORKERS[0]] = (swell, "worker")
    for group in fresh.BANKS:
        for i, ref in enumerate(data[group]):
            require(
                fresh.skip.replay_schedule(
                    imgs, worker, arms, *fresh.schedule(group, i)
                )
                == ref
            )


def report(data):
    for row in directions(data) + data["diagonal"]:
        print(row["case"], row["step"])
        for key in (*prior.prior.ORIGINAL, *prior.BOTH, *BOTH, "coast_worker"):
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
        print(group, "exact vs Swell", sum(matches), "/", len(matches))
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
        nargs=4,
        type=Path,
        metavar=("BANK", "WORKER", "SWELL", "SURF"),
    )
    p.add_argument("--stage-control", choices=OMIT)
    p.add_argument("--output", type=Path)
    p.add_argument("--tools", type=Path)
    p.add_argument(
        "--replay-controls",
        type=Path,
        nargs=4,
        metavar=("BANK", "WORKER", "PACE", "TRIPLE"),
    )
    args = p.parse_args()
    flags = (args.stage_control, args.output, args.tools)
    if any(flags) and not all(flags):
        p.error("use --stage-control with --output and --tools")
    raw = read(RECORD)
    data = verify(raw)
    records = raw["isolation"]
    if args.stage_control:
        stage_control(records, args.stage_control, args.output, args.tools)
    if args.replay_controls:
        replay_controls(records, data, args.replay_controls)
    report(data)
    if args.replay:
        replay(args.replay, data)
    for g in fresh.BANKS:
        for offset in (0, 1):
            for arm in OMIT:
                print(
                    g,
                    "speed" if offset else "skip",
                    arm,
                    *audit.recovery(records[g][offset::2], arm),
                )
