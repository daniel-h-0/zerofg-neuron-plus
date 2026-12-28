#!/usr/bin/env python3
"""Check a paced spatial replay. Intervals and GPU execution measure different work."""
import argparse
import json
import math
from pathlib import Path
import re
import statistics


def series(values):
    return dict(median=statistics.median(values), p95=sorted(values)[math.ceil(.95*len(values))-1],
                maximum=max(values))


def size_cycle(text):
    cycle = text.split(",")
    if len(cycle) > 16 or not all(re.fullmatch(r"[1-9][0-9]*x[1-9][0-9]*", s) for s in cycle):
        raise ValueError("expected 1 to 16 comma-separated WxH inputs")
    return [tuple(map(int, s.split("x"))) for s in cycle]


class Frames:
    """Common records for timed replays and single-picture checks."""
    def __init__(self, out, err, count):
        self.count = count
        self.slots, self.gpu = zip(*self.records(out, "", r"(\d+) -?\d+ 0 (\d+)"))
        self.clocks, self.draws = zip(*self.records(err, "rate ", r"(\d+) 0 (\d+)"))

    def records(self, text, tag, pattern):
        rows = re.findall("^"+tag+r"(\d+) "+pattern+r"$", text, re.M)
        if [int(r[0]) for r in rows] != list(range(self.count)):
            raise ValueError(f"missing, repeated or unordered {tag or 'output '}records")
        return [tuple(map(int, row[1:])) for row in rows]

    def matched(self, err):
        """Steady geometry and one worker. Resizing uses settling.py instead."""
        if "reaped 1 status 0" not in err.splitlines():
            raise ValueError("worker did not exit cleanly")
        replies = self.records(err, "answer ", r"(\d+) (\d+) (\d+) (\d+) (\d+)")
        used = []
        for i, (packet, _, _, source, display) in enumerate(replies):
            added = self.draws[i] - (self.draws[i-1] if i else 0)
            if added not in (0, 1) or not source or (i and source != replies[i-1][3]+1):
                raise ValueError("source or correction counter skipped a frame")
            if added:
                if not i or packet != display or display != source-1:
                    raise ValueError("correction applied to the wrong picture")
                used.append(i)
        return used


class Trace(Frames):
    """All times are in microseconds relative to the first submission."""
    def __init__(self, out, err, count):
        super().__init__(out, err, count)
        self.intervals(err)

    def intervals(self, err):
        self.times = [t for t, in self.records(err, "input ", r"(\d+)")]
        self.finish = [t for t, in self.records(err, "complete ", r"(\d+)")]
        if self.times[0] or any(a >= b for a, b in zip(self.times, self.finish)) or any(
                a > b for a, b in zip(self.finish, self.times[1:])):
            raise ValueError("inconsistent submission and fence times")


def score(out, err, route, count, warm=20, sizes=None):
    """One submission per label. Only credit the correction applied to its source."""
    if count < 2 or not 0 <= warm < count-1 or route not in ("scaler", "gpu", "npu"):
        raise ValueError("invalid route or frame count")
    trace = Trace(out, err, count)
    times, finish, gpu, draws = trace.times, trace.finish, trace.gpu, trace.draws
    report = dict(route=route, frames=count, first_busy_us=finish[0])
    if sizes is not None:
        if route == "npu":
            raise ValueError("resize replay requires a synchronous scaler")
        cycle = size_cycle(sizes)
        recorded = trace.records(err, "record ", r"(\d+) (\d+) (\d+)")
        for i, (width, height, us) in enumerate(recorded):
            if (width, height) != cycle[i % len(cycle)] or us > finish[i] - times[i]:
                raise ValueError(f"unexpected input size or recording time at frame {i}")
        report.update(sizes=cycle, record_us=series([us for _, _, us in recorded[warm:]]))
    elif re.search(r"^record ", err, re.M):
        raise ValueError("pass the expected ZSIZES sequence for resize replay")
    if route == "npu":
        used = trace.matched(err)
        if not used or used[0] >= count-1:
            raise ValueError("no steady state")
        first = used[0]
        applied = set(used)
        report.update(first_hit_us=times[first], hits=len(used), warm_frames=count-first,
                      missing=[i for i in range(first, count) if i not in applied],
                      corrected_gpu_us=series([gpu[i] for i in used]))
    else:
        if "answer " in err or draws != (tuple(range(1, count+1)) if route == "gpu" else (0,)*count):
            raise ValueError("unexpected route or GPU dispatch count")
        first = warm
    report.update(start_frame=first,
                  interval_us=series([b-a for a, b in zip(times[first:], times[first+1:])]),
                  busy_us=series([b-a for a, b in zip(times[first:], finish[first:])]),
                  gpu_us=series(gpu[first:]), clock_hz=series(trace.clocks[first:]))
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stdout", type=Path)
    parser.add_argument("stderr", type=Path)
    parser.add_argument("route", choices=["scaler", "gpu", "npu"])
    parser.add_argument("--frames", type=int, default=160)
    parser.add_argument("--warm", type=int, default=20, help="initial frames omitted on the GPU")
    parser.add_argument("--sizes", help="expected ZSIZES cycle for GPU resize replay")
    a = parser.parse_args()
    print(json.dumps(score(a.stdout.read_text(), a.stderr.read_text(), a.route, a.frames, a.warm, a.sizes), indent=2))
