"""Extra motion and rapid-loss controls for Tide. Uses only local inputs."""

import hashlib
import tempfile
from pathlib import Path

import coast_control as control
import recurrent_resume as resume

skip = control.skip
sub = control.sub
pan = control.pan
COUNT = 32
# Reuse two other validation mosaics for signed diagonals. Treat these
# observations separately from the original six and the paired reversal.
PANS = ((2, (1.25, -0.5)), (5, (1.0, -0.75)))


def schedule(i):
    if i not in range(COUNT):
        raise ValueError("unknown rapid replay")
    event, (info, offsets, start, _) = resume.schedule((i % 16) * 4 + 3)
    info["ids"] = skip.tile_order()[252 + i].tolist()
    if i >= 16:
        event = "close"
        offsets = list(range(32))
        for t, extra in enumerate((2, 0, 1, 1, 0, 2, 0), start):
            for j in range(t, len(offsets)):
                offsets[j] += extra
    return event, (info, offsets, start, skip.positions(offsets, info["step"]))


def scene(i):
    if i not in range(len(PANS) * 2):
        raise ValueError("unknown diagonal")
    sheet, velocity = PANS[i // 2]
    return sheet, [-v if i % 2 else v for v in velocity]


def replay(imgs, worker, programs, i):
    index, step = scene(i)
    sheet = pan.source(imgs, index)
    motion = sub.positions(step)
    xy = motion[pan.STATIC :]
    target = sub.reference(sheet, xy)
    results = {}
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        inputs = pan.paint(
            sheet, index, 3, False, True, root, worker, trajectory=motion
        )
        for label, exe in programs.items():
            out = root / "output"
            out.unlink(missing_ok=True)
            phase = pan.run(exe, root, 3, True, "worker")
            results[label + "_worker"] = {
                "phase": phase,
                "metrics": sub.score(out, target, xy),
                "picture": pan.digest(out),
            }
    return {
        "case": [index, False],
        "step": step,
        "source": hashlib.sha256(sheet).hexdigest(),
        "inputs": inputs,
        "truth": hashlib.sha256(target.tobytes()).hexdigest(),
        "results": results,
    }
