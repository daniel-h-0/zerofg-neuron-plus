"""Capture the pre-network training data, using Kestrel's ordinary phase and history."""

import argparse
import json
import tempfile
from pathlib import Path

import kestrel_probe as probe
import numpy as np
import recurrent_kestrel as kestrel

PROFILE = Path(__file__).with_suffix(".json")
BLOCKS = 12
REFERENCE = BLOCKS * 4
COUNT = REFERENCE + 40


def positions(step):
    d = np.asarray(step, dtype=float)
    if (
        d.shape != (2,)
        or not np.all(np.isfinite(d))
        or not np.all(d * 8 == np.rint(d * 8))
    ):
        raise ValueError("expected motion in eighths of a pixel")
    return np.maximum(0, np.arange(probe.pan.FRAMES) - probe.STATIC + 1)[:, None] * d


def extra():
    """Keep opposite directions together. Reserve sheet five for diagnostics."""
    rng = np.random.default_rng(827245)
    heights = (
        720,
        702,
        712,
        728,
        720,
        738,
        702,
        720,
        692,
        720,
        702,
        712,
        720,
        720,
        728,
        738,
        702,
        712,
        720,
        756,
    )
    first = ((9, -3), (-11, 5), (10, 5), (-10, -3))
    for i, h in enumerate(heights):
        sign = 1 if i % 2 == 0 else -1
        x = rng.integers(8, 12) * sign
        y = rng.integers(2, 7) * (-1 if i % 4 in (0, 3) else 1)
        if not (x % 2 or y % 2):
            x += sign
        if i % 5 == 3:
            x, y = y, x
        if i % 5 == 4:
            x, y = -y, x
        if i < len(first):
            x, y = first[i]
        for reverse in (1, -1):
            yield (
                (reverse * x / 8, reverse * y / 8),
                i % 3 == 1,
                (round(h * 2 / 9) * 8, h),
            )


PLAN = tuple(extra())


def sample(index):
    if type(index) is not int or index not in range(COUNT):
        raise ValueError("unknown training capture")
    if index < REFERENCE:
        group, sheet = divmod(index, 4)
        scale, j = divmod(group, 4)
        h = (702, 720, 738)[scale]
        step = (-1.25, 0.5) if j % 2 else (1.25, -0.5)
        return (sheet, step, j >= 2, "worker" if (sheet + j // 2) % 2 else "gpu"), (
            round(h * 16 / 9),
            h,
        )
    j = index - REFERENCE
    step, covered, size = PLAN[j]
    route = "worker" if (j // 2 + j // 4) % 2 else "gpu"
    return ((j // 2) % 5, step, covered, route), size


def inputs():
    core = kestrel.core
    files = kestrel.sources(kestrel.profile())
    src = files[core.FRAG]
    pos = src.index(core.ANCHOR) + len(core.ANCHOR)
    tail = "shown.x += response * arcGate * clamp(restored,-7./255.,7./255.);\n            }"
    block = src[pos : src.index(tail, pos) + len(tail)]
    if (
        not block.lstrip().startswith("if (response > 0.)")
        or block.count("shown.x +=") != 1
    ):
        raise ValueError("changed pre-network features")
    files[core.FRAG] = core.once(src, block, "")
    return files


def stage(output, tools):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    expected = json.loads(PROFILE.read_bytes())
    files = inputs()
    if kestrel.core.v.r.pins(files) != expected["source"]:
        raise ValueError("changed training source")
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        kestrel.core.lark.flint.beam.stage(trial, tools)
        probe.instrument(trial, files, oriented=True)
        folder = trial / "compositor"
        shaders = kestrel.core.v.compile_files("kestrel-sync", folder, tools, files)
        shaders["tally"] = kestrel.layout.compile_tally(folder, tools)
        if shaders != expected["shaders"]:
            raise ValueError("changed training shaders")
        trial.rename(output)


def collect(bank, program, worker, dest, indices):
    images = probe.finch.sk.load(bank)
    order = probe.training_tiles(images)
    if probe.order_digest(order) != probe.profile()["order"]:
        raise ValueError("training bank changed")
    program_hash = probe.pan.digest(program)
    worker_hash = probe.pan.digest(worker)
    dest.mkdir(parents=True, exist_ok=True)
    for i in indices:
        point, size = sample(i)
        path = dest / f"{i:02}.npz"
        if path.exists() or path.with_suffix(".json").exists():
            raise FileExistsError(path)
        data, meta = probe.capture(
            i,
            images,
            order,
            program,
            worker,
            sample=point,
            size=size,
            positions=positions,
        )
        meta.update(sample=point, size=size, program=program_hash, worker=worker_hash)
        with path.open("xb") as out:
            np.savez(out, **data)
        with path.with_suffix(".json").open("x") as out:
            json.dump(meta, out, allow_nan=False)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="cmd", required=True)
    build = sub.add_parser("stage")
    build.add_argument("dest", type=Path)
    build.add_argument("--tools", required=True, type=Path)
    cap = sub.add_parser("capture")
    for name in ("bank", "program", "worker", "dest"):
        cap.add_argument(name, type=Path)
    cap.add_argument("--index", type=int, choices=range(COUNT), action="append")
    opt = ap.parse_args()
    if opt.cmd == "stage":
        stage(opt.dest, opt.tools)
    else:
        collect(opt.bank, opt.program, opt.worker, opt.dest, opt.index or range(COUNT))
