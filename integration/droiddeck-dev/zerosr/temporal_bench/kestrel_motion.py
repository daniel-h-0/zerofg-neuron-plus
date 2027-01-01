"""Matched forward and reverse stress tests between the quarter-pixel pans.

The first four trajectories are for development. Keep the last twelve for
a single run on the frozen trial. These remap the known validation crops
and hold out velocities and arrangements, not source content. Both routes
use the same footage. Every trajectory repeats its subpixel position after
eight arrivals and uses the same clock then, so no fractional resampling
is needed to measure repeat error.
"""

import hashlib
import tempfile
from pathlib import Path

import numpy as np

import glide_results as glide
import natural_motion as pan
import recurrent_subpixel as sub
from recurrent_checks import digest, require

# Input width, height, horizontal and vertical steps in eighths of a pixel.
VELOCITIES = (
    (1280, 720, 9, -3),
    (1248, 702, 11, 5),
    (1312, 738, 3, -11),
    (1280, 720, 8, -7),
    (1280, 720, 11, -4),
    (1280, 720, 10, 3),
    (1280, 720, 5, 9),
    (1280, 720, 1, -11),
    (1248, 702, 10, -5),
    (1248, 702, 3, 9),
    (1312, 738, 9, 6),
    (1312, 738, 11, -1),
    (1232, 692, 11, 4),
    (1264, 712, 5, -10),
    (1296, 728, 9, -5),
    (1344, 756, 11, 3),
)
DEVELOPMENT = range(16)
CHALLENGE = range(16, 64)


def plan(index):
    if type(index) is not int or not 0 <= index < 4 * len(VELOCITIES):
        raise ValueError("invalid eighth-pixel control")
    motion, mode = divmod(index, 4)
    w, h, x, y = VELOCITIES[motion]
    unit = -0.125 if mode % 2 else 0.125
    return [w, h], [unit * x, unit * y], mode >= 2


def order(index):
    plan(index)
    # Partition each shuffled set into disjoint sheets before reshuffling.
    group, sheet = divmod(index // 4, pan.SHEETS)
    n = pan.ROWS * pan.COLS
    return (
        np.random.default_rng(2612311209 + group)
        .permutation(n * pan.SHEETS)
        .reshape(pan.SHEETS, n)[sheet]
    )


def build(bank, index, destination, worker):
    size, step, covered = plan(index)
    tiles = order(index)
    # Source receives nine sheets. Only the selected sheet is sampled.
    layout = np.broadcast_to(bank[tiles], (pan.SHEETS, len(tiles), *bank.shape[1:]))
    sheet = pan.source(layout.reshape(bank.shape), 0)
    xy = np.maximum(0, np.arange(pan.FRAMES) - pan.STATIC + 1)[:, None] * step
    inputs = pan.paint(
        sheet,
        0,
        3,
        covered,
        True,
        destination,
        worker,
        input_size=size,
        trajectory=xy,
        area=covered,
    )
    xy = xy[pan.STATIC :]
    return inputs, sub.reference(sheet, xy), xy


def score(path, target, xy):
    if xy.shape != (12, 2) or not np.array_equal(xy[8:] % 1, xy[:-8] % 1):
        raise ValueError("unaligned eight-arrival comparison")
    out = np.memmap(path, "u1", "r", shape=(pan.FRAMES, *reversed(pan.OUTPUT), 4))
    y = np.stack(
        [
            sub.tiles(
                frame[..., :3].astype("f4") @ np.array([0.25, 0.5, 0.25], "f4"), off
            )
            for frame, off in zip(
                out[pan.STATIC :], np.floor(xy).astype(int), strict=True
            )
        ]
    )
    err = y - target
    detail = pan.fine(target)

    def mean(z):
        return z.mean(tuple(range(1, z.ndim)), dtype="f8").tolist()

    return [
        mean(pan.interior(delta) ** 2)
        for delta in (err, sub.adjacent(err, xy), err[8:] - err[:-8])
    ] + [mean(pan.fine(err) ** 2), mean(detail * pan.fine(y)), mean(detail**2)]


def replay(bank, worker, programs, index):
    """Run a matched panel. Retain every observation and hash the complete replay."""
    size, step, covered = plan(index)
    results = {}
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        inputs, target, xy = build(bank, index, path, worker)
        (path / "luma").unlink()
        output = path / "output"
        for name, (exe, route) in programs.items():
            output.unlink(missing_ok=True)
            phase = pan.run(exe, path, 3, True, route, input_size=size)
            results[name] = {
                "phase": phase,
                "picture": pan.digest(output),
                "metrics": score(output, target, xy),
            }
    return {
        "index": index,
        "size": size,
        "step": step,
        "covered": covered,
        "inputs": inputs,
        "truth": hashlib.sha256(target.tobytes()).hexdigest(),
        "results": results,
    }


def verify(rows, arms):
    """Check a whole trajectory at a time, both directions and both footprints."""
    require(len(rows) == 4)
    first = rows[0]["index"]
    require(first % 4 == 0)
    labels = rows[0]["inputs"]["labels"]
    sources = set()
    targets = {}
    for offset, row in enumerate(rows):
        require(
            set(row)
            == {"index", "size", "step", "covered", "inputs", "truth", "results"}
        )
        index = row["index"]
        require(index == first + offset)
        size, step, covered = plan(index)
        require((size, step) == (row["size"], row["step"]))
        require(covered is row["covered"])
        glide.check_votes(row, arms)
        digest(row["truth"])
        require(row["inputs"]["labels"] == labels)
        source = row["inputs"]["input"]
        require(source not in sources)
        sources.add(source)
        scores = {}
        votes = {}
        for name, value in row["results"].items():
            require(set(value) == {"phase", "picture", "metrics"})
            # The two correction routes share the clock, even on a wrong guess.
            base = name.rsplit("_", 1)[0]
            require(votes.setdefault(base, value["phase"]) == value["phase"])
            m = value["metrics"]
            require(scores.setdefault(value["picture"], m) == m)
            require(len(m) == 6)
            for j, n in enumerate((12, 11, 4, 12, 12, 12)):
                glide.vector(m[j], n, signed=j == 4)
            require(min(m[5]) > 0)
            ref = row["truth"], m[5]
            require(targets.setdefault(offset % 2, ref) == ref)
    require(len({t[0] for t in targets.values()}) == 2)
