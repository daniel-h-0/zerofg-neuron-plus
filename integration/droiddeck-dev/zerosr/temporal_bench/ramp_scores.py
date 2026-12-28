"""Check the analytical slope ledger and report absolute errors on the 0–255 scale."""

import argparse
import json
import math
import re
from pathlib import Path

import ramp_chart as chart


def hashes(values):
    values = tuple(values)
    if not all(isinstance(k, str) and re.fullmatch("[0-9a-f]{64}", k) for k in values):
        raise ValueError("invalid replay digest")
    if len(set(values)) != len(values):
        raise ValueError("duplicate input or file")


def check_metrics(row, n, temporal):
    if len(row) != 5 or type(row[0]) is not int or row[0] != n:
        raise ValueError("unexpected observation count")
    _, rms, peak, third, fourth = row
    if any(
        type(x) not in (int, float) or not math.isfinite(x) or not 0 <= x <= 255
        for x in row[1:3]
    ):
        raise ValueError("invalid brightness error")
    if rms > peak or rms + 1.0e-7 < peak / math.sqrt(
        n * (chart.SCORED if temporal else 1)
    ):
        raise ValueError("inconsistent peak")
    if type(fourth) not in (float, int) or not 0 <= fourth <= rms:
        raise ValueError("inconsistent dispersion")
    if temporal:
        limit = 2 * math.sqrt(chart.SCORED / (chart.SCORED - 1)) * fourth
        if type(third) not in (int, float) or not 0 <= third <= limit + 2.0e-7:
            raise ValueError("impossible frame difference")
    else:
        if type(third) is not int or not 0 <= third <= n:
            raise ValueError("invalid count outside rounding interval")
        beyond = max(0.0, peak - 0.500001)
        if (
            bool(beyond) != bool(third)
            or not beyond / math.sqrt(n) - 1.0e-7
            <= fourth
            <= beyond * math.sqrt(third / n) + 1.0e-7
        ):
            raise ValueError("inconsistent excess error")


def audit(data, baseline):
    files = data["files"]
    hashes(files.values())
    if set(files) != {"full", "prior", "current", "worker", "control"} or any(
        files[k] != baseline["files"]["current" if k == "prior" else k]
        for k in ("full", "prior", "worker")
    ):
        raise ValueError("baseline binaries differ from the natural motion run")
    cases = {f"{w}x{h}-{mode}": ((w, h), mode) for (w, h), mode in chart.cases()}
    if set(data["runs"]) != set(cases):
        raise ValueError("incomplete size or mode coverage")
    summary = {}
    for key, (size, mode) in cases.items():
        raw = data["runs"][key]
        pins = {"labels", "input", "response"}
        roles = [f"{k}-{a}" for k, a in chart.builds(size)]
        if set(raw) != pins | set(roles):
            raise ValueError("missing replay or control")
        hashes(raw[k] for k in pins)
        n = {name: len(index) for name, index, _ in chart.regions(size, mode)}
        temporal = mode != "single"
        summary[key] = {}
        for role in roles:
            result = raw[role]
            traced = temporal and role != "full-full"
            fields = {"output", "phase", "results"} | ({"history"} if traced else set())
            if set(result) != fields:
                raise ValueError("unexpected or missing history receipt")
            hashes([result["output"]] + ([result["history"]] if traced else []))
            if (
                traced
                and role.startswith("current-")
                and result["history"]
                != raw["prior-" + role.removeprefix("current-")]["history"]
            ):
                raise ValueError("changed history")
            phase = result["phase"]
            if not re.fullmatch("[0-3]*", phase) or len(phase) != (
                chart.FRAMES - 7 if temporal else 0
            ):
                raise ValueError("missing phase decision")
            if role != "full-full" and phase.strip("0"):
                raise ValueError("continuous phase differed from the known projections")
            values = result["results"]
            if set(values) != set(n):
                raise ValueError("missing interior")
            for name, points in n.items():
                check_metrics(values[name], points, temporal)
            row = values["scene" if mode == "hud" else "all"]
            summary[key][role] = row[3] if temporal else 100 * row[3] / row[0]
    return summary


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("ledger", type=Path)
    p.add_argument(
        "--baseline",
        type=Path,
        default=Path(__file__).resolve().parents[1]
        / "measurements/evidence/temporal/natural-motion-27.json",
    )
    args = p.parse_args()
    result = audit(
        json.loads(args.ledger.read_bytes()), json.loads(args.baseline.read_bytes())
    )
    print(
        "Single shows % beyond rounding. Jitter and HUD show RMS change of scene error."
    )
    for k, v in result.items():
        print(k, *(f"{role} {score:.4f}" for role, score in v.items()))
