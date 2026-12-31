"""Compare Wake with Surf from the first affected picture through recovery."""

import argparse
import hashlib
import tempfile
from functools import partial
from pathlib import Path

import recurrent_subpixel as sub
import recurrent_wake as wake
import surf_results as prior
import tide_results as tide
import wake_control as fresh

audit = prior.audit
control = prior.control
require = prior.require
read = prior.read
directions = prior.directions
RECORD = prior.RECORD.with_name("wake.json")
BOTH = ("wake_gpu", "wake_worker")
WORKERS = (prior.BOTH[1], BOTH[1])
EVENTS = prior.EVENTS
NEW = prior.NEW
BANKS = (*prior.BANKS, *fresh.BANKS)


# Diagnostic only. The native experiment always stages unmodified Wake.
BRAKE = "vec2(mix(.022,-.055,smoothstep(1.33,1.46,max(speedFit.x,speedFit.y))))"
BRAKE_VERTEX = "0add3615f69f421781f575855216c7b442272fdb11c31782bc6fcbf9569c0a0e"
BRAKE_EXE = "91710871cf41f28dee1d9521113d771474816122c84c22569575576af7b77f3c"
BRAKE_ARMS = ("brake_gpu", "brake_worker")


def brake_sources():
    files = wake.sources(wake.profile())
    key = wake.flint.base.QUAD
    files[key] = wake.flint.once(files[key], "vec2(.022)", BRAKE)
    require(
        hashlib.sha256(files[key].encode()).hexdigest()
        == "a7c1e1747eeef998eecaafb42c687b05a6fb643f2e8ea835135be695903feacb"
    )
    return files


def stage_brake(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        wake.stage(trial, tools)
        hashes = wake.flint.base.compile_files(
            "brake", trial / "compositor", tools, brake_sources()
        )
        require(hashes == {**wake.profile()["shaders"], "quad": BRAKE_VERTEX})
        trial.rename(output)


def programs():
    return {
        **prior.programs(),
        "wake": wake.profile()["executable"],
        "brake": BRAKE_EXE,
    }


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


# Hold the output, motion, footprint and patches fixed on either side of 1.5x.
SIZES = ((1248, 702), (1312, 738))
NEIGHBORS = (*tide.ORIGINAL[:2], *prior.BOTH, *BOTH)


def check_sizes(rows, data):
    refs = directions(data)[:2]
    seen = {r["inputs"]["input"] for r in refs}
    for row, (size, ref) in zip(
        rows, ((s, r) for s in SIZES for r in refs), strict=True
    ):
        require(
            set(row) == {"size", "source", "case", "truth", "step", "inputs", "results"}
        )
        require(row["size"] == list(size))
        for key in ("source", "case", "truth", "step"):
            require(row[key] == ref[key])
        audit.glide.check_votes(row, NEIGHBORS)
        require(row["inputs"]["labels"] == ref["inputs"]["labels"])
        require(row["inputs"]["input"] not in seen)
        seen.add(row["inputs"]["input"])
        scores = {}
        for a in row["results"].values():
            require(scores.setdefault(a["picture"], a["metrics"]) == a["metrics"])
        for gpu, worker in zip(NEIGHBORS[::2], NEIGHBORS[1::2], strict=True):
            require(row["results"][gpu]["phase"] == row["results"][worker]["phase"])
        audit.crest.wide_metrics(row, ref["results"][WORKERS[0]]["metrics"][5])


def verify(obj):
    wake.sources(wake.profile())
    base = read(prior.RECORD)
    refs = prior.verify(base)
    require(set(obj) == {"programs", "compiler", "sizes", "brake", *fresh.BANKS, *refs})
    require(obj["programs"] == programs())
    modules = wake.profile()["shaders"]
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
            tide.check_motion(row, ref, BOTH)
            for row, ref in zip(obj[g], refs[g], strict=True)
        ]
    data["diagonal"] = [
        check_diagonal(row, ref)
        for row, ref in zip(obj["diagonal"], refs["diagonal"], strict=True)
    ]
    check_sizes(obj["sizes"], data)
    data["sizes"] = obj["sizes"]
    brake_sources()
    data["brake"] = []
    for row, ref in zip(
        obj["brake"], data["sizes"] + directions(data)[:2], strict=True
    ):
        audit.glide.check_votes(row, BRAKE_ARMS)
        both = audit.arc_results.join(ref, row)
        scores = {}
        for a in both["results"].values():
            require(scores.setdefault(a["picture"], a["metrics"]) == a["metrics"])
        audit.crest.wide_metrics(both, ref["results"][BOTH[0]]["metrics"][5])
        for a, b in zip(BOTH, BRAKE_ARMS, strict=True):
            require(both["results"][a]["phase"] == both["results"][b]["phase"])
        data["brake"].append(both)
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
    for g in prior.prior.BANKS:
        prior.shared_starts(data[g], prior.prior.extra.PER_SET, WORKERS)
    for g in prior.fresh.BANKS:
        prior.shared_starts(data[g], prior.fresh.PER_SET, WORKERS)
    for g in fresh.BANKS:
        prior.shared_starts(data[g], fresh.PER_SET, WORKERS)
    return data


