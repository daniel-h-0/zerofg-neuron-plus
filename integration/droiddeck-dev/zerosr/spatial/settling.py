#!/usr/bin/env python3
"""Replay two changes of render size, with a steady stretch before and after each one."""
import argparse
from itertools import chain
import json
from pathlib import Path
import re

import cadence


SIZES = {
    "near": [(1280, 720), (1279, 720), (1281, 720), (1280, 719), (1280, 721)],
    "far": [(960, 540), (1365, 767), (1280, 720), (1152, 648), (961, 540)],
}


RATES = (30, 60, 120)
HOLDS = tuple(range(1, 8))


def schedule(fps, hold=1):
    """Five slots. Each burst lasts 0.8 seconds at the requested cadence."""
    if fps not in RATES:
        raise ValueError("expected 30, 60 or 120")
    if hold not in HOLDS:
        raise ValueError("expected one to seven frames per extent")

    def burst(start):
        order = [2, 3, 4, 1-start, 2, 3, 4, start]
        frames = fps * 4 // 5
        slots = (order * (fps//10))[:(frames + hold - 1) // hold]
        # End at the old size so the first settled frame is always a change.
        slots[-1] = start
        return [slot for slot in slots for _ in range(hold)][:frames]

    return [[0]*(2*fps), burst(0), [1]*(2*fps), burst(1), [0]*(2*fps)]


def prepare(folder, frames):
    """Five crops of the same 1365 × 767 source sequence, for timing only."""
    import numpy as np
    folder.mkdir(parents=True, exist_ok=True)
    if frames.stat().st_size != 24*767*1365*4:
        raise ValueError("expected 24 complete 1365 × 767 RGBA frames")
    image = np.memmap(frames, "u1", "r", shape=(24, 767, 1365, 4))
    for name, sizes in SIZES.items():
        with (folder/name).open("xb") as stream:
            for index, (w, h) in enumerate(sizes):
                image[12+index, :h, :w].tofile(stream)
        print(name, "ZSIZES=" + ",".join(f"{w}x{h}" for w, h in sizes))
    for fps in RATES:
        with (folder/f"labels{fps}").open("x") as stream:
            for i, slot in enumerate(chain.from_iterable(schedule(fps))):
                print(i, slot, 0, 0, file=stream)


def corrected(err, trace):
    draws, slots = trace.draws, trace.slots
    replies = trace.records(err, "answer ", r"(\d+) (\d+) (\d+) (\d+) (\d+)")
    used = []
    last = 0
    for i, (packet, _, _, source, display) in enumerate(replies):
        added = draws[i] - (draws[i-1] if i else 0)
        # A direct base can leave the counter parked with no packet or
        # display ID. Retiring history jumps over old, still eligible IDs.
        if not source or source < last or (source == last and (display or packet)):
            raise ValueError(f"unexpected source at frame {i}")
        if added not in (0, 1):
            raise ValueError(f"invalid correction counter at frame {i}")
        if added:
            if not i or slots[i] != slots[i-1] or not (packet == display == last == source-1):
                raise ValueError(f"stale correction at frame {i}")
            used.append(i)
        last = source
    return used


def score(out, err, sequence, fps, npu=True, gpu=0):
    trace = cadence.Trace(out, err, sum(map(len, schedule(fps))))
    return summarize(trace, err, sequence, fps, npu, gpu)


def summarize(trace, err, sequence, fps, npu, gpu=0, *, temporal=False, hold=1):
    blocks = schedule(fps, hold)
    sizes = SIZES[sequence]
    labels = list(chain.from_iterable(blocks))
    times, finish = trace.times, trace.finish
    recorded = trace.records(err, "record ", r"(\d+) (\d+) (\d+)")
    if list(trace.slots) != labels or any((w, h) != sizes[labels[i]] or us > finish[i]-times[i]
                                    for i, (w, h, us) in enumerate(recorded)):
        raise ValueError("wrong label, extent or recording time")
    launches = [list(map(int, row)) for row in re.findall(
        r"^serial-open (\d+) (\d+) (\d+) (\d+)$", err, re.M)]
    if npu:
        if ("reaped 3 status 0" not in err.splitlines() or
                [row[:3] for row in launches] != [[i+1, *sizes[s]] for i, s in enumerate((0, 1, 0))]):
            raise ValueError("expected one clean worker per steady phase")
        used = corrected(err, trace)
    elif temporal:
        if launches or "answer " in err or list(trace.draws) != list(range(1, len(labels)+1)):
            raise ValueError("expected one GPU correction per source")
        used = range(len(labels))
    else:
        if launches or "answer " in err or any(trace.draws) or f"scaling=ZeroSR {gpu}%" not in err:
            raise ValueError("expected the GPU display filter alone")
        used = []
    report = dict(fps=fps, sequence=sequence, npu=npu, launches=[r[1:] for r in launches], phases=[])
    begin = 0
    for i, block in enumerate(blocks):
        end = begin + len(block)
        hits = [n for n in used if begin <= n < end]
        if npu and i % 2 == 0:
            launch = launches[i//2][-1]
            if not hits or not times[begin] <= launch <= times[hits[0]]:
                raise ValueError("worker did not start and recover in the steady phase")
        elif npu and hits:
            raise ValueError("unexpected correction during a resize burst")
        # Expose the one-off transition separately from the rest of the phase.
        steady = range(begin+1, end)
        series = cadence.series
        report["phases"].append(dict(start=begin, n=len(block), hits=len(hits),
            first_corrected=hits[0] if hits else None,
            first_us=times[hits[0]]-times[begin] if hits else None,
            first_record_us=recorded[begin][2],
            record_us=series([recorded[n][2] for n in steady]),
            gpu_us=series([trace.gpu[n] for n in steady]),
            busy_us=series([finish[n]-times[n] for n in steady]),
            gap_us=series([times[n]-times[n-1] for n in steady]),
            clock_hz=series([trace.clocks[n] for n in steady])))
        if temporal:
            active = [n for n in range(begin, end) if trace.active[n]]
            if i % 2 and active:
                raise ValueError("history carried across a change of size")
            if not i % 2 and (not active or active[-1] != end-1):
                raise ValueError("temporal reconstruction never settled")
            report["phases"][-1].update(locked=len(active), first_locked=active[0] if active else None)
        begin = end
    return report


def main():
    p = argparse.ArgumentParser(description=__doc__)
    cmd = p.add_subparsers(dest="action", required=True)
    write = cmd.add_parser("prepare")
    write.add_argument("input", type=Path)
    write.add_argument("directory", type=Path)
    read = cmd.add_parser("score")
    read.add_argument("stdout", type=Path)
    read.add_argument("stderr", type=Path)
    read.add_argument("sequence", choices=SIZES)
    read.add_argument("fps", choices=RATES, type=int)
    read.add_argument("route", choices=["npu", "menu"])
    read.add_argument("--gpu", type=int, default=0, help="expected display filter sharpening in percent")
    a = p.parse_args()
    if a.action == "prepare":
        prepare(a.directory, a.input)
    else:
        if not 0 <= a.gpu <= 100:
            p.error("expected 0..100 percent")
        result = score(a.stdout.read_text(), a.stderr.read_text(), a.sequence, a.fps, a.route == "npu", a.gpu)
        print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
