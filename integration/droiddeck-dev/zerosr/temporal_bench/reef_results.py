"""Verify the full Brake repeat and compare Reef with Wake on matching inputs."""

import argparse
import hashlib
import json
import tempfile
from functools import partial
from pathlib import Path

import recurrent_reef as reef
import recurrent_reverse as reverse
import recurrent_spacing as spacing
import reef_control as fresh
import tide_results as tide
import wake_results as prior

audit = prior.audit
control = prior.control
require = prior.require
read = prior.read
directions = prior.directions
RECORD = prior.RECORD.with_name("reef.json")
BOTH = ("reef_gpu", "reef_worker")
BRAKE = prior.BRAKE_ARMS
WORKERS = (prior.BOTH[1], BOTH[1])
EVENTS = prior.EVENTS
NEW = prior.NEW
BANKS = (*prior.BANKS, *fresh.BANKS)
MOTION = ("wide", "orders", "ratios", "reverse", "spacing", "opposite", "diagonal")
REPEAT = (*MOTION, *EVENTS, NEW, *prior.BANKS)


# Diagnostic on the same pans. Keep the two native builds unchanged.
TAPER_EXE = "802bb445058b2c2fbdaf391194e65c6651cb8f3130bce8883fb73eb85765c310"
TAPER_VERTEX = "1748eb2c62aa9c07af4bb5954ca5214ad689983d4a247a8c274f463681bba783"


def taper_sources():
    files = reef.sources(reef.profile())
    quad = reef.flint.base.QUAD
    files[quad] = reef.flint.once(
        files[quad],
        "float strength = gate * reach *",
        "float strength = gate * smoothstep(1.20,1.24,max(speedFit.x,speedFit.y)) *",
    )
    require(
        hashlib.sha256(files[quad].encode()).hexdigest()
        == "844c56c11d697cd585c61a0800e82122d3fb0e6cc9f411bdd6d3a9c07ec256a1"
    )
    return files


