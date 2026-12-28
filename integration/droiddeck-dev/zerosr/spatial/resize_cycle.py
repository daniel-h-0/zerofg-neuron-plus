"""Exercise four-phase reconstruction while one camera changes render sizes."""

import argparse
import json
import shutil
import sys
import tempfile
from itertools import chain
from pathlib import Path
from types import SimpleNamespace

import cadence
import qualify
import settling
from readback import records, rotation
from trajectories import RGSS

FRAMES = 24
SCENE = "town_turn"


def write_labels(directory):
    for fps in settling.RATES:
        for hold in settling.HOLDS:
            suffix = "" if hold == 1 else f"x{hold}"
            with (directory / f"labels{fps}{suffix}").open("x") as stream:
                for i, slot in enumerate(chain.from_iterable(settling.schedule(fps, hold))):
                    print(i, slot, *RGSS[i % 4], file=stream)


def prepare(directory, renderer):
    """Each source block contains the same registered turn at its own resolution."""
    directory.mkdir(parents=True, exist_ok=False)
    seed = qualify.VALIDATION[SCENE]
    args = SimpleNamespace(render=renderer.resolve(), seeds={SCENE: seed})
    with tempfile.TemporaryDirectory() as work:
        folder = Path(work)
        texture = folder / "tex"
        texture.mkdir()
        qualify.run([sys.executable, "-c", qualify.pairs.PATCH, str(seed),
                     qualify.pairs.TEXTURES, texture], folder)
        for name, shapes in settling.SIZES.items():
            with (directory / name).open("xb") as out:
                for w, h in shapes:
                    qualify.render(args, SCENE, (w, h), folder, frames=FRAMES, jitter=True)
                    data = folder / "in.rgba"
                    if data.stat().st_size != w * h * FRAMES * 4:
                        raise ValueError(f"wrong source length at {w}x{h}")
                    with data.open("rb") as src:
                        shutil.copyfileobj(src, out)
    write_labels(directory)


class Turn(cadence.Trace):
    """The frame number fixes the phase. The extent determines the size slot."""

    def __init__(self, out, err, sizes, count):
        self.count = count
        self.intervals(err)
        rows = [row.split() for row in out.splitlines()]
        if len(rows) != count:
            raise ValueError("incomplete frame trace")
        self.active, self.gpu, self.draws, self.clocks, self.slots = [], [], [], [], []
        prior = 0
        for i, (row, rate, geometry) in enumerate(zip(
                rows, records(err, "rate", 4, count), records(err, "record", 4, count), strict=True)):
            if len(row) not in (5, 8) or int(row[0]) != i or int(row[1]) != i % 4:
                raise ValueError(f"wrong source or phase at {i}")
            locked, gpu = int(row[3]), int(row[4])
            if locked != rate[2] or locked - prior not in (0, 1) or gpu <= 0:
                raise ValueError(f"invalid lock count or GPU time at {i}")
            slot = sizes.index(tuple(geometry[1:3]))
            if locked > prior:
                if not i or slot != self.slots[-1]:
                    raise ValueError(f"stale history at {i}")
                if rotation(row) != 0:
                    raise ValueError(f"incorrect rotation at {i}")
            self.slots.append(slot)
            self.active.append(locked > prior)
            self.gpu.append(gpu)
            self.draws.append(rate[3])
            self.clocks.append(rate[1])
            prior = locked


def score(out, err, sequence, fps, *, npu, hold=1):
    trace = Turn(out, err, settling.SIZES[sequence], sum(map(len, settling.schedule(fps, hold))))
    return settling.summarize(trace, err, sequence, fps, npu, temporal=True, hold=hold)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    cmd = p.add_subparsers(dest="action", required=True)
    write = cmd.add_parser("prepare")
    write.add_argument("directory", type=Path)
    write.add_argument("renderer", type=Path)
    read = cmd.add_parser("score")
    read.add_argument("stdout", type=Path)
    read.add_argument("stderr", type=Path)
    read.add_argument("sequence", choices=settling.SIZES)
    read.add_argument("fps", choices=settling.RATES, type=int)
    read.add_argument("route", choices=("gpu", "npu"))
    read.add_argument("--hold", choices=settling.HOLDS, type=int, default=1)
    a = p.parse_args()
    if a.action == "prepare":
        prepare(a.directory, a.renderer)
    else:
        print(json.dumps(score(a.stdout.read_text(), a.stderr.read_text(), a.sequence,
                               a.fps, npu=a.route == "npu", hold=a.hold), indent=2))
