"""Check that the display repair does not feed back into the history.

Compare every voted history image, then measure what remains on the
screen when 180 lights and dark points disappear and return.
"""

import argparse
import json
import tempfile
from pathlib import Path

import numpy as np
import point_chart as points
import ramp_chart as ramps
import ramp_scores


def cases():
    for seed in points.NOISE:
        for w, h in points.SIZES:
            yield f"{seed}-{w}x{h}", seed, (w, h)


def sample(files, frames, labels, seed, arm, root):
    worker = files["worker"] if arm == "worker" else None
    base = None
    histories = {}
    stats = {}
    for name in ("prior", "control", "current"):
        dest = None if name == "prior" else root / name
        picture, packet = points.render(
            files[name], frames, labels, True, worker, history=dest
        )
        if dest is not None:
            histories[name] = ramps.digest(dest)
            dest.unlink()
        if name == "prior":
            base = (points.digest(picture), packet)
        if name == "control":
            if (points.digest(picture), packet) != base:
                raise ValueError("history readback changed the control")
            continue
        if packet != base[1]:
            raise ValueError("different spatial replies")
        scores = points.score(points.crops(picture), seed)
        off = [width[points.MOTION.index("blink")][6:] for width in scores]
        stats[name] = {"display": points.digest(picture), "peaks": off}
    if histories["control"] != histories["current"]:
        raise ValueError("saved history changed")
    return {**stats, "reply": base[1], "history": histories}


def collect(files):
    rows = {}
    with tempfile.TemporaryDirectory() as tmp:
        for key, seed, size in cases():
            frames, labels = points.generate(size, seed, True)
            items = {
                "source": points.digest(frames),
                "labels": points.digest(labels.encode()),
            }
            for arm in ("gpu", "worker"):
                items[arm] = sample(files, frames, labels, seed, arm, Path(tmp))
                print(key, arm, items[arm]["history"]["current"][:12], flush=True)
            rows[key] = items
    return {"files": {k: ramps.digest(p) for k, p in files.items()}, "runs": rows}


def audit(data, bank, *, regenerate=False):
    expected = {k: bank["files"][k] for k in ("prior", "current", "control", "worker")}
    if data["files"] != expected:
        raise ValueError("different shaders or worker")
    if set(data["runs"]) != {k for k, _, _ in cases()}:
        raise ValueError("incomplete light layouts")
    stored = set()
    deltas = {"gpu": [], "worker": []}
    for key, seed, size in cases():
        row = data["runs"][key]
        ramp_scores.hashes([row["source"], row["labels"]])
        if points.digest(points.ledger(True).encode()) != row["labels"]:
            raise ValueError("different projection offsets")
        if regenerate:
            source = points.generate(size, seed, True)[0]
            if points.digest(source) != row["source"]:
                raise ValueError("different input samples")
        for arm, values in deltas.items():
            pair = row[arm]
            if arm == "gpu" and pair["reply"] is not None:
                raise ValueError("unexpected packet")
            saved = pair.get("history", {})
            if (
                set(saved) != {"current", "control"}
                or saved["current"] != saved["control"]
            ):
                raise ValueError("missing or different history")
            history = saved["current"]
            pins = [history, row["source"]]
            if arm == "worker":
                pins.append(pair["reply"])
            ramp_scores.hashes(pins)
            if (arm, history) in stored:
                raise ValueError("duplicate history in different layouts")
            stored.add((arm, history))
            measurements = []
            for name in ("prior", "current"):
                trial = pair[name]
                ramp_scores.hashes(pins + [trial["display"]])
                m = np.asarray(trial["peaks"])
                if (
                    m.shape != (len(points.SIGMA), 4)
                    or m.dtype.kind not in "fiu"
                    or not np.isfinite(m).all()
                    or (m[:, :3] < 0).any()
                    or (np.abs(m) > 255).any()
                ):
                    raise ValueError("invalid peak scores")
                measurements.append(m)
            values.append(measurements[1] - measurements[0])
    return {k: np.stack(v) for k, v in deltas.items()}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("ledger", type=Path)
    p.add_argument("--ramps", type=Path)
    p.add_argument(
        "--render", nargs=4, type=Path, metavar=("R7", "R8", "CONTROL", "WORKER")
    )
    p.add_argument("--regenerate", action="store_true")
    a = p.parse_args()
    if a.render:
        files = dict(
            zip(("prior", "current", "control", "worker"), a.render, strict=True)
        )
        if a.ledger.exists():
            p.error("use a fresh output path")
        runs = collect(files)
        with a.ledger.open("x") as output:
            json.dump(runs, output, separators=(",", ":"), allow_nan=False)
            output.write("\n")
    if a.ramps is not None or not a.render:
        evidence = a.ramps or a.ledger.with_name("ramps-27.json")
        result = audit(
            json.loads(a.ledger.read_bytes()),
            json.loads(evidence.read_bytes()),
            regenerate=a.regenerate,
        )
        for arm, diff in result.items():
            print(
                arm,
                "mean peak delta",
                diff.mean((0, 1)),
                "max absolute",
                np.abs(diff).max(),
            )