def stage_taper(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "taper"
        reef.flint.beam.stage(trial, tools)
        hashes = reef.flint.base.compile_files(
            "taper", trial / "compositor", tools, taper_sources()
        )
        require(hashes == {**reef.profile()["shaders"], "quad": TAPER_VERTEX})
        trial.rename(output)


def taper_pans(data):
    return directions(data)[:2] + data["diagonal"] + data["sizes"]


def check_taper(rows, data):
    taper_sources()
    arms = ("taper_gpu", "taper_worker")
    for ref, row in zip(taper_pans(data), rows, strict=True):
        audit.glide.check_votes(row, arms)
        joined = audit.arc_results.join(ref, row)
        audit.crest.wide_metrics(joined, ref["results"][BOTH[1]]["metrics"][5])
        scores = {}
        for a in joined["results"].values():
            require(scores.setdefault(a["picture"], a["metrics"]) == a["metrics"])
        for left, right in zip(BOTH, arms, strict=True):
            require(row["results"][right]["phase"] == ref["results"][left]["phase"])
        ref["results"].update(row["results"])


def programs():
    return {
        **prior.programs(),
        "reef": reef.profile()["executable"],
        "taper": TAPER_EXE,
    }


def repeat(rows, method):
    """Fingerprint every replay field with a common name for the tested arm."""
    result = {}
    for g in REPEAT:
        normalized = []
        for r in rows[g]:
            values = {
                key.split("_", 1)[1]: v
                for key, v in r["results"].items()
                if key.startswith(method + "_")
            }
            require(
                set(values)
                == ({"gpu", "worker"} if g in MOTION and g != "orders" else {"worker"})
            )
            normalized.append({**r, "results": values})
        payload = json.dumps(
            normalized, sort_keys=True, separators=(",", ":"), allow_nan=False
        )
        result[g] = [len(normalized), hashlib.sha256(payload.encode()).hexdigest()]
    return result


def verify(obj):
    profile = reef.profile()
    reef.sources(profile)
    base = read(prior.RECORD)
    refs = prior.verify(base)
    require(
        set(obj)
        == {"programs", "compiler", "brake", "sizes", "taper", *fresh.BANKS, *REPEAT}
    )
    require(obj["programs"] == programs())
    require(obj["brake"] == repeat(base, "wake"))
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
    for g, controls in (("diagonal", refs["diagonal"]), ("sizes", refs["brake"][:4])):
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

    used = set()
    for g in (*EVENTS, NEW, *prior.BANKS):
        data[g] = []
        for r, ref in zip(obj[g], refs[g], strict=True):
            start = 32 - len(ref["results"][WORKERS[0]]["ms"])
            audit.crest.check_recovery(r, (WORKERS[1],), start)
            joined = audit.arc_results.join(ref, r)
            audit.prism_results.check_scores(joined["results"])
            data[g].append(joined)
            used.update(r["info"]["ids"])
    for group in ("resume", "exchange"):
        audit.shared_prefixes(data[group])
    # The compact repeat covers the entire original bank, not the four
    # additional neighbor cases. Those rows already have separate Brake results.
    for g in REPEAT:
        for r in data[g]:
            values = r["results"]
            for old, new in zip(prior.BOTH, BRAKE, strict=True):
                if old in values:
                    values[new] = values[old]
    for row, ref in zip(directions(data)[:2], refs["brake"][4:], strict=True):
        require(all(row["results"][a] == ref["results"][a] for a in BRAKE))
    seen = {r["inputs"]["input"] for rows in data.values() for r in rows}
    arms = (*WORKERS, BRAKE[1])
    for g in fresh.BANKS:
        require(len(obj[g]) == fresh.COUNT)
        for i, row in enumerate(obj[g]):
            require(set(row) == {"event", "info", "offset", "inputs", "results"})
            event, (info, times, start, _) = fresh.schedule(g, i)
            require((row["event"], row["info"], row["offset"]) == (event, info, times))
            audit.crest.check_recovery(row, arms, start)
            audit.prism_results.check_scores(row["results"])
            require(row["results"][BRAKE[1]] == row["results"][WORKERS[0]])
            if i % fresh.PER_SET == 0:
                ids = info["ids"]
                require(len(set(ids)) == 12 and used.isdisjoint(ids))
                used.update(ids)
            token = row["inputs"]["input"]
            require(token not in seen)
            seen.add(token)
        data[g] = obj[g]
    surf = prior.prior
    for groups, width in (
        (surf.prior.BANKS, surf.prior.extra.PER_SET),
        (surf.fresh.BANKS, surf.fresh.PER_SET),
        (prior.fresh.BANKS, prior.fresh.PER_SET),
        (fresh.BANKS, fresh.PER_SET),
    ):
        for g in groups:
            surf.shared_starts(data[g], width, arms)
    check_taper(obj["taper"], data)
    return data


def replay_small(imgs, worker, programs, group, rows):
    """Verify the delivered buffers, selected phases, display and saved history."""
    pan = control.pan
    require(group in ("ratios", "orders"))
    for row in rows:
        scene = row["info"]
        size = scene["size"]
        sheet = (
            imgs[scene["ids"], 0]
            .reshape(3, 4, 192, 192)
            .transpose(0, 2, 1, 3)
            .reshape(576, 768)
        )
        order = row.get("offset", list(range(32)))
        xy = fresh.skip.positions(order, scene["step"])
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            require(
                pan.paint(
                    sheet,
                    scene["index"],
                    3,
                    scene["foot"] > 0,
                    True,
                    d,
                    worker,
                    trajectory=xy,
                    pictures=order,
                    resolution=(384, 288),
                    input_size=size,
                    area=True,
                )
                == row["inputs"]
            )
            for method, exe in programs.items():
                for route in ("worker",) if group == "orders" else ("gpu", "worker"):
                    ref = row["results"][method + "_" + route]
                    for key in ("output", "history"):
                        (d / key).unlink(missing_ok=True)
                    require(
                        pan.run(
                            exe,
                            d,
                            3,
                            True,
                            route,
                            resolution=(384, 288),
                            input_size=size,
                            history=True,
                        )
                        == ref["phase"]
                    )
                    require(pan.digest(d / "output") == ref["picture"])
                    require(pan.digest(d / "history") == ref["history"])


def replay(paths, data):
    bank, worker, wake, brake, trial = paths
    pins = programs()
    for name, path in zip(("worker", "wake", "brake", "reef"), paths[1:], strict=True):
        require(control.pan.digest(path) == pins[name])
    programs_by_name = {"brake": brake, "reef": trial}
    prior.replay_sizes(bank, worker, programs_by_name, data["sizes"])
    control.verify_motion(
        bank,
        worker,
        programs_by_name,
        data["wide"] + data["opposite"] + data["diagonal"],
    )
    imgs = fresh.skip.load(bank)
    for group in ("ratios", "orders"):
        replay_small(imgs, worker, programs_by_name, group, data[group])
    for group, module in (("spacing", spacing), ("reverse", reverse)):
        for i, ref in enumerate(data[group]):
            row = module.replay(imgs, worker, programs_by_name, i)
            require(
                row
                == {**ref, "results": {a: ref["results"][a] for a in (*BRAKE, *BOTH)}}
            )
    for arm, exe in ((BRAKE[1], brake), (WORKERS[1], trial)):
        control.verify_cadence(bank, worker, exe, data, arm=arm)
    arms = {BRAKE[1]: (brake, "worker"), WORKERS[1]: (trial, "worker")}
    surf = prior.prior
    for group, schedule in (
        ("rapid", tide.extra.schedule),
        (NEW, surf.prior.extra.schedule),
        *zip(surf.prior.BANKS, surf.prior.SCHEDULES, strict=True),
        *(
            (g, partial(module.schedule, g))
            for module in (surf.fresh, prior.fresh, fresh)
            for g in module.BANKS
        ),
    ):
        selected = (
            {**arms, WORKERS[0]: (wake, "worker")} if group in fresh.BANKS else arms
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
        for key in (*tide.ORIGINAL, *prior.BOTH, *BRAKE, *BOTH, "coast_worker"):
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
        print(group, "exact vs Wake", sum(matches), "/", len(matches))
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
    p.add_argument(
        "--replay",
        nargs=5,
        type=Path,
        metavar=("BANK", "WORKER", "WAKE", "BRAKE", "REEF"),
    )
    p.add_argument("--stage-taper", type=Path)
    p.add_argument("--tools", type=Path)
    p.add_argument(
        "--replay-taper", nargs=3, type=Path, metavar=("BANK", "WORKER", "TAPER")
    )
    args = p.parse_args()
    if bool(args.stage_taper) != bool(args.tools):
        p.error("provide --stage-taper and --tools together")
    if args.stage_taper:
        if args.replay or args.replay_taper:
            p.error("stage before replay")
        stage_taper(args.stage_taper, args.tools)
        raise SystemExit
    data = verify(read(RECORD))
    report(data)
    if args.replay_taper:
        bank, worker, exe = args.replay_taper
        require(control.pan.digest(worker) == programs()["worker"])
        require(control.pan.digest(exe) == TAPER_EXE)
        control.verify_motion(bank, worker, {"taper": exe}, taper_pans(data)[:6])
        prior.replay_sizes(bank, worker, {"taper": exe}, data["sizes"])
    if args.replay:
        replay(args.replay, data)
