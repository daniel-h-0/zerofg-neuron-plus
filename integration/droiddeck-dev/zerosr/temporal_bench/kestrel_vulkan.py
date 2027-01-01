"""Audit a second Vulkan implementation on the same Kestrel inputs.

The primary record remains the reference for geometry, labels, timing
of the exposure loss, sample order and evaluation. A host running the
integer worker still uses the local Vulkan driver for display. No device
pacing measurements are included here.
"""

import argparse
import subprocess
import tempfile
from pathlib import Path

import kestrel_replay as replay
import kestrel_results as audit
import numpy as np

require = audit.require
RECORD = audit.RECORD.with_name("kestrel_vulkan.json")
TOOLS = ("worker", "full", "balanced", "lark", *audit.trial.VARIANTS)
PAN = (*range(18), 22, 31, *range(40, 44), *range(50, 54))
DETAIL = (4, 22, 13, 31, *range(40, 44), *range(50, 54))
EVENTS = ("triple", "triple-speed")


def pans(data):
    return [r for key in ("wide", "opposite", "diagonal", "sizes") for r in data[key]]


def visible(row):
    return {k: v for k, v in row.items() if k != "results"}


def cases(index):
    return (*audit.EIGHTHS, *(audit.ABLATIONS if index in DETAIL else ()))


def check_pan(row, reference, index):
    require(visible(row) == visible(reference))
    audit.audit.glide.check_votes(row, cases(index))
    audit.audit.crest.wide_metrics(row, reference["results"]["lark_gpu"]["metrics"][5])
    seen = {}
    for name, arm in row["results"].items():
        require(set(arm) == {"phase", "picture", "metrics"})
        require(seen.setdefault(arm["picture"], arm["metrics"]) == arm["metrics"])
        if name.endswith("_worker"):
            require(arm["phase"] == row["results"][name[:-7] + "_gpu"]["phase"])
        if name in audit.ABLATIONS:
            require(arm["phase"] == row["results"]["kestrel_gpu"]["phase"])


def check_pairs(rows, original, index, cold):
    require(set(rows) == set(EVENTS))
    plan = audit.arrivals.startup if cold else audit.arrivals.schedule
    signatures = {}
    for e in EVENTS:
        row = rows[e]
        require(visible(row) == visible(original[e]))
        start = plan(index, e)[2]
        audit.audit.crest.check_recovery(row, audit.MOTION, start)
        for v in row["results"].values():
            require(set(v) == {"picture", "ms", "phase", "wrong"})
        audit.audit.prism_results.check_scores(row["results"])
        for model in ("lark", "kestrel"):
            arms = row["results"]
            require(arms[model + "_gpu"]["phase"] == arms[model + "_worker"]["phase"])
        for j in range(len(row["signatures"])):
            key = tuple(row["signatures"][: j + 1])
            history = tuple(
                row["results"][a]["phase"][: start + j - 7] for a in audit.MOTION
            )
            require(signatures.setdefault(key, history) == history)


def verify(record, raw, data):
    require(set(record) == {"driver", "programs", "pan", "arrivals", "early"})
    require(record["programs"] == {k: raw["programs"][k] for k in TOOLS})
    driver = record["driver"]
    require(set(driver) == {"id", "driver", "version", "device"})
    # The second record was collected with the proprietary NVIDIA
    # Vulkan implementation. A software run cannot serve as this arm.
    require(type(driver["id"]) is int and driver["id"] == 4)
    require(driver["driver"] == "NVIDIA")
    for key in ("driver", "version", "device"):
        s = driver[key]
        require(type(s) is str and s.isprintable() and 0 < len(s) <= 128)
    for i, row, reference in zip(PAN, record["pan"], pans(data), strict=True):
        check_pan(row, reference, i)
    for group in ("arrivals", "early"):
        for i, pair in enumerate(zip(record[group], raw[group], strict=True)):
            check_pairs(*pair, i, group == "early")
    return record


