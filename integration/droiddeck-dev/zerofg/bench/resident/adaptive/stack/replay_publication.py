"""Replay early mode-70 records through the real ZeroSR Vulkan temporal consumers."""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import numpy as np

LAB = Path(__file__).resolve().parents[5] / "ideas/neural_upscale"
sys.path.insert(0, str(LAB / "vulkan"))
from verify import roll_frames

PROFILES = {"lines4": "lines4-bridge", "lines": "lines-checked"}


def scene(height):
    """Sample a pitched camera and moving sign on both grids, then cut."""
    width = height * 16 // 9
    y, x = np.ogrid[:height, :width]
    x = (x.astype("f") + .5) * (720 / height) - 640
    y = (y.astype("f") + .5) * (720 / height) - 360
    frames = np.empty((10, height, width, 4), dtype="u1")
    masks = []
    for i, frame in enumerate(frames):
        angle = (i % 5 - 2) * .014
        sn, cs = np.sin(angle), np.cos(angle)
        depth = 760 * cs - y * sn
        u, v = x * 760 / depth, (y * cs + 760 * sn) * 760 / depth
        light = 120 + 31*np.sin(.032*u+.06*v) + 24*np.cos(.21*u-.11*v)
        light += 15*np.sin(.55*u+.31*v) + 12*np.cos(1.82*u-.83*v)
        if i >= 5:
            light = 130 + 50*np.cos(.079*u-.027*v) + 36*np.sin(.17*u+.32*v)
        center = (i % 5 - 2)*27
        sign = (abs(x - center) < 122) & (abs(y) < 134)
        panel = 136 + 78*np.sign(np.cos((x-center)*.22) + np.cos(y*.18))
        frame[..., :3] = np.rint(np.where(sign, panel, light))[..., None]
        frame[..., 3] = 255
        masks.append(sign)
    return frames, np.stack(masks)


def measure(a, clip, profile, count, save):
    path = clip / (profile + ".rgba")
    command = [a.zsr, a.shaders, LAB/"direct15/Grid15Lite.g15", clip,
               profile, "compact", path if save else "-", "1" if save else "6"]
    log = subprocess.check_output(command, text=True)
    if f"completed {command[-1]} passes, {count} frames per pass" not in log:
        raise RuntimeError(log[-500:])
    if save:
        if profile == "spatial":
            print(log.splitlines()[0])
        return np.fromfile(path, dtype="u1").reshape(count, 1080, 1920, 4)
    # Keep all moving frames except the cut. Discard the first pass.
    values = [float(row[-1]) for row in map(str.split, log.splitlines())
              if len(row) == 7 and row[0].isdigit() and int(row[0]) > 0
              and int(row[1]) > 0 and not (count == 10 and row[1] == "5")]
    if len(values) != 5*(count - 1 - (count == 10)):
        raise RuntimeError("unexpected timestamp coverage")
    return np.median(values)


def replay(a, clip, roll):
    source = roll_frames(720) if roll else scene(720)[0]
    n = len(source)
    src = clip/"input.rgba"
    src.write_bytes(source.tobytes())
    motion = clip/"motion.bin"
    proc = subprocess.run([a.publisher, src, "70", "1", "timed", "32", "0", "export", motion],
                          stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    if proc.returncode:
        raise RuntimeError(proc.stderr)
    reads = re.findall(r"early pair=(\d+) flags=(\d+) read_ns=(\d+)", proc.stderr)
    if [int(r[0]) for r in reads] != list(range(n-1)) or motion.stat().st_size != 7392*(n-1):
        raise RuntimeError("incomplete motion records")
    flags = [int(r[1]) for r in reads]
    print("roll" if roll else "pitch, moving sign and cut", "flags", flags,
          "median host read ns", np.median([int(r[2]) for r in reads]))
    # Only the real inputs and records exist at rendering time.
    shared = PROFILES[a.profile]
    modes = ("spatial", a.profile, shared)
    images = {m: measure(a, clip, m, n, True) for m in modes}
    for m in modes[1:]:
        if not np.array_equal(images[m][0], images["spatial"][0]):
            raise AssertionError("history at startup")
        changed = np.any(images[m][1:, ..., :3] != images["spatial"][1:, ..., :3], axis=-1)
        print(m, "pixels differing from spatial by frame", changed.sum(axis=(1, 2)))
        if not roll and not changed.any():
            raise AssertionError("inactive temporal path on moving sign")
    if not roll:
        if flags[4] != 4 or not np.array_equal(images[shared][5], images["spatial"][5]):
            raise AssertionError("shared history survived the cut")
    if not a.check_only:
        timings = {m: [] for m in modes[1:]}
        for order in (modes[1:], modes[:0:-1], modes[1:], modes[:0:-1]):
            for m in order:
                timings[m].append(measure(a, clip, m, n, False))
        for m, samples in timings.items():
            print(m, "median GPU ms", round(float(np.median(samples)), 4),
                  "runs", np.round(samples, 4))
    if roll:
        target = roll_frames(720, reference=True)
        regions = {"moving": np.arange(n) > 0}
    else:
        target, sign = scene(1080)
        moving = np.arange(n) % 5 != 0
        previous = np.roll(sign, 1, axis=0)
        regions = {"moving": moving, "revealed": moving[:,None,None] & previous & ~sign,
                   "covered": moving[:,None,None] & ~previous & sign}
    scores = {}
    for name, mask in regions.items():
        for m, result in images.items():
            delta = result[mask, :3].astype("f") - target[mask, :3]
            scores[name, m] = float(np.mean(delta**2))
            print(name, m, "RGB MSE", round(scores[name, m], 4))
    if a.check_visibility and not roll:
        # The real pair reveals background and covers different pixels at
        # the leading edge. A spatial-only fallback could hide the first
        # failure while giving up the foreground improvement.
        for region in ("revealed", "covered"):
            if not scores[region, shared] < scores[region, "spatial"]:
                raise AssertionError(f"{shared}: no gain over spatial on {region} pixels")
        if not scores["revealed", shared] <= scores["revealed", a.profile]:
            raise AssertionError(f"{shared}: exposed pixels regressed versus independent motion")
        print("moving-sign visibility passed")
    # Change only the identity of A, keeping a correctly sized record.
    data = bytearray(motion.read_bytes())
    data[20] ^= 1
    motion.write_bytes(data)
    bad = subprocess.run([a.zsr, a.shaders, LAB/"direct15/Grid15Lite.g15", clip,
                          shared, "compact", "-", "1"], text=True, capture_output=True)
    if not bad.returncode or "motion.bin does not match input pair" not in bad.stderr + bad.stdout:
        raise AssertionError("stale record was not specifically rejected")
    print("stale pair rejected")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("publisher", "zsr", "shaders"):
        parser.add_argument(key, type=lambda name: Path(name).resolve(strict=True))
    parser.add_argument("--profile", choices=PROFILES, default="lines4")
    parser.add_argument("--check-only", action="store_true",
                        help="keep pixel, cut and pair checks but skip repeated timing passes")
    parser.add_argument("--check-visibility", action="store_true",
                        help="require independent or better reveal error and both regions better than spatial")
    args = parser.parse_args()
    for rotation in (True, False):
        with tempfile.TemporaryDirectory() as tmp:
            replay(args, Path(tmp), rotation)
