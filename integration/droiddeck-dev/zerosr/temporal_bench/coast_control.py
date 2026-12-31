"""Separate the two-repeat decision from directional extrapolation on identical inputs."""

import argparse
import hashlib
import json
import tempfile
from pathlib import Path

import numpy as np

import coast_results as audit
import recurrent_skip as skip
import recurrent_subpixel as sub

require = audit.require
pan = sub.pan
RECORD = audit.RECORD.with_name("coast-direction.json")
SHEET = 4
EVENTS = (*audit.EVENTS, *audit.EXTRA, "resume", "exchange")


def directions(data, extra):
    """Return positive and negative pans on the same sheet for each footprint."""
    require(extra["baseline"] == json.loads(audit.prior.RECORD.read_bytes())["program"])
    require(extra["program"] == audit.coast.profile()["executable"])
    require(extra["recovery"] == audit.coast.profile(True)["executable"])
    rows = extra["opposite"]
    require(len(rows) == 2)
    inputs = {r["inputs"]["input"] for r in data["wide"]}
    result = []
    for covered, reverse in zip((False, True), rows, strict=True):
        (forward,) = (r for r in data["wide"] if r["case"] == [SHEET, covered])
        require(
            reverse["case"] == forward["case"]
            and reverse["step"] == [-v for v in forward["step"]]
        )
        require(
            reverse["source"] == forward["source"]
            and reverse["truth"] != forward["truth"]
        )
        audit.glide.small.digest(reverse["truth"])
        require(reverse["inputs"]["labels"] == forward["inputs"]["labels"])
        require(reverse["inputs"]["input"] not in inputs)
        inputs.add(reverse["inputs"]["input"])
        audit.glide.check_votes(reverse, (*audit.prior.BOTH, *audit.BOTH))
        if covered:
            require(reverse["truth"] == rows[0]["truth"])
        values = reverse["results"]
        audit.crest.wide_metrics(
            reverse, rows[0]["results"]["flint_worker"]["metrics"][5]
        )
        seen = {}
        for arm in values.values():
            require(seen.setdefault(arm["picture"], arm["metrics"]) == arm["metrics"])
        require(len({a["phase"] for a in values.values()}) == 1)
        for r in (forward, reverse):
            result.append(
                {
                    **r,
                    "info": {
                        "size": [1280, 720],
                        "step": r["step"],
                        "covered": covered,
                    },
                }
            )
    return result


def verify_motion(bank, worker, programs, rows):
    """Rebuild normal motion and compare the recovery-only program to Flint."""
    imgs = pan.load_validation(bank)
    for row in rows:
        i, covered = row["case"]
        sheet = pan.source(imgs, i)
        require(hashlib.sha256(sheet).hexdigest() == row["source"])
        motion = sub.positions(row["step"])
        xy = motion[pan.STATIC :]
        target = sub.reference(sheet, xy)
        require(hashlib.sha256(target.tobytes()).hexdigest() == row["truth"])
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            require(
                pan.paint(sheet, i, 3, covered, True, root, worker, trajectory=motion)
                == row["inputs"]
            )
            for name, exe in programs.items():
                for route in ("full",) if name == "full" else ("gpu", "worker"):
                    label = "flint" if name == "recovery" else name
                    ref = row["results"][
                        "full" if route == "full" else f"{label}_{route}"
                    ]
                    out = root / "output"
                    out.unlink(missing_ok=True)
                    require(pan.run(exe, root, 3, True, route) == ref["phase"])
                    require(pan.digest(out) == ref["picture"])
                    require(sub.score(out, target, xy) == ref["metrics"])
        print("Verified motion", i, covered, row["step"], flush=True)


def verify_cadence(bank, worker, exe, data, *, arm="coast_worker"):
    """Reconstruct each disruption and check every output against the specified worker."""
    imgs = skip.load(bank)
    for group in EVENTS:
        for row in data[group]:
            info = row["info"]
            times = row["offset"]
            ref = row["results"][arm]
            start = 32 - len(ref["ms"])
            trajectory = times
            if row["event"] == "acceleration":
                trajectory = np.asarray(times) + (np.arange(32) >= start)
            elif group == "stop":
                trajectory = np.minimum(times, 25)
            motion = (info, times, start, skip.positions(trajectory, info["step"]))
            result = skip.replay_schedule(
                imgs, worker, {arm: (exe, "worker")}, row["event"], motion
            )
            require(result == {**row, "results": {arm: ref}})
        print("Verified disruptions", group, len(data[group]), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--replay",
        nargs=5,
        type=Path,
        metavar=("BANK", "WORKER", "FLINT", "COAST", "RECOVERY"),
    )
    args = parser.parse_args()
    obj = json.loads(audit.RECORD.read_bytes())
    data = audit.verify(obj)
    extra = json.loads(RECORD.read_bytes())
    rows = directions(data, extra)
    for r in rows:
        for old, new in zip(audit.prior.BOTH, audit.BOTH, strict=True):

            def metrics(key, r=r):
                return np.r_[
                    audit.glide.pool([r], key, "wide"), audit.crest.contrast([r], key)
                ]

            print(
                new,
                r["info"],
                "percent vs Flint",
                (100 * (metrics(new) / metrics(old) - 1)).round(4),
            )
    if args.replay:
        bank, worker, flint, coast, recovery = args.replay
        for exe, key in (
            (flint, "baseline"),
            (coast, "program"),
            (recovery, "recovery"),
        ):
            require(pan.digest(exe) == extra[key])
        require(
            pan.digest(worker)
            == json.loads(audit.glide.RECORD.read_bytes())["programs"]["worker"]
        )
        verify_motion(bank, worker, {"flint": flint, "coast": coast}, rows[1::2])
        verify_motion(bank, worker, {"recovery": recovery}, data["wide"] + rows[1::2])
        verify_cadence(bank, worker, recovery, data)
