"""Convert a single controlled in-game run into an anonymous result.

Use presentation.summarize for the shared Vulkan and display interval.
S2/S3, N2 and P2 sample different operations on their own schedules. They
must not be used to infer the display rate or causal identity of a phase.
"""
import argparse
from collections import defaultdict
import hashlib
import json
from pathlib import Path
import re
from statistics import fmean

if __package__:
    from . import presentation
else:
    import presentation

SIZES = {"S2": 10, "N2": 7, "P2": 4}
SETTINGS = {
    "enable": ("0", "1"), "grid": ("off", "lite", "full", "npu"),
    "temporal": ("0", "1"), "temporal_detail": ("0", "1"),
    "early_fold": ("0", "1"), "fg": ("neuron", "gpu", "off"),
    "pattern": ("off", "rgss4"),
}


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def integer(value, maximum=2**63-1):
    require(re.fullmatch(r"[0-9]{1,19}", value) and int(value) <= maximum, "invalid counter")
    return int(value)


def settings(text):
    accepted = re.findall(r"^STICK_ACCEPTED (\d+)$", text, re.M)
    require(len(accepted) == 1 and 0 < integer(accepted[0], 4096) and int(accepted[0]) % 2 == 0, "incomplete movement")
    require(re.findall(r"^BEFORE (\d+)$", text, re.M) == ["0"] and
            re.findall(r"^GODOT_ERRORS (\d+)$", text, re.M) == ["0"], "game reported errors")
    begin = re.findall(r"^BEGIN ([a-z0-9_-]+)$", text, re.M)
    require(len(begin) == 1 and re.findall(r"^FINISH ([a-z0-9_-]+)$", text, re.M) == begin,
            "incomplete capture")
    values = {}
    for name in (*SETTINGS, "pace_fps", "queue_us", "phase_lag", "neuron_mode", "fg_force_mult", "npu_sync"):
        matches = re.findall(r"^" + name + r"=(.*)$", text, re.M)
        if name == "early_fold" and not matches:
            matches = ["0"]
        require(len(matches) == 1, "unknown or repeated " + name)
        value = matches[0]
        if name in SETTINGS:
            require(value in SETTINGS[name], "unsupported " + name)
            values[name] = value
        else:
            values[name] = integer(value, 100000)
    for key in ("same_source", "async_source"):
        setting = re.findall(r"^" + key + r"=(.*)$", text, re.M)
        if setting:
            require(len(setting) == 1 and setting[0] in ("0", "1"), "invalid " + key)
            values[key] = setting[0]
    if values.get("same_source") == "1":
        require(values["early_fold"] == "1" and values["grid"] == "npu" and
                values["fg"] == "neuron", "current source requires paired early submission")
    if values.get("async_source") == "1":
        require(values.get("same_source") == "1", "parallel submission requires current source")
    # Record the game layer's queue_next line when a trace has one, so that a deferred
    # receipt and cap is never read as an ordinary queue wait. Diagnostic layers also
    # took 1. Which routes may carry the line is the writer's decision, not this record's.
    deferred = re.findall(r"^queue_next=(.*)$", text, re.M)
    if deferred:
        require(len(deferred) == 1, "repeated queue_next")
        values["queue_next"] = integer(deferred[0], 100000)
    return values, int(accepted[0])