def replay_sizes(bank, worker, programs, rows):
    pan = sub.pan
    imgs = pan.load_validation(bank)
    for row in rows:
        sheet = pan.source(imgs, row["case"][0])
        require(hashlib.sha256(sheet).hexdigest() == row["source"])
        motion = sub.positions(row["step"])
        xy = motion[pan.STATIC :]
        target = sub.reference(sheet, xy)
        require(hashlib.sha256(target.tobytes()).hexdigest() == row["truth"])
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            size = row.get("size", [1280, 720])
            require(
                pan.paint(
                    sheet,
                    4,
                    3,
                    False,
                    True,
                    root,
                    worker,
                    trajectory=motion,
                    input_size=size,
                )
                == row["inputs"]
            )
            for name, exe in programs.items():
                for route in ("gpu", "worker"):
                    ref = row["results"][f"{name}_{route}"]
                    out = root / "output"
                    out.unlink(missing_ok=True)
                    require(
                        pan.run(exe, root, 3, True, route, input_size=size)
                        == ref["phase"]
                    )
                    require(pan.digest(out) == ref["picture"])
                    require(sub.score(out, target, xy) == ref["metrics"])


def replay(paths, data):
    bank, worker, balanced, surf, trial = paths
    pins = programs()
    for name, path in zip(
        ("worker", "balanced", "surf", "wake"), paths[1:], strict=True
    ):
        require(control.pan.digest(path) == pins[name])
    replay_sizes(
        bank, worker, {"balanced": balanced, "surf": surf, "wake": trial}, data["sizes"]
    )
    control.verify_motion(
        bank,
        worker,
        {"wake": trial},
        data["wide"] + data["opposite"] + data["diagonal"],
    )
    control.verify_cadence(bank, worker, trial, data, arm=WORKERS[1])
    imgs = fresh.skip.load(bank)
    arms = {WORKERS[1]: (trial, "worker")}
    for group, schedule in (
        ("rapid", tide.extra.schedule),
        (NEW, prior.prior.extra.schedule),
        *zip(prior.prior.BANKS, prior.prior.SCHEDULES, strict=True),
        *((g, partial(prior.fresh.schedule, g)) for g in prior.fresh.BANKS),
    ):
        for i, ref in enumerate(data[group]):
            require(
                fresh.skip.replay_schedule(imgs, worker, arms, *schedule(i))
                == {**ref, "results": {WORKERS[1]: ref["results"][WORKERS[1]]}}
            )
    arms[WORKERS[0]] = (surf, "worker")
    for group in fresh.BANKS:
        for i, ref in enumerate(data[group]):
            require(
                fresh.skip.replay_schedule(
                    imgs, worker, arms, *fresh.schedule(group, i)
                )
                == ref
            )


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
        for key in (*tide.ORIGINAL, *prior.BOTH, *BOTH, "coast_worker"):
            if key in row["results"]:
                print(
                    key,
                    audit.glide.pool([row], key, "wide").round(5),
                    round(audit.crest.contrast([row], key), 5),
                )
    for row in data["brake"]:
        print("Host control", row.get("size", [1280, 720]), row["step"])
        for key in BRAKE_ARMS:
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
        print(group, "exact vs Surf", sum(matches), "/", len(matches))
    for g in (*EVENTS, NEW):
        for key in WORKERS:
            print(g, key, *audit.recovery(data[g], key))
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
    mode = p.add_mutually_exclusive_group()
    mode.add_argument(
        "--stage-brake",
        type=Path,
        metavar="OUTPUT",
        help="stage the host-only gain control",
    )
    mode.add_argument(
        "--replay-brake", type=Path, nargs=3, metavar=("BANK", "WORKER", "BRAKE")
    )
    p.add_argument("--tools", type=Path)
    mode.add_argument(
        "--replay",
        nargs=5,
        type=Path,
        metavar=("BANK", "WORKER", "BALANCED", "SURF", "WAKE"),
    )
    args = p.parse_args()
    if bool(args.stage_brake) != bool(args.tools):
        p.error("--stage-brake and --tools must be used together")
    if args.stage_brake:
        stage_brake(args.stage_brake, args.tools)
        raise SystemExit
    data = verify(read(RECORD))
    report(data)
    if args.replay_brake:
        bank, worker, exe = args.replay_brake
        require(sub.pan.digest(worker) == programs()["worker"])
        require(sub.pan.digest(exe) == BRAKE_EXE)
        replay_sizes(bank, worker, {"brake": exe}, data["brake"])
    if args.replay:
        replay(args.replay, data)