def report(record):
    print("Driver", record["driver"])
    for i in (4, 22, 51):
        row = record["pan"][PAN.index(i)]
        for arm in audit.BOTH:
            measured = audit.sweep.metrics(row, arm)
            for ref in ("lark", "balanced"):
                baseline = audit.sweep.metrics(row, arm.replace("kestrel", ref))
                print(i, arm, "vs", ref, np.round(100 * (measured / baseline - 1), 3))
    for kind in ("arrivals", "early"):
        for a in audit.MOTION[:1] + audit.BOTH[:1]:
            for event in EVENTS:
                series = [r[event] for r in record[kind]]
                print(kind, event, a, *audit.arrival_score(series, a))


def draw(row, worker, paths, bank):
    pan, sub = replay.pan, replay.sub
    sheet, area = row["case"]
    src, trajectory, xy, truth = replay.reference(bank, row)
    size = row.get("size", [1280, 720])
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        inputs = pan.paint(
            src,
            sheet,
            3,
            area,
            True,
            root,
            worker,
            trajectory=trajectory,
            input_size=size,
            area=area,
        )
        require(inputs == row["inputs"])
        for name, (exe, route) in replay.arms(paths).items():
            if name not in row["results"]:
                continue
            output = root / "output"
            output.unlink(missing_ok=True)
            phase = pan.run(exe, root, 3, True, route, input_size=size)
            expected = row["results"][name]
            require(
                expected
                == {
                    "phase": phase,
                    "picture": pan.digest(output),
                    "metrics": sub.score(output, truth, xy),
                }
            )


def driver_check(recorded, lines):
    if len(lines) != 4:
        raise ValueError("incomplete Vulkan driver identification")
    number, name, version, device = lines
    observed = {"id": int(number), "driver": name, "version": version, "device": device}
    if observed != recorded:
        raise ValueError(f"Vulkan replay expected {recorded!r}, got {observed!r}")


def verify_runtime(recorded):
    """Reading scores needs no GPU or compiler. Replaying them checks both."""
    with tempfile.TemporaryDirectory() as folder:
        exe = Path(folder) / "driver"
        probe = Path(__file__).with_name("kestrel_driver.c")
        subprocess.run(["cc", "-std=c11", probe, "-o", exe, "-lvulkan"], check=True)
        driver_check(recorded, subprocess.check_output([exe], text=True).splitlines())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repeat", choices=("pan", "arrivals", "early"))
    parser.add_argument("--only", type=int, help="zero-based row of the selected panel")
    parser.add_argument("--bank", type=Path)
    parser.add_argument(
        "--allow-rebuilt",
        action="store_true",
        help="print changed hashes but still require identical pictures, scores and phases",
    )
    for key in TOOLS:
        parser.add_argument("--" + key, type=Path, dest=key)
    args = parser.parse_args()
    raw = audit.read(audit.RECORD)
    record = verify(audit.read(RECORD), raw, audit.verify(raw))
    report(record)
    if not args.repeat:
        if (
            args.only is not None
            or args.bank
            or args.allow_rebuilt
            or any(vars(args)[k] for k in TOOLS)
        ):
            parser.error("choose --repeat first")
        return
    names = TOOLS if args.repeat == "pan" else ("worker", "lark", "kestrel")
    if not args.bank or any(not vars(args)[k] for k in names):
        parser.error("pass --bank and all of " + ", ".join("--" + k for k in names))
    for key in names:
        actual = replay.pan.digest(vars(args)[key])
        expected = record["programs"][key]
        if actual != expected:
            if not args.allow_rebuilt:
                raise ValueError(
                    f"different {key} executable, expected {expected}, received {actual}"
                )
            print("Rebuilt", key, actual, "published", expected, flush=True)
    verify_runtime(record["driver"])
    paths = {k: vars(args)[k] for k in names if k != "worker"}
    bank = replay.pan.load_validation(args.bank)
    panel = record[args.repeat]
    for index in replay.selection(args.repeat, len(panel), args.only):
        if args.repeat == "pan":
            draw(panel[index], args.worker, paths, bank)
        else:
            for event in EVENTS:
                result = audit.arrivals.replay(
                    bank,
                    args.worker,
                    replay.arms(paths),
                    index,
                    event,
                    cold=args.repeat == "early",
                )
                require(result == panel[index][event])
        print(args.repeat, index, "matched", flush=True)


if __name__ == "__main__":
    main()
