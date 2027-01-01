"""Change input size inside a running arbitrary-grid replay.

Keep the scene and the source clock continuous across the changes. Run
the landing again from a cold renderer, retaining the exact same samples.
No Android connection, wall-clock pacing or worker is used. The integer
route exercises the queue in the absence of replies.
"""

import argparse
import hashlib
import json
import math
import os
import subprocess
import tempfile
from pathlib import Path

import numpy as np

import lark_results as baseline
import natural_motion as pan
import readback
import recurrent_kestrel as trial
import recurrent_subpixel as sub
from recurrent_checks import digest, require

SIZES = ((1280, 720), (1248, 702), (1312, 738))
FRAMES = 48
LAND = 20
CASES = ((0, 1), (1, -1), (0, -1), (1, 1), (2, 1), (2, -1))


def plan(case):
    if type(case) is not int or not 0 <= case < len(CASES):
        raise ValueError("unknown resize case")
    end, direction = CASES[case]
    a, b, c = (int((end + k) % len(SIZES)) for k in (1, 2, 0))
    slots = [a] * 12 + [b, c, a, b, b, b, a, a] + [c] * (FRAMES - LAND)
    xy = (np.arange(FRAMES)[:, None] - FRAMES // 2) * np.array([1.25, -0.5]) * direction
    return slots, xy


def offsets(slots):
    # Model the layer's omission of jitter when allocation changes.
    start = wait = 0
    for i, slot in enumerate(slots):
        if i and slot != slots[i - 1]:
            stay = i - start
            wait = 1 if not wait or stay >= 8 else max(wait, stay)
            start = i
        yield (0, 0) if i - start < wait else tuple(pan.OFFSETS[i % 4])


def prepare(sheet, sequence, path):
    # No inactive pixels enter the digest or the renderer. Leave the
    # unused pages in each indexed clip sparse.
    sizes = [4 * w * h for w, h in SIZES]
    slots, xy = sequence
    samples = []
    with (path / "input").open("wb") as out:
        out.truncate(len(slots) * sum(sizes))
        for i, (slot, move, shift) in enumerate(
            zip(slots, xy, offsets(slots), strict=True)
        ):
            w, h = SIZES[slot]
            rx, ry = sheet.shape[1] / w, sheet.shape[0] / h
            y = pan.sharp_sample(
                sheet, (w, h), 2 * move[0] + rx * shift[0], 2 * move[1] + ry * shift[1]
            )
            rgba = np.full((h, w, 4), 255, "u1")
            rgba[:, :, :3] = y[:, :, None]
            samples.append(hashlib.sha256(rgba).hexdigest())
            out.seek(len(slots) * sum(sizes[:slot]) + i * sizes[slot])
            rgba.tofile(out)
    return samples


def draw(exe, path, slots, *, cold, integer, debug=False, packets=False):
    start = LAND if cold else 0
    phases = list(offsets(slots))
    n = len(slots) - start
    # The cycle length controls both frame lookup and the offset of
    # each geometry. Replicate only the actual landing clip for cold.
    src = path / "input"
    if cold:
        slot = slots[start]
        w, h = SIZES[slot]
        stride = 4 * w * h
        coldsrc = path / "cold"
        pos = sum(4 * x * y for x, y in SIZES[:slot])
        with src.open("rb") as source, coldsrc.open("wb") as dest:
            source.seek(pos * len(slots) + stride * start)
            dest.truncate(n * sum(4 * x * y for x, y in SIZES))
            dest.seek(pos * n)
            for _ in range(n):
                block = source.read(stride)
                require(len(block) == stride)
                dest.write(block)
        src = coldsrc
    with (path / "labels").open("w") as f:
        for i in range(n):
            print(i, slots[start + i], *phases[start + i], file=f)
    output = path / "output"
    output.unlink(missing_ok=True)
    env = {
        k: v
        for k, v in os.environ.items()
        if k not in ("PACE", "ZWORKER", "ZIMPORT", "ZOVERLAP", "ZLAST")
    }
    env.update(ZINDEX="1", ZCYCLE=str(n), ZSIZES=",".join(f"{w}x{h}" for w, h in SIZES))
    opts = ["grid=npu", "npu_knots=1", "npu_sync=0"] if integer else ["grid=any"]
    cmd = [
        Path(exe).resolve(),
        src,
        "labels",
        output,
        f"size={max(w for w, h in SIZES)}x{max(h for w, h in SIZES)}",
        "out=1920x1080",
        "temporal=1",
        "sharp=0.20",
        "ms=16",
        *opts,
    ]
    run = subprocess.run(
        cmd, cwd=path, env=env, text=True, capture_output=True, check=False
    )
    if debug:
        print(run.stdout, run.stderr, flush=True)
    if run.returncode or "VUID-" in run.stderr or "Validation Error" in run.stderr:
        raise ValueError(f"renderer returned {run.returncode} {run.stderr[-500:]}")
    ls = run.stderr.splitlines()
    records = [list(map(int, x.split()[1:4])) for x in ls if x.startswith("record ")]
    require(records == [[i, *SIZES[k]] for i, k in enumerate(slots[start:])])
    owners = [list(map(int, x.split()[1:])) for x in ls if x.startswith("owner ")]
    expected = 0 if integer else n
    trace = {}
    if packets:
        require(integer and not cold)
        data = [list(map(int, x.split()[1:])) for x in ls if x.startswith("response ")]
        require(len(data) == n and all(len(r) == 6 for r in data))
        trace["responses"] = data
        expected = data[-1][-1]
    require(f"Grid dispatches or matched responses: {expected}" in ls)
    locks = []
    previous = 0
    votes = []
    for i, l in enumerate(run.stdout.splitlines()):
        parts = l.split()
        require(len(parts) in (5, 8))
        require([int(x) for x in parts[:2]] == [i, i % 4])
        value = int(parts[3])
        require(value - previous in (0, 1))
        locks.append(value - previous)
        previous = value
        votes.append(readback.rotation(parts) if len(parts) == 8 else None)
    require(len(locks) == n)
    display = np.memmap(output, "u1", "r", shape=(n, 1080, 1920, 4))
    require(output.stat().st_size == display.nbytes)
    frames = [hashlib.sha256(frame).hexdigest() for frame in display]
    del display
    return {
        "display": frames,
        "owners": owners,
        "locks": locks,
        "votes": votes,
        **trace,
    }


def alter(path, slots, samples):
    # Replace every sample before the final change with its photographic
    # negative. Keep alpha, geometry, elapsed time and the last 28 samples.
    sizes = [4 * w * h for w, h in SIZES]
    other = []
    with (path / "input").open("r+b") as out:
        for i, slot in enumerate(slots):
            at = len(slots) * sum(sizes[:slot]) + i * sizes[slot]
            out.seek(at)
            data = bytearray(out.read(sizes[slot]))
            require(hashlib.sha256(data).hexdigest() == samples[i])
            if i < LAND:
                frame = np.frombuffer(data, "u1").reshape(-1, 4)
                frame[:, :3] ^= 255
                out.seek(at)
                out.write(data)
            other.append(hashlib.sha256(data).hexdigest())
    return other


def source_ids(owners, slots, integer):
    n = len(slots)
    if not integer:
        require(owners == [])
        return list(range(n))
    require(len(owners) == n)
    ids = []
    for i, (index, source, display) in enumerate(owners):
        require(index == i and source > 0 and 0 <= display <= source)
        # The allocator can suppress the queue during a burst. A zero
        # display token means the current draw has no pending correction.
        delay = source - display if display else 0
        require(delay in (0, 1))
        if delay:
            require(i and slots[i - 1] == slots[i] and owners[i - 1][1] == display)
        ids.append(i - delay)
    return ids


def assess(path, sheet, sequence, display, integer):
    slots, xy = sequence
    ids = source_ids(display["owners"], slots, integer)
    n = len(slots)
    images = np.memmap(path / "output", "u1", "r", shape=(n, 1080, 1920, 4))
    # Each picture is compared to its owner, including the duplicated
    # frame on entering the delayed route and the reset during resize.
    metrics = []
    prior = []
    history = []
    for i, j in enumerate(ids):
        x, y = xy[j]
        offset = np.floor(xy[j]).astype(int)
        ref = sub.tiles(pan.sample(sheet, 2, 2, 2 * x, 2 * y), offset).astype("f4")
        out = sub.tiles(
            images[i, ..., :3].astype("f4") @ np.array([0.25, 0.5, 0.25], "f4"), offset
        )
        e = out - ref
        target = pan.fine(ref)
        fine = pan.fine(out)
        row = [
            np.mean(pan.interior(e) ** 2, dtype="f8"),
            np.mean((fine - target) ** 2, dtype="f8"),
            np.mean(fine * target, dtype="f8"),
            np.mean(target**2, dtype="f8"),
        ]
        if i >= n - 12:
            prior.append(e)
            history.append(xy[j])
        metrics.append(list(map(float, row)))
    require(ids[-12:] == list(range(n - 12 - int(integer), n - int(integer))))
    adjacent = sub.adjacent(np.stack(prior), np.stack(history))
    cycle = np.stack(prior[4:]) - np.stack(prior[:-4])
    motion = [
        np.mean(pan.interior(x) ** 2, axis=tuple(range(1, x.ndim)), dtype="f8").tolist()
        for x in (adjacent, cycle)
    ]
    return {"source": ids, "metrics": metrics, "motion": motion}


def replay(images, exe, case, integer, *, debug=False):
    sheet = pan.source(images, 4)
    seq = plan(case)
    slots, _ = seq
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        samples = prepare(sheet, seq, path)
        warm = draw(exe, path, slots, cold=False, integer=integer, debug=debug)
        quality = assess(path, sheet, seq, warm, integer)
        cold = draw(exe, path, slots, cold=True, integer=integer, debug=debug)
        changed = alter(path, slots, samples)
        negative = draw(exe, path, slots, cold=False, integer=integer, debug=debug)
    return {
        "case": case,
        "integer": integer,
        "source": hashlib.sha256(sheet).hexdigest(),
        "samples": samples,
        "negative": changed,
        "display": warm,
        "cold": cold,
        "repeat": negative,
        "quality": quality,
    }


RECORD = baseline.RECORD.with_name("kestrel_resize.json")
PROGRAMS = ("lark", "kestrel")
TRIALS = {"lark": trial.core.lark, "kestrel": trial}


def keys():
    for case in range(len(CASES)):
        for integer in (False, True):
            yield case, integer


def check_trace(trace, slots, integer, *, cold=False):
    require(set(trace) == {"owners", "locks", "votes", "display"})
    n = len(slots)
    for key in ("locks", "votes", "display"):
        require(len(trace[key]) == n)
    for frame in trace["display"]:
        digest(frame)
    for lock, vote in zip(trace["locks"], trace["votes"], strict=True):
        require(type(lock) is int and lock in (0, 1))
        if lock:
            require(type(vote) is int and vote in range(4))
        else:
            require(vote is None)
    owners = trace["owners"]
    require(all(type(x) is int for r in owners for x in r))
    sources = source_ids(owners, slots, integer)
    # A pending correction is never allowed to reach across a resize.
    # With no replies, the queue drains during the resize burst. After
    # the last change it takes seven frames before the first enqueue.
    if integer:
        if cold:
            bypass = range(0)
            current = (0, 3)
        else:
            bypass = range(12, 27)
            current = (0, 27)
        for i, (_, source, owner) in enumerate(owners):
            require((owner == 0) == (i in bypass))
            require((owner == source) == (i in current))
            if i:
                require(source >= owners[i - 1][1])
    start = 0 if cold else LAND
    lock_at = 10 + int(integer)
    require(trace["locks"][start:] == [0] * lock_at + [1] * (FRAMES - LAND - lock_at))
    require(all(j == 0 for j in trace["votes"][start + lock_at :]))
    if not cold:
        require(
            trace["locks"][:LAND]
            == [int(7 + int(integer) <= i < 12) for i in range(LAND)]
        )
    return sources


def finite(row, n, signed=None):
    require(type(row) is list and len(row) == n)
    for i, x in enumerate(row):
        require(type(x) is float and math.isfinite(x) and (i == signed or x >= 0))


def check(row, case, integer):
    require(
        set(row)
        == {
            "case",
            "integer",
            "source",
            "samples",
            "negative",
            "display",
            "cold",
            "repeat",
            "quality",
        }
    )
    require(
        type(row["case"]) is int and row["case"] == case and row["integer"] is integer
    )
    digest(row["source"])
    slots, _ = plan(case)
    for key in ("samples", "negative"):
        require(len(row[key]) == FRAMES)
        for pin in row[key]:
            digest(pin)
    for i, (a, b) in enumerate(zip(row["samples"], row["negative"], strict=True)):
        require((a == b) == (i >= LAND))
    warm, cold, changed = row["display"], row["cold"], row["repeat"]
    sources = check_trace(warm, slots, integer)
    independent = check_trace(cold, slots[LAND:], integer, cold=True)
    require(check_trace(changed, slots, integer) == sources)
    require(warm["owners"] == changed["owners"])
    require(warm["display"][0] != changed["display"][0])
    for name in ("locks", "votes", "display"):
        require(warm[name][LAND:] == changed[name][LAND:])
    for i, j in enumerate(independent):
        require(
            (warm["display"][i + LAND] == cold["display"][i])
            == (sources[i + LAND] == LAND + j)
        )
    check_quality(row["quality"], sources)
    return row


def check_quality(q, sources):
    require(set(q) == {"source", "metrics", "motion"} and q["source"] == sources)
    require(all(type(i) is int for i in q["source"]))
    require(len(q["metrics"]) == FRAMES and len(q["motion"]) == 2)
    for codes in q["metrics"]:
        finite(codes, 4, 2)
        # A claimed contrast and the fine RMS cannot be independent.
        require(abs(codes[2] - codes[3]) <= math.sqrt(codes[1] * codes[3]) + 1.0e-5)
        require(codes[3] > 0 and codes[0] <= 255.0**2 and codes[1] <= 510.0**2)
    for values, count in zip(q["motion"], (11, 8), strict=True):
        finite(values, count)
        require(max(values) <= 510.0**2)


def verify(obj):
    require(set(obj) == {"format", "programs", "shaders", "cases"})
    require(obj["format"] == "kestrel-resize-v1")
    require(set(obj["programs"]) == set(PROGRAMS))
    for pin in obj["programs"].values():
        digest(pin)
    require(len(set(obj["programs"].values())) == len(PROGRAMS))
    require(obj["shaders"] == {k: m.profile()["shaders"] for k, m in TRIALS.items()})
    require(len(obj["cases"]) == len(CASES) * 2)
    sources = {}
    observations = {}
    for i, ((case, integer), arms) in enumerate(zip(keys(), obj["cases"], strict=True)):
        require(set(arms) == set(PROGRAMS))
        for arm in PROGRAMS:
            r = check(arms[arm], case, integer)
            key = (r["source"], r["samples"], r["negative"])
            require(sources.setdefault(case, key) == key)
            ref = arms[PROGRAMS[0]]
            for part in ("repeat", "cold", "display"):
                for k in ("owners", "locks"):
                    require(r[part][k] == ref[part][k])
            for j, (frame, score) in enumerate(
                zip(r["display"]["display"], r["quality"]["metrics"], strict=True)
            ):
                require(ref["quality"]["metrics"][j][3] == score[3])
                require(observations.setdefault((i, j, frame), score) == score)
    require(len({r[0] for r in sources.values()}) == 1)
    require(len({tuple(r[1]) for r in sources.values()}) == len(CASES))
    return obj


def stats(row):
    q = row["quality"]
    image, fine, detail, energy = np.mean(q["metrics"][-12:], axis=0)
    # Match the pan tables. The saved samples are squared errors.
    return np.r_[np.sqrt([image, *map(np.mean, q["motion"]), fine]), detail / energy]


def report(obj):
    print("Last 12 displays by source owner. Percent change from Lark")
    print(
        "Height, direction, queue, image RMS, adjacent RMS, cycle RMS, fine RMS, contrast, pre-burst errors"
    )
    for (case, integer), arms in zip(keys(), obj["cases"], strict=True):
        size, sign = CASES[case]
        a, b = [stats(arms[x]) for x in PROGRAMS]
        wrong = [
            sum(v not in (None, 0) for v in arms[x]["display"]["votes"][:LAND])
            for x in PROGRAMS
        ]
        print(
            SIZES[size][1],
            "forward" if sign > 0 else "reverse",
            "no-replies" if integer else "GPU",
            *(f"{q:+.3f}" for q in 100 * (b / a - 1)),
            *wrong,
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bank", type=Path)
    parser.add_argument("--lark", type=Path)
    parser.add_argument("--kestrel", type=Path)
    parser.add_argument("--case", type=int, choices=range(len(CASES)))
    parser.add_argument(
        "--allow-rebuilt",
        action="store_true",
        help="match all observations if native host executable hashes differ",
    )
    args = parser.parse_args()
    obj = verify(json.loads(RECORD.read_bytes()))
    if args.bank:
        programs = {k: getattr(args, k) for k in PROGRAMS}
        if not all(programs.values()):
            parser.error("both live replay executables are required")
        for k, exe in programs.items():
            match = pan.digest(exe) == obj["programs"][k]
            print(k, "matching executable" if match else "rebuilt executable")
            require(match or args.allow_rebuilt)
        images = pan.load_validation(args.bank)
        for (case, integer), arms in zip(keys(), obj["cases"], strict=True):
            if args.case is not None and args.case != case:
                continue
            for k, exe in programs.items():
                actual = check(replay(images, exe, case, integer), case, integer)
                require(arms[k] == actual)
                print(
                    "Verified", case, "no-replies" if integer else "GPU", k, flush=True
                )
    elif args.lark or args.kestrel or args.case is not None or args.allow_rebuilt:
        parser.error("supply --bank to replay")
    report(obj)


if __name__ == "__main__":
    main()