def live(text):
    ticks, gpu, receipts = [], [], defaultdict(dict)
    for line in text.splitlines():
        fields = line.split()
        if not fields:
            continue
        name = fields[0]
        if name == "TIME":
            require(len(fields) == 5 and re.fullmatch(r"[0-9]+\.[0-9]{1,3}", fields[1]), "invalid uptime")
            t = round(float(fields[1]) * 1000)
            require(not ticks or t > ticks[-1], "uptime stalled")
            ticks.append(t)
            b, duration, hz = map(integer, fields[2:])
            require(0 <= b <= duration and duration > 0, "invalid busy counter")
            if not gpu or gpu[-1][:2] != (b, duration):
                gpu.append((b, duration, hz))
        elif name in SIZES or name == "S3":
            extended = name == "S3"
            if extended:
                name = "S2"
            require(ticks and len(fields) == SIZES[name] + 2 + 3 * extended, "wrong live record")
            stamp, *row = map(integer, fields[1:])
            if stamp > ticks[-1]+40 or ticks[-1]-stamp > 550:
                continue
            if stamp-ticks[0] < (row[1] if name == "P2" else 530):
                continue
            entries = receipts[name]
            if stamp in entries:
                require(entries[stamp] == row, "inconsistent duplicate")
                continue
            if entries:
                last = next(reversed(entries))
                require(stamp - last >= (row[1] if name == "P2" else 500), "overlapping receipt")
            entries[stamp] = row

    require(len(ticks) >= 2 and gpu, "no timing observations")
    s, n, p = (list(receipts[name].values()) for name in SIZES)
    require(len({tuple(row[:6]) for row in s}) <= 1 and
            len({tuple(row[:2]) for row in n}) <= 1 and
            len({row[0] for row in p}) <= 1, "route changed during capture")
    require(len({len(row) for row in s}) <= 1, "changed SR receipt version")
    for w, h, ow, oh, route, flags, count, grid, lock, detail, *timing in s:
        require(1 <= min(w, h, ow, oh) and max(w, h, ow, oh) <= 32768 and
                route <= 3 and flags <= 31 and 1 <= count <= 4096 and grid <= count and
                detail <= lock <= count and (not grid or route and flags & 1) and
                (not lock or flags & 2) and (not detail or flags & 16), "invalid SR receipt")
        if timing:
            split, current, parallel = timing
            require(max(split, current) <= count and parallel <= min(split, current) and
                    (not any(timing) or route == 3 and flags & 1), "invalid SR scheduling counts")
    for height, mode, jobs, hits, want, made, us in n:
        require(height in (720, 1080) and 1 <= mode <= 255 and 1 <= jobs <= 4096 and hits <= jobs and
                hits <= made <= hits * 3 and jobs-hits <= want-made <= (jobs-hits) * 3 and
                us <= 10000000 and (hits or us == 0), "invalid Neuron+ receipt")
    for state, ms, sources, generated in p:
        require(state < 6 and 500 <= ms <= 2000 and 1 <= sources <= 4096 and generated <= sources * 3,
                "invalid output receipt")

    def total(rows, i):
        return sum(row[i] for row in rows)

    results = {
        "poll_ms": ticks[-1] - ticks[0],
        "gpu": {"samples": len(gpu), "busy_percent": round(100 * total(gpu, 0) / total(gpu, 1), 2),
                "sample_mhz": round(fmean(row[2] for row in gpu) / 1e6, 2)},
    }
    if s:
        results["sr"] = {"samples": len(s), "size": s[0][:4], "grid_route": s[0][4], "flags": s[0][5],
                         "frames": total(s, 6), "grid": total(s, 7),
                         "locked": total(s, 8), "detail": total(s, 9)}
        if len(s[0]) == 13:
            results["sr"].update(early=total(s, 10), current=total(s, 11), parallel=total(s, 12))
    if n:
        hits = total(n, 3)
        mean = sum(row[6] * row[3] for row in n) / hits if hits else None
        results["neuron"] = {"samples": len(n), "height": n[0][0], "mode": n[0][1],
                             "jobs": total(n, 2), "completed": hits, "requested": total(n, 4),
                             "generated": total(n, 5), "mean_us": round(mean, 1) if hits else None}
    if p:
        results["output"] = {"samples": len(p), "state": p[0][0], "elapsed_ms": total(p, 1),
                             "real": total(p, 2), "generated": total(p, 3)}
    return results


def summarize(text):
    config, actions = settings(text)
    display = presentation.summarize(text)
    require("source" in display, "missing game ledger")
    # Independent clocks. S2/S3 count SR work recorded, N2 completed jobs,
    # P2 compositor callbacks. None of them identifies the buffer on screen.
    readings = live(text)
    if "sr" in readings:
        require(config["enable"] == "1" and readings["sr"]["grid_route"] ==
                ("off", "lite", "full", "npu").index(config["grid"]), "SR profile mismatch")
        for observation, option in (("early", "early_fold"), ("current", "same_source"),
                                    ("parallel", "async_source")):
            require(not readings["sr"].get(observation) or config.get(option) == "1",
                    "unexpected " + observation + " submission")
    if "neuron" in readings:
        require(config["fg"] == "neuron" and readings["neuron"]["mode"] == config["neuron_mode"],
                "Neuron+ profile mismatch")
    if "output" in readings:
        require(config["fg"] in ("gpu", "neuron") and
                (readings["output"]["state"] == 0) == (config["fg"] == "gpu"), "output mismatch")
    source = display.pop("source")
    display.pop("worker")
    return {"trace_sha256_lf": hashlib.sha256(text.encode("utf-8")).hexdigest(),
            "controls": config, "stick_events": actions, "vulkan": source,
            "display": display, "samples": readings}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path, nargs="+")
    captures = [summarize(path.read_text(encoding="utf-8")) for path in parser.parse_args().trace]
    require(len({x["trace_sha256_lf"] for x in captures}) == len(captures), "duplicate trace")
    print(json.dumps(captures, indent=2))
