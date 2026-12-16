"""Score the checked 720p camera record and rendered frames on the same turn.

These are constant angular velocity rotations with known focal lengths.
The renderer receives only the two RGBA endpoints. The scorer can see
the camera, the hidden image and which endpoint sees each surface.
"""
import argparse
import csv
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import numpy as np

if __package__:
    from . import pair, turns
else:
    import pair
    import turns

SUITES = {"grid": 528, "random": 396}
FIELDS = (35, 58, 85, 105, 128, 141, 156, 162, 167, 170, 172)
SHIFTS = (0., .025, .06, .12, .25, .5, .9, 1.6, 3.2, 6.4, 12.8, 19.2)


def sample(fixture, suite, index):
    """Draw one case without depending on which other cases ran."""
    if suite not in SUITES or not 0 <= index < SUITES[suite]:
        raise ValueError("unknown rotation")
    grid = suite == "grid"
    rng = np.random.default_rng(index + (1207127 if grid else 787786))
    if grid:
        fov = FIELDS[index % len(FIELDS)]
    else:
        fov = rng.uniform(35, 144) if index % 3 else rng.uniform(144, 172)
    focal = (pair.W / 2) / math.tan(math.radians(.5*fov))
    shift = SHIFTS[index // len(FIELDS) % len(SHIFTS)] * rng.uniform(.84, 1.16)
    roll = rng.uniform(4, 33) if grid else rng.uniform(1, 32)
    direction = rng.uniform(-180, 180)
    steps = [(0., 0., 0.)] * 6
    steps[3] = (shift, direction, roll if index % 2 else -roll)
    path = fixture.CameraPath(focal, steps)
    base = fixture.step_matrix(rng.uniform(-.4, .4), rng.uniform(-180, 180), rng.uniform(-40, 40))
    path.views = [base @ rotation for rotation in path.views]
    return fov, path, index % 3 != 1


def fraction(rotation, t):
    """Rotate through t of the shortest arc around the same 3D axis."""
    cosine = float((np.trace(rotation)-1)/2)
    angle = math.acos(max(-1., min(1., cosine)))
    if not math.isfinite(cosine) or not 0 <= t <= 1 or angle >= math.pi-1e-6:
        raise ValueError("invalid or ambiguous rotation")
    if angle < 1e-8:
        return np.eye(3)
    axis = (rotation-rotation.T) / (2*math.sin(angle))
    return np.eye(3) + math.sin(t*angle)*axis + (1-math.cos(t*angle))*(axis @ axis)


def inside(rotation, focal, width, height):
    """Project pixel centers of the hidden view back to one real frame."""
    x = np.arange(width)+.5-width/2
    y = np.arange(height)[:, None]+.5-height/2
    u, v, w = (a*x + b*y + c*focal for a, b, c in rotation)
    return (w > 0) & (abs(u)*focal < w*width/2) & (abs(v)*focal < w*height/2)


def draw(fixture, path, cables, pose):
    return fixture.image(path.focal, 0, cables, pose=pose.astype("f"))


def rgba(gray):
    frame = np.empty((*gray.shape, 4), np.uint8)
    frame[:, :, :3] = gray[:, :, None]
    frame[:, :, 3] = 255
    return frame.tobytes()


def metrics(image, reference, count):
    error = np.abs(image[:, :, :3].astype(np.int16)-reference[:, :, None])
    result = [float(error.mean()), int((error.max(axis=-1) >= 64).sum())]
    width = image.shape[1]//8
    result.append(float((error[:, :width].mean()+error[:, -width:].mean())*.5))
    for n in (2, 1, 0):
        mask = count == n
        result += [int(mask.sum()), int(error[mask].sum())]
    return result


def generate(tool, work, mode, factor, ids):
    """Ask the profiler for pixels only after its record and schedule checks."""
    src, key, dest, output = (work / n for n in ("endpoints", "ids", "record", "generated"))
    for p in (key, dest, output):
        p.unlink(missing_ok=True)
    subprocess.run([tool, src, key, dest, str(factor), str(mode), "2", output],
                   stdout=subprocess.DEVNULL, check=True)
    if key.read_bytes() != struct.pack("<2I", *ids):
        raise ValueError("producer read different endpoints")
    record = dest.read_bytes()
    pair.validate(record, ids)
    pixels = output.read_bytes()
    if len(pixels) != (factor-1)*pair.H*pair.W*4:
        raise ValueError("short or trailing output")
    return record, np.frombuffer(pixels, np.uint8).reshape(factor-1, pair.H, pair.W, 4)


HEADER = ("suite case fov shift heading roll wires sha_a sha_b mode factor phase "
          "flags sites median p95 over4 record_sha reference generated mae severe edge "
          "both both_abs one one_abs neither neither_abs").split()


def score(fixture, tool, work, stream, suite, indices, modes, factor=None):
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow(HEADER)
    for index in indices:
        fov, path, cables = sample(fixture, suite, index)
        k = factor or 2 + (index//3) % 3
        a, b = (rgba(draw(fixture, path, cables, path.views[i])) for i in (3, 4))
        ids = pair.checksum(a), pair.checksum(b)
        (work/"endpoints").write_bytes(a+b)
        base = [suite, index, fov, *path.steps[3], int(cables), pair.sha(a), pair.sha(b)]
        expected, visible = fixture.expected_motion(path, 0, pair=3)
        frames = {mode: generate(tool, work, mode, k, ids) for mode in modes}
        for phase in range(1, k):
            turn = fraction(path.rotations[3], phase/k)
            ref = draw(fixture, path, cables, path.views[3] @ turn)
            first = inside(turn, path.focal, pair.W, pair.H)
            last = inside(path.rotations[3].T @ turn, path.focal, pair.W, pair.H)
            count = first.astype(np.uint8)+last
            for mode, (record, images) in frames.items():
                image = images[phase-1]
                camera = turns.measure(record, ids, expected, visible)
                writer.writerow([*base, mode, k, phase, *camera, pair.sha(record), pair.sha(ref),
                                 pair.sha(image), *metrics(image, ref, count)])
        if index % 16 == 0:
            stream.flush()
            print(suite, index, flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("tool", type=Path, help="host profile.cpp binary")
    p.add_argument("out", type=Path, help="new CSV")
    p.add_argument("--suite", choices=SUITES, required=True)
    p.add_argument("--case", type=int, nargs="+", help="zero-based indices, default entire suite")
    p.add_argument("--modes", type=int, nargs="+", default=(66, 67))
    p.add_argument("--factor", type=int, choices=(2, 3, 4), help="default rotates among factors")
    args = p.parse_args()
    indices = args.case or range(SUITES[args.suite])
    if len(set(indices)) != len(indices) or min(indices) < 0 or max(indices) >= SUITES[args.suite]:
        p.error("invalid or repeated case")
    if len(set(args.modes)) != len(args.modes) or min(args.modes) < 61:
        p.error("use distinct modes starting at 61")
    sibling = Path(__file__).resolve().parents[5] / "ZeroSR"
    root = Path(os.environ.get("ZEROSR", sibling)).resolve()
    fixture = root / "tools" / "diagnostics" / "stack_check.py"
    if not fixture.is_file():
        p.error("set ZEROSR to a ZeroSR checkout with tools/diagnostics/stack_check.py")
    sys.path.insert(0, str(fixture.parent))
    import stack_check
    with tempfile.TemporaryDirectory() as tmp, args.out.open("x", newline="") as out:
        score(stack_check, args.tool.resolve(), Path(tmp), out, args.suite, indices, args.modes, args.factor)


if __name__ == "__main__":
    main()
