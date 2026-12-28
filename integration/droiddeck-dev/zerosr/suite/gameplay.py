"""Convert a single controlled in-game run into an anonymous result.

Use presentation.summarize for the shared Vulkan and display interval.
SR, N2/N3 and P2 sample different operations on their own schedules. They
must not be used to infer the display rate or causal identity of a phase.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
from statistics import fmean

if __package__:
    from . import presentation
else:
    import presentation

SIZES = {"S2": 10, "S3": 13, "S4": 14, "S5": 15, "N2": 7, "N3": 12, "P2": 4}
SETTINGS = {
    "enable": ("0", "1"), "grid": ("off", "lite", "full", "npu", "any"),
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
    for key, choices in (("npu_knots", ("0", "1")), ("same_source", ("0", "1")), ("async_source", ("0", "1")),
                         ("post_motion", ("0", "1")), ("pipeline_cache", ("0", "1", "system", "fg")),
                         ("queue_feedback", ("0", "1")), ("neuron_fit", ("off", "auto", "pad", "scale"))):
        setting = re.findall(r"^" + key + r"=(.*)$", text, re.M)
        if setting:
            require(len(setting) == 1 and setting[0] in choices, "invalid " + key)
            values[key] = setting[0]
    # Keep the unpublished system-only trial distinct in older receipts.
    if values.get("pipeline_cache") in ("system", "fg"):
        require(values["fg"] == "gpu", values["pipeline_cache"] + " cache requires ZeroFG GPU")
    if values.get("post_motion") == "1":
        require(values["enable"] == "1" and values["temporal"] == "1" and
                values["pattern"] == "rgss4" and values["phase_lag"] == 0 and
                (values["grid"] == "any" or values.get("npu_knots") == "1"),
                "motion detail requires continuous RGSS4 with automatic phase")
    if values.get("npu_knots") == "1":
        require(values["grid"] == "npu" and values["fg"] in ("off", "neuron") and
                values.get("same_source") != "1" and
                (values["fg"] != "neuron" or values["npu_sync"] == 0),
                "ZeroSR NPU requires NPU scaling alone or buffered Neuron+")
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
    ticks, gpu, receipts = [], [], {}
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
        elif name in SIZES:
            require(ticks, "receipt without clock")
            stamp, row = decode(fields)
            if stamp > ticks[-1]+40 or ticks[-1]-stamp > 550:
                continue
            if stamp-ticks[0] < (row[1] if name == "P2" else 530):
                continue
            record(receipts, name, stamp, row)

    require(len(ticks) >= 2 and gpu, "no timing observations")
    readings = summarize_receipts(receipts)
    busy, elapsed = (sum(row[i] for row in gpu) for i in (0, 1))
    return {
        "poll_ms": ticks[-1] - ticks[0],
        "gpu": {"samples": len(gpu), "busy_percent": round(100 * busy / elapsed, 2),
                "sample_mhz": round(fmean(row[2] for row in gpu) / 1e6, 2)},
        **readings,
    }


def decode(fields):
    require(fields and fields[0] in SIZES and len(fields) == SIZES[fields[0]] + 2, "wrong live record")
    stamp, *row = map(integer, fields[1:])
    return stamp, row


def record(receipts, tag, stamp, row):
    entries = receipts.setdefault(tag[0], {})
    if stamp in entries:
        require(entries[stamp] == row, "inconsistent duplicate")
        return
    if entries:
        last = next(reversed(entries))
        require(stamp - last >= (row[1] if tag == "P2" else 500), "overlapping receipt")
    entries[stamp] = row


def fit(height, row):
    """Validate the observed N3 rectangle like ZeroLive.fit. A request alone proves no fit."""
    w, h, method, pw, ph = row
    cw = height * 16 // 9
    require(16 <= min(w, h) and max(w, h) <= min(8192, 4 * min(w, h)) and
            (w, h) not in ((1280, 720), (1920, 1080)) and 1 <= pw <= cw and 1 <= ph <= height,
            "invalid fit geometry")
    if method == 1:
        require((pw, ph) == (w, h), "invalid padding")
    else:
        require(method == 2 and pw <= 4*w and ph <= 4*h and w <= 4*pw and h <= 4*ph, "invalid scaling")
        expected = ((cw, (2*h*cw + w) // (2*w)) if cw*h <= height*w else
                    ((2*w*height + h) // (2*h), height))
        require((pw, ph) == expected, "invalid fitted rectangle")
    return {"input": [w, h], "method": "pad" if method == 1 else "scale", "picture": [pw, ph]}


def possible_order(count, grid, switches, longest_gap):
    """Can these hits and misses be arranged into alternating runs of this length?"""
    missed = count - grid
    if switches == 0:
        return (not grid or not missed) and longest_gap == missed
    if not (0 < switches < count and 1 <= longest_gap <= missed):
        return False
    runs = switches + 1
    # A gap of the reported length plus at least one miss per other
    # gap must fit. No gap can be longer than the reported maximum.
    return any(runs - gaps <= grid and longest_gap + gaps - 1 <= missed <= longest_gap * gaps
               for gaps in (runs // 2, (runs + 1) // 2))


def summarize_receipts(receipts):
    """Only combine windows of the same type, geometry, worker and fit."""
    s, n, p = (list(receipts.get(name, {}).values()) for name in "SNP")
    # S4 counts several input sizes even if every window ends at the same size.
    require(all(len(row) != SIZES["S4"] for row in s), "render size changed within a window")
    require(len({tuple(row[:6]) for row in s}) <= 1 and
            len({tuple(row[:2] + row[7:]) for row in n}) <= 1 and
            len({row[0] for row in p}) <= 1, "route changed during capture")
    require(len({len(row) for row in s}) <= 1, "changed SR receipt version")
    for w, h, ow, oh, route, flags, count, grid, lock, detail, *timing in s:
        require(1 <= min(w, h, ow, oh) and max(w, h, ow, oh) <= 32768 and
                (route <= 4 or route == 5 and timing) and flags <= 31 and 1 <= count <= 4096 and grid <= count and
                detail <= lock <= count and (not grid or route and flags & 1) and
                (not lock or flags & 2) and (not detail or flags & 16), "invalid SR receipt")
        if timing:
            split, current, parallel, *order = timing
            require(max(split, current) <= count and parallel <= min(split, current) and
                    (not any(timing[:3]) or flags & 1 and (route == 3 or route == 5 and not current)),
                    "invalid SR scheduling counts")
            if order:
                require(route == 5 and flags & 5 == 5 and possible_order(count, grid, *order),
                        "invalid NPU correction order")
    for height, mode, jobs, hits, want, made, us, *_ in n:
        require(height in (720, 1080) and 1 <= mode <= 255 and 1 <= jobs <= 4096 and hits <= jobs and
                hits <= made <= hits * 3 and jobs-hits <= want-made <= (jobs-hits) * 3 and
                us <= 10000000 and (hits or us == 0), "invalid Neuron+ receipt")
    for state, ms, sources, generated in p:
        require(state < 6 and 500 <= ms <= 2000 and 1 <= sources <= 4096 and generated <= sources * 3,
                "invalid output receipt")

    def total(rows, i):
        return sum(row[i] for row in rows)

    results = {}
    if s:
        results["sr"] = {"samples": len(s), "size": s[0][:4], "grid_route": s[0][4], "flags": s[0][5],
                         "frames": total(s, 6), "grid": total(s, 7),
                         "locked": total(s, 8), "detail": total(s, 9)}
        if len(s[0]) >= SIZES["S3"]:
            results["sr"].update(early=total(s, 10), current=total(s, 11), parallel=total(s, 12))
        # Count only the observed windows. S3 has no information
        # about switches or runs of missed corrections within a window.
        if s[0][4] == 5 and s[0][5] & 5 == 5:
            results["sr"]["correction_intervals"] = {
                "full": sum(row[7] == row[6] for row in s),
                "partial": sum(0 < row[7] < row[6] for row in s),
                "empty": sum(row[7] == 0 for row in s),
            }
            if len(s[0]) == SIZES["S5"]:
                results["sr"]["within_intervals"] = {
                    "adjacent_pairs": total(s, 6) - len(s),
                    "correction_switches": total(s, 13),
                    "longest_gap_frames": max(row[14] for row in s),
                }
    if n:
        hits = total(n, 3)
        mean = sum(row[6] * row[3] for row in n) / hits if hits else None
        results["neuron"] = {"samples": len(n), "height": n[0][0], "mode": n[0][1],
                             "jobs": total(n, 2), "completed": hits, "requested": total(n, 4),
                             "generated": total(n, 5), "mean_us": round(mean, 1) if hits else None}
        if len(n[0]) == 12:
            results["neuron"]["fit"] = fit(n[0][0], n[0][7:])
    if p:
        # Preserve the P2 field names. "real" counts output groups and
        # "generated" counts their extra slots. Older builds could count
        # failed endpoints. Neither field measures panel scanout.
        results["output"] = {"samples": len(p), "state": p[0][0], "elapsed_ms": total(p, 1),
                             "real": total(p, 2), "generated": total(p, 3)}
    return results


def counters(text):
    """One bounded capture, using the same leading-batch rule as ZeroMeter."""
    receipts = {}
    start = end = None
    for line in text.splitlines():
        fields = line.split()
        if not fields:
            continue
        if fields[0] in ("START", "END"):
            require(len(fields) == 3, "invalid clock sample")
            stamp = integer(fields[1])
            if fields[0] == "START":
                require(start is None, "repeated start")
                start = stamp
            else:
                require(start is not None and end is None and stamp > start, "invalid end")
                end = stamp
        elif fields[0] == "METRIC" and fields[1:2] != ["H1"]:
            require(start is not None and end is None, "unbounded metric")
            stamp, row = decode(fields[1:])
            record(receipts, fields[1], stamp, row)
    require(end is not None and receipts, "missing window or counters")
    for kind, entries in receipts.items():
        first = next(iter(entries))
        require(first * 1000 >= start and next(reversed(entries)) * 1000 <= end, "stale metric")
        # SR and Neuron+ have no interval length. Output has a measured
        # duration, so it can include the first complete batch.
        if kind != "P" or (first - entries[first][1]) * 1000 < start:
            del entries[first]
        require(entries, "no complete interval")
    return {"trace_sha256_lf": hashlib.sha256(text.encode("utf-8")).hexdigest(),
            "window_us": end - start, "samples": summarize_receipts(receipts)}


def summarize(text):
    config, actions = settings(text)
    display = presentation.summarize(text)
    require("source" in display, "missing game ledger")
    # Independent clocks. SR counts work recorded, N2/N3 worker jobs,
    # P2 compositor callbacks. None of them identifies the buffer on screen.
    readings = live(text)
    if "sr" in readings:
        route = 5 if config.get("npu_knots") == "1" else SETTINGS["grid"].index(config["grid"])
        require(config["enable"] == "1" and readings["sr"]["grid_route"] == route, "SR profile mismatch")
        if route == 5 and readings["sr"].get("early"):
            require(config["fg"] == "neuron", "unpaired continuous early submission")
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
    parser.add_argument("--counters", action="store_true", help="read a START/METRIC/END capture")
    args = parser.parse_args()
    read = counters if args.counters else summarize
    captures = [read(path.read_text(encoding="utf-8")) for path in args.trace]
    require(len({x["trace_sha256_lf"] for x in captures}) == len(captures), "duplicate trace")
    print(json.dumps(captures, indent=2))
