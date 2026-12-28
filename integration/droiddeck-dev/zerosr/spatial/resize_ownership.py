"""Check source ownership while every new size lasts one to seven draws.

Requires a LIVE_REPLAY host chain, with no worker or timers. Each frame
is compared against the image requested by the camera at that instant.
The first draw primes the program. Hold time is in draws. Render spacing
rounds to the nearest millisecond on the simulated clock.
"""

import argparse
import hashlib
import json
import os
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import resize_quality as bench
from sr_reference import checked, planes
from settling import SIZES

FPS = {"town_turn": 24, "forest_pan": 30, "mix_stopgo": 60, "scrub_walk": 120}
ARMS = ("plain", "npu", "gpu", "temporal")
FIELDS = ("err", "flick2", "detail")
FIRST = 1


def schedule(hold):
    if hold not in range(1, 8):
        raise ValueError("a short stay lasts one to seven draws")
    return [0] + [(1, 4, 3, 2, 0)[(i // hold) % 5] for i in range(bench.FRAMES - 1)]


def age(trace, log, slots, shapes, gpu):
    """Read the compositor's own current and displayed source tickets."""
    outputs = [line.split() for line in trace.splitlines()]
    states = [line.split() for line in log.splitlines() if line.startswith("owner ")]
    dims = [line.split() for line in log.splitlines() if line.startswith("record ")]
    counts = [
        line
        for line in log.splitlines()
        if line.startswith("Grid dispatches or matched responses:")
    ]
    if counts != [f"Grid dispatches or matched responses: {len(slots) if gpu else 0}"]:
        raise ValueError("wrong correction count")
    if len(states) != (0 if gpu else len(slots)):
        raise ValueError("missing source tickets")
    delays = []
    for i, (row, slot, dim) in enumerate(zip(outputs, slots, dims, strict=True)):
        if len(row) != 5 or (int(row[0]), int(row[1]), int(row[3])) != (i, i % 4, 0):
            raise ValueError("unexpected display or lock")
        if tuple(map(int, dim[1:4])) != (i, *shapes[slot]):
            raise ValueError("wrong source size")
        delay = 0
        if not gpu:
            draw, current, shown = map(int, states[i][1:])
            delay = current - shown if shown else 0
            if (
                draw != i
                or delay not in (0, 1)
                or (delay and (not i or slot != slots[i - 1]))
            ):
                raise ValueError("invalid display source")
        delays.append(delay)
    return delays


def digest(file):
    with file.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def run(args, scene, src, name, hold, arm):
    shapes = SIZES[name]
    slots = schedule(hold)
    temporal, gpu = arm == "temporal", arm == "gpu"
    shifts = list(bench.offsets(slots, True)) if temporal else [(0, 0)] * bench.FRAMES
    env = {
        k: v
        for k, v in os.environ.items()
        if k not in ("PACE", "ZWORKER", "ZIMPORT", "ZOVERLAP", "ZLAST")
    }
    env.update(
        ZINDEX="1",
        ZCYCLE=str(bench.FRAMES),
        ZSIZES=",".join(f"{w}x{h}" for w, h in shapes),
    )
    ms = round(1000 / FPS[scene])
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        bench.assemble(src, d, shapes, slots, shifts)
        output = d / "out.rgba"
        proc = subprocess.run(
            [
                args.chain,
                "in.rgba",
                "labels.txt",
                output,
                "size=1365x767",
                "out=1920x1080",
                "grid=any" if gpu else "grid=npu",
                "npu_knots=1",
                "npu_sync=0",
                f"temporal={int(temporal)}",
                "tsr=1",
                f"grid_strength={int(arm != 'plain')}",
                "sharp=0.20" if temporal else "sharp=0",
                f"ms={ms}",
            ],
            cwd=d,
            env=env,
            capture_output=True,
            text=True,
            check=False,
        )
        if (
            proc.returncode
            or "VUID-" in proc.stderr
            or "Validation Error" in proc.stderr
            or output.stat().st_size != bench.FRAMES * bench.PIXELS * 4
        ):
            raise ValueError(
                f"failed Vulkan run {arm} {scene} {hold}: {proc.stderr[-1000:]}"
            )
        delays = age(proc.stdout, proc.stderr, slots, shapes, gpu)
        if not args.observe and any(delays):
            raise ValueError(
                f"unexpected delay at {scene} {name} {hold} {arm} frame {delays.index(1)}"
            )
        result = bench.qualify.run(
            [args.score, src, output, f"first={FIRST}", "size=1920x1080"], d
        )
        scores = checked(planes(src), json.loads(result.stdout))["all"]
        if scores["share"] != (bench.FRAMES - FIRST) * bench.PIXELS:
            raise ValueError("wrong number of scored pixels")
        return {
            "delays": "".join(map(str, delays)),
            "values": [scores[k] for k in FIELDS],
            "output": digest(output),
        }


def one(args, scene):
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp)
        bench.render(args.render, scene, src, fps=FPS[scene])
        hashes = {v.name: digest(v) for v in sorted(src.iterdir()) if v.is_file()}
        cases = []
        for name in SIZES:
            for hold in args.holds:
                tests = {
                    arm: run(args, scene, src, name, hold, arm) for arm in args.arms
                }
                cases.append({"sizes": name, "hold": hold, "tests": tests})
        return {"scene": scene, "fps": FPS[scene], "sources": hashes, "cases": cases}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for tool in ("chain", "render", "score"):
        p.add_argument(tool, type=Path)
    p.add_argument("--jobs", type=int, default=1)
    p.add_argument(
        "--observe",
        action="store_true",
        help="collect a pre-fix trace without requiring zero delay",
    )
    p.add_argument("--scenes", nargs="+", choices=FPS, default=list(FPS))
    p.add_argument(
        "--holds", nargs="+", type=int, choices=range(1, 8), default=list(range(1, 8))
    )
    p.add_argument("--arms", nargs="+", choices=ARMS, default=list(ARMS))
    a = p.parse_args()
    binaries = {}
    for tool in ("chain", "render", "score"):
        path = getattr(a, tool).resolve()
        setattr(a, tool, path)
        binaries[tool] = digest(path)
    with ThreadPoolExecutor(a.jobs) as pool:
        rows = list(pool.map(lambda scene: one(a, scene), a.scenes))
    print(
        json.dumps(
            {"binaries": binaries, "fields": FIELDS, "first": FIRST, "rows": rows},
            allow_nan=False,
            separators=(",", ":"),
        )
    )


if __name__ == "__main__":
    main()
