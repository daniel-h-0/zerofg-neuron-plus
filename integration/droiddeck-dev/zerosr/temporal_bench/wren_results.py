"""Verify Wren against Finch on identical motion, sampling, skips and speed changes."""

import argparse
import math
from pathlib import Path

import finch_direction as direction
import finch_results as prior
import recurrent_wren as wren
import surf_results
import wake_results
import wren_control as fresh
import wren_smooth as smooth

directions = prior.directions
audit = prior.audit
require = prior.require
read = prior.read
RECORD = prior.RECORD.with_name("wren.json")
BOTH = ("wren_gpu", "wren_worker")
WORKERS = (prior.BOTH[1], BOTH[1])
BANKS = (*prior.BANKS, *fresh.BANKS)
EVENTS = prior.EVENTS
NEW = prior.NEW


def programs():
    return {
        **prior.programs(),
        "direction": direction.PROGRAM,
        "smooth": smooth.PROGRAM,
        "wren": wren.profile()["executable"],
    }


def verify(obj):
    profile = wren.profile()
    wren.sources(profile)
    require(profile["shaders"]["quad"] == direction.QUAD)
    base = read(prior.RECORD)
    refs = prior.verify(base)
    require(set(obj) == {*base, "smooth", *fresh.BANKS})
    require(obj["programs"] == programs())
    data = prior.join_trial(obj, profile, base, refs, BOTH, prior.BOTH, prior.BANKS)
    prior.shared_starts(data, WORKERS)
    # These clocks were collected after both executables were frozen.
    tokens = {r["inputs"]["input"] for rows in data.values() for r in rows}
    for group in fresh.BANKS:
        rows = obj[group]
        require(len(rows) == fresh.COUNT)
        for i, row in enumerate(rows):
            event, (info, times, start, _) = fresh.schedule(group, i)
            require(set(row) == {"event", "info", "offset", "inputs", "results"})
            require((row["event"], row["info"], row["offset"]) == (event, info, times))
            audit.crest.check_recovery(row, WORKERS, start)
            audit.prism_results.check_scores(row["results"])
            token = row["inputs"]["input"]
            require(token not in tokens)
            tokens.add(token)
        surf_results.shared_starts(rows, fresh.PER_SET, WORKERS)
        data[group] = rows
    check_smooth(obj["smooth"], data)
    return data


def check_smooth(obj, data):
    """Smooth covers only the display controls. No inherited recovery scores."""
    smooth.sources()
    arms = ("smooth_gpu", "smooth_worker")
    groups = ("wide", "opposite", "diagonal", "sizes")
    require(set(obj) == {*groups, "compiler", "grain"})
    hashes = smooth.profile()["shaders"]
    require(set(obj["compiler"]) == {"any", "show_any"})
    for key, row in obj["compiler"].items():
        require(set(row) == {"vert", "frag", *audit.COUNTERS})
        require(row["vert"] == direction.QUAD and row["frag"] == hashes[key])
        for i, n in enumerate(audit.COUNTERS):
            require(type(row[n]) is int and row[n] >= int(i < 3))
    for group in groups:
        for i, (row, ref) in enumerate(zip(obj[group], data[group], strict=True)):
            audit.glide.check_votes(row, arms)
            merged = audit.arc_results.join(ref, row)
            audit.crest.wide_metrics(merged, ref["results"][BOTH[1]]["metrics"][5])
            seen = {}
            for a in merged["results"].values():
                require(seen.setdefault(a["picture"], a["metrics"]) == a["metrics"])
            for a, b in zip(arms, BOTH, strict=True):
                require(row["results"][a]["phase"] == ref["results"][b]["phase"])
            data[group][i] = merged
    for row, grain in zip(directions(data), obj["grain"], strict=True):
        require(set(grain) == {"truth", "count", "rms"})
        require(grain["truth"] == row["truth"])
        require(
            type(grain["count"]) is int and 0 < grain["count"] <= 12 * 192 * 58 * 70
        )
        require(set(grain["rms"]) == {*prior.BOTH, *BOTH, *arms})
        seen = {}
        for arm, val in grain["rms"].items():
            require(type(val) is float and math.isfinite(val) and val >= 0)
            require(seen.setdefault(row["results"][arm]["picture"], val) == val)


def replay_smooth(bank, worker, exe, data):
    for key, file in (("worker", worker), ("smooth", exe)):
        require(prior.control.pan.digest(file) == programs()[key])
    arm = {"smooth": exe}
    wake_results.replay_sizes(bank, worker, arm, data["sizes"])
    prior.control.verify_motion(
        bank, worker, arm, data["wide"] + data["opposite"] + data["diagonal"]
    )


def replay(paths, data):
    bank, worker, finch, trial = paths
    pins = programs()
    for name, path in zip(("worker", "finch", "wren"), paths[1:], strict=True):
        require(prior.control.pan.digest(path) == pins[name])
    prior.replay_trial(bank, worker, trial, data, {"wren": trial}, BOTH)

    imgs = fresh.skip.load(bank)
    arms = {WORKERS[0]: (finch, "worker"), WORKERS[1]: (trial, "worker")}
    for group in fresh.BANKS:
        for i, row in enumerate(data[group]):
            require(
                fresh.skip.replay_schedule(
                    imgs, worker, arms, *fresh.schedule(group, i)
                )
                == row
            )


def report(data):
    prior.report(data, BOTH, prior.BOTH, "Finch")
    for group in fresh.BANKS:
        rows = data[group]
        print(group, "joint", prior.paired_counts(rows, WORKERS))
        for arm in WORKERS:
            print(group, arm, "lost", *audit.recovery(rows[::2], arm))
            print(group, arm, "speed", *audit.recovery(rows[1::2], arm))
    for group, index in (("held", 30), ("advance", 59), ("channel", 55)):
        row = data[group][index]
        for arm in WORKERS:
            print(group, index, arm, row["results"][arm]["wrong"])


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        "--replay", nargs=4, type=Path, metavar=("BANK", "WORKER", "FINCH", "WREN")
    )
    p.add_argument("--check-training", type=Path, metavar="BANK")
    p.add_argument("--smooth", nargs=3, type=Path, metavar=("BANK", "WORKER", "SMOOTH"))
    args = p.parse_args()
    raw = read(RECORD)
    data = verify(raw)
    report(data)
    for row, grain in zip(directions(data), raw["smooth"]["grain"], strict=True):
        print("Smooth regions", row["case"], row["step"], grain["count"], grain["rms"])
    if args.smooth:
        replay_smooth(*args.smooth, data)
    if args.check_training:
        prior.check_training(data, prior.fresh.skip.load(args.check_training))
    if args.replay:
        replay(args.replay, data)
