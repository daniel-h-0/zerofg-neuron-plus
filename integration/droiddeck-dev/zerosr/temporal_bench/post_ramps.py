"""Pair two post-enabled GPU replays with the same fixed analytic slope bank."""
import argparse
import json
from pathlib import Path
from tempfile import TemporaryDirectory

import ramp_chart as chart
from ramp_scores import check_metrics, hashes

REFERENCE = Path(__file__).resolve().parents[1] / "measurements/evidence/temporal/ramps-27.json"
ARMS = ("before", "after")


def cases():
    for size, mode in chart.cases():
        yield f"{size[0]}x{size[1]}-{mode}", size, mode


def collect(files, bank):
    runs = {}
    for key, size, mode in cases():
        panels = list(chart.regions(size, mode))
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            with (folder / "input").open("wb") as inp, (folder / "labels").open("w") as labels:
                for data, text in chart.draw(size, mode):
                    data.tofile(inp)
                    labels.write(text)
            for field in ("input", "labels"):
                if chart.digest(folder / field) != bank[key][field]:
                    raise ValueError(f"{key} changed {field}")
            runs[key] = {
                name: chart.replay(exe, "gpu", size, mode, folder, panels,
                                   history=mode != "single", post=True)
                for name, exe in files.items()
            }
    return {"files": {name: chart.digest(exe) for name, exe in files.items()},
            "bank": chart.digest(REFERENCE), "runs": runs}


def audit(report, bank):
    if set(report) != {"files", "bank", "runs"} or set(report["files"]) != set(ARMS):
        raise ValueError("paired executables")
    hashes(report["files"].values())
    runs = report["runs"]
    if report["bank"] != chart.digest(REFERENCE) or set(runs) != {k for k, _, _ in cases()}:
        raise ValueError("incomplete slope bank")
    checks = wins = lower_delta = temporal_count = 0
    for key, _, mode in cases():
        a = runs[key]
        if set(a) != set(ARMS):
            raise ValueError("missing replay")
        reference = bank[key]["current-gpu"]
        temporal = mode != "single"
        temporal_count += temporal
        for row in a.values():
            if set(row) != {*reference, "post"} or row["phase"] != reference["phase"]:
                raise ValueError("different phase or record shape")
            if type(row["post"]) is not int or row["post"] != (max(0, len(reference["phase"]) - 3) if temporal else 0):
                raise ValueError("post coverage")
            hashes([row["output"]] + ([row["history"]] if temporal else []))
            if set(row["results"]) != set(reference["results"]):
                raise ValueError("changed panels")
            for panel, scores in row["results"].items():
                check_metrics(scores, reference["results"][panel][0], temporal)
        old, new = (a[name] for name in ARMS)
        if old.get("history") != new.get("history"):
            raise ValueError(f"{key} changed post history")
        for panel, scores in old["results"].items():
            candidate = new["results"][panel]
            checks += 1
            wins += candidate[1] < scores[1]
            lower_delta += temporal and candidate[3] < scores[3]
    return dict(runs=len(runs), equal_histories=temporal_count, regions=checks,
                lower_rms=wins, lower_temporal_rms=lower_delta)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("--render", nargs=2, type=Path, metavar=("BEFORE", "AFTER"))
    args = parser.parse_args()
    bank = json.loads(REFERENCE.read_bytes())["runs"]
    if args.render:
        result = collect(dict(zip(ARMS, (p.resolve() for p in args.render))), bank)
        print(audit(result, bank))
        with args.report.open("x") as out:
            json.dump(result, out, allow_nan=False, separators=(",", ":"))
            out.write("\n")
    else:
        print(audit(json.loads(args.report.read_bytes()), bank))
