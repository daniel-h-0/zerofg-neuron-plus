"""Score the pictures *during* Vulkan swapchain changes on a simulated clock.

Use LIVE_REPLAY=1 on the host. Each run gets the exact same 64-frame camera
path and output reference. Only the layer's decision to centre a sample or
apply the current RGSS offset differs. --base removes the correction to test
the spatial fallback. It does not simulate a worker or a delayed display.
"""

import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from types import SimpleNamespace

import qualify
import settling
from readback import rotation
from sr_reference import checked, planes
from trajectories import RGSS

SCENES = {
    "town_turn": (45181, 60),
    "forest_pan": (45311, 120),
    "mix_stopgo": (45497, 32),
    "scrub_walk": (45659, 45),
}
FRAMES = 64
PIXELS = 1920 * 1080
METRICS = ("err", "flick2", "detail")


def schedule(hold):
    """Warm for 16 frames, change size for 24, recover at a fixed size for 24."""
    if hold not in range(8):
        raise ValueError("hold must be 0 (isolated resize) or 1 to 7")
    if not hold:
        return [0] * 40 + [1] * 24
    if hold <= 4:
        slots = ([2, 3, 4, 1, 2, 3, 4, 0] * 3)[: 24 // hold]
        slots[-1] = 0
    else:
        # For a five- or seven-frame stay the final interval is shorter.
        # Always change again at frame 40.
        slots = [2, 3, 4, 0, 3]
    burst = [s for s in slots for _ in range(hold)][:24]
    return [0] * 16 + burst + [1] * 24


def offsets(slots, center):
    """Independent model of center_after_resize in the layer's present hook."""
    start = wait = 0
    for i, slot in enumerate(slots):
        if center and i and slot != slots[i - 1]:
            stay = i - start
            wait = 1 if not wait or stay >= 8 else max(wait, stay)
            start = i
        yield (0, 0) if i - start < wait else tuple(RGSS[i % 4])


def render(renderer, scene, src, fps=None):
    seed, default_fps = SCENES[scene]
    if fps is None:
        fps = default_fps
    args = SimpleNamespace(render=renderer, seeds={scene: seed})
    work = src / "render"
    tex = work / "tex"
    tex.mkdir(parents=True)
    qualify.run(
        [
            sys.executable,
            "-c",
            qualify.pairs.PATCH,
            str(seed),
            qualify.pairs.TEXTURES,
            tex,
        ],
        work,
    )
    qualify.render(args, scene, (1280, 720), work, truth=True, frames=FRAMES, fps=fps)
    # The renderer creates empty reference files even on input-only runs.
    for name in planes(work, FRAMES * PIXELS):
        (work / name).rename(src / name)
    for w, h in sorted(set().union(*settling.SIZES.values())):
        for shifted in (0, 1):
            qualify.render(
                args, scene, (w, h), work, frames=FRAMES, jitter=shifted, fps=fps
            )
            raw = work / "in.rgba"
            if raw.stat().st_size != w * h * 4 * FRAMES:
                raise ValueError(f"incomplete source at {w}x{h}")
            raw.rename(src / f"{w}x{h}-{shifted}")


def assemble(src, dest, shapes, slots, shifts):
    """Populate only the selected pages in the indexed replay bank."""
    sizes = [4 * w * h for w, h in shapes]
    with (
        (dest / "in.rgba").open("wb") as output,
        (dest / "labels.txt").open("w") as labels,
    ):
        output.truncate(FRAMES * sum(sizes))
        for i, (slot, (x, y)) in enumerate(zip(slots, shifts, strict=True)):
            w, h = shapes[slot]
            n = sizes[slot]
            with (src / f"{w}x{h}-{int(bool(x or y))}").open("rb") as source:
                source.seek(i * n)
                pixels = source.read(n)
            if len(pixels) != n:
                raise ValueError(f"short frame at {i}")
            output.seek(FRAMES * sum(sizes[:slot]) + i * n)
            output.write(pixels)
            print(i, slot, x, y, file=labels)


def locks(trace, slots, shifts, settled=52):
    """Reject a wrong label or any stale history on a centred or resized frame."""
    prior = 0
    decisions = []
    for i, (line, slot, shift) in enumerate(
        zip(trace.splitlines(), slots, shifts, strict=True)
    ):
        row = line.split()
        if len(row) not in (5, 8) or tuple(map(int, row[:2])) != (i, i % 4):
            raise ValueError(f"bad label at {i}")
        count = int(row[3])
        if count - prior not in (0, 1):
            raise ValueError(f"bad lock counter at {i}")
        if count != prior and (
            not i or slot != slots[i - 1] or not any(shift) or rotation(row) != 0
        ):
            raise ValueError(f"stale history or wrong phase at {i}")
        decisions.append(count - prior)
        prior = count
    if not all(decisions[settled:]):
        raise ValueError("temporal lock did not recover")
    return decisions


def measure(args, src, shapes, slots, center, settled=52):
    shifts = list(offsets(slots, center))
    env = {
        k: v
        for k, v in os.environ.items()
        if k not in ("PACE", "ZWORKER", "ZIMPORT", "ZOVERLAP", "ZLAST")
    }
    env.update(
        ZINDEX="1", ZCYCLE=str(FRAMES), ZSIZES=",".join(f"{w}x{h}" for w, h in shapes)
    )
    with tempfile.TemporaryDirectory() as scratch:
        folder = Path(scratch)
        assemble(src, folder, shapes, slots, shifts)
        output = folder / "out.rgba"
        cmd = [
            args.chain,
            "in.rgba",
            "labels.txt",
            output,
            "size=1365x767",
            "out=1920x1080",
            "grid=any",
            "temporal=1",
            "sharp=0.20",
            "ms=16",
            f"grid_strength={int(not args.base)}",
        ]
        run = subprocess.run(
            cmd, cwd=folder, env=env, text=True, capture_output=True, check=False
        )
        if (
            run.returncode
            or f"Grid dispatches or matched responses: {FRAMES}"
            not in run.stderr.splitlines()
            or "VUID-" in run.stderr
            or "Validation Error" in run.stderr
            or output.stat().st_size != FRAMES * PIXELS * 4
        ):
            raise ValueError(f"incomplete or invalid live replay: {run.stderr[-800:]}")
        trace = locks(run.stdout, slots, shifts, settled)
        with output.open("rb") as stream:
            stream.seek(settled * PIXELS * 4)
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        scores = {}
        # Score backwards so the same buffer can be shortened at each cut.
        # Keep the preceding frame for the motion error at the boundary.
        windows = (("settled", settled, FRAMES), ("recovery", 40, settled), ("burst", 16, 40))
        for name, first, end in windows:
            os.truncate(output, end * PIXELS * 4)
            report = qualify.run(
                [args.score, src, output, f"first={first}", "size=1920x1080"], folder
            )
            values = checked(planes(src), json.loads(report.stdout))["all"]
            if values["share"] != (end - first) * PIXELS:
                raise ValueError(f"incomplete score in {name}")
            scores[name] = [values[k] for k in METRICS]
        return trace, digest, scores


def scene_scores(args, scene):
    with tempfile.TemporaryDirectory() as temp:
        src = Path(temp)
        render(args.render, scene, src)
        rows = []
        for name, shapes in settling.SIZES.items():
            for hold in args.holds:
                slots = schedule(hold)
                # Keep the original 12-frame tail for the shorter cases.
                # Longer bursts can delay fresh history by another cycle.
                settled = 56 if hold > 4 else 52
                before = measure(args, src, shapes, slots, False, settled)
                after = measure(args, src, shapes, slots, True, settled)
                if before[0] != after[0]:
                    raise ValueError(f"lock changed in {scene} {name} {hold}")
                rows.append(
                    {
                        "scene": scene,
                        "sequence": name,
                        "hold": hold,
                        "settled_first": settled,
                        "locked": sum(after[0]),
                        "settled_sha256": [before[1], after[1]],
                        "always": before[2],
                        "adaptive": after[2],
                    }
                )
        return rows


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for tool in ("chain", "render", "score"):
        p.add_argument(tool, type=Path)
    p.add_argument("--jobs", type=int, default=1)
    p.add_argument("--base", action="store_true")
    p.add_argument("--scenes", nargs="+", choices=SCENES, default=list(SCENES))
    p.add_argument(
        "--holds", nargs="+", type=int, choices=range(8), default=list(range(8))
    )
    args = p.parse_args()
    tools = {}
    for name in ("chain", "render", "score"):
        path = getattr(args, name).resolve()
        setattr(args, name, path)
        tools[name] = hashlib.sha256(path.read_bytes()).hexdigest()
    with ThreadPoolExecutor(args.jobs) as pool:
        rows = [
            r
            for scene in pool.map(lambda scene: scene_scores(args, scene), args.scenes)
            for r in scene
        ]
    print(
        json.dumps(
            {"metrics": METRICS, "binaries": tools, "base": args.base, "rows": rows},
            allow_nan=False,
        )
    )


if __name__ == "__main__":
    main()
