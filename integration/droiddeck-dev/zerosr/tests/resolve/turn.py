"""Check the Detail response to fixed glyphs and moving texture during camera turns."""

import argparse
from pathlib import Path

import numpy as np

from compare import FORMATS, RGSS, Replay


def scene(width, height, changing):
    """Known fixed and changing strokes on a continuous subpixel camera pan."""
    y, x = np.indices((height, width), dtype="f")
    for tick in range(16):
        dx, dy = np.array(RGSS[tick % 4]) / 16
        u = x + .5 - dx + .91 * tick
        v = y + .5 - dy - .13 * tick
        floor = 54 + 16 * np.sin(u * .31 + v * .23) + 12 * np.cos(u * .12 - v * .21)
        panel = (y >= 18) & (y <= 47) & (x >= 16) & (x <= 120)
        i = ((x - 16) % 16).astype("i")
        j = ((y - 18) % 16).astype("i")
        tick_shift = (tick // 3) if changing else 0
        on = (((x - 16) // 16 + tick_shift).astype("i") % 3) != 1
        visible = panel & (((i == 4) & (j >= 3) & (j <= 11)) |
                         ((j == 3) & (i >= 4) & (i <= 11)) |
                         ((i == 11) & (j >= 4) & (j <= 11) & on) |
                         ((j == 10) & (i >= 5) & (i <= 11) & ~on))
        frame = np.full((height, width, 4), 255, dtype="u1")
        shade = np.stack((floor, floor * .85, floor * .6), axis=2)
        frame[..., :3] = np.rint(shade)
        frame[visible, :3] = [244, 214, 232]
        yield frame


def test(runner, changing, side):
    w, h, ow, oh = runner.dims
    x, y = np.meshgrid((np.arange(ow) + .5) * w / ow, (np.arange(oh) + .5) * h / oh)
    target = (x >= 14) & (x < 124) & (y >= 16) & (y < 52)
    clean = (x < 10) | (x > 130) | (y < 10) | (y > 57)
    residual = (119 + (3 * np.arange(ow) + 5 * np.arange(oh)[:, None]) % 19).astype("u1")
    history = np.stack(list(scene(w, h, changing)))
    scale = {"rgba": 1, "bgra": 1, "rgb10": 255 / 1023, "half": 255}[runner.fmt]
    errors, transitions = [], []
    for tick in range(7, len(history)):
        window = history[tick - np.arange(8)]
        _, gate, out, _ = runner.test(window, residual, side=side, phase=tick)
        if np.any(gate[:, 0] * scale < 254):
            raise ValueError(f"camera gate did not saturate at {tick}")
        # Lower the gate just below the fast path while keeping the same
        # frame. This isolates the jump between the two resolve branches.
        measured = float(max(gate[0, 1:3])) * scale / 255
        _, near_gate, near, _ = runner.test(window, residual, side=side, phase=tick,
                                             cam=(0., measured / .93))
        if not np.all((near_gate[:, 0] * scale > 242) & (near_gate[:, 0] * scale < 253)):
            raise ValueError("camera transition missed its target")
        transitions.append((near[:, target, :3].astype("f") - out[:, target, :3]) * scale)
        # A glyph has a known input-space location. Use the current-frame
        # spatial result for that location, including any selected residual.
        _, _, spatial, _ = runner.test(window, residual, side=side, phase=tick, locked=False)
        if spatial[0].tobytes() != spatial[1].tobytes():
            raise ValueError("unlocked control changed")
        if out[0, clean].tobytes() != out[1, clean].tobytes():
            raise ValueError("clean moving background changed")
        errors.append((out[:, target, :3].astype("f") - spatial[:, target, :3]) * scale)
    error = np.stack(errors)
    mae = np.mean(abs(error), axis=(0, 2, 3), dtype="f8")
    jumps = np.sqrt(np.mean(np.diff(error, axis=0)**2, axis=(0, 2, 3), dtype="f8"))
    switch = np.sqrt(np.mean(np.stack(transitions)**2, axis=(0, 2, 3), dtype="f8"))
    if not (mae[1] < mae[0] and jumps[1] < jumps[0] and switch[1] < switch[0]):
        raise ValueError(f"no improvement for {runner.fmt} {w} {side} {changing}: "
                         f"{mae}, {jumps}, {switch}")
    return np.r_[mae, jumps, switch]


def check_motion_lookalikes(runner, side):
    """A repeating diagonal and a changing edge can resemble screen-space ink."""
    w, h, ow, oh = runner.dims
    scale = {"rgba": 255, "bgra": 255, "rgb10": 1023, "half": 1}[runner.fmt]
    x, y = np.meshgrid((np.arange(ow) + .5) * w / ow, (np.arange(oh) + .5) * h / oh)
    frames = np.random.default_rng(266).integers(0, 256, (8, h, w, 4), dtype="u1")
    frames[..., 3] = 255
    v, u = np.indices((32, 32))
    for i in range(8):
        dx, dy = np.array(RGSS[-i % 4]) / 16
        # One pixel per input, period two. The same phase can repeat
        # perfectly even though the stripes move across the screen.
        t = (u + v + 1 - dx - dy - i) / 2 + .454
        stripe = .1 + .8 * np.clip(.5 + np.sin(2 * np.pi * t), 0, 1)
        frames[i, 16:48, 16:48, :3] = np.rint(stripe * 255)[..., None]
        # Strong isolated edge. Small variation within the current cycle,
        # much larger change between cycles.
        level = np.where(u <= 16, 214, 41) - 2 * (i % 4) - 28 * (i // 4)
        frames[i, 16:48, 64:96, :3] = level[..., None]
    motion, gate, out, _ = runner.test(frames, np.full((oh, ow), 128, "u1"), side=side)
    if np.any(gate[:, 0] < .995 * scale):
        raise ValueError("camera gate did not saturate on the moving control")
    first, second = motion[1, 16, [16, 40], :3].astype("f") / scale
    if not (first[0] < .01 and second[0] > .10 and
            all(.01 < g < .035 and b > .6 for _, g, b in (first, second))):
        raise ValueError("motion control lost its contrast or phase response")
    keep = (y >= 20) & (y < 44) & (((x >= 20) & (x < 44)) | ((x >= 80) & (x < 82)))
    if out[0, keep].tobytes() != out[1, keep].tobytes():
        raise ValueError(f"moving control changed for {runner.fmt} {w} {side}")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("exe", type=Path)
    ap.add_argument("control", type=Path)
    ap.add_argument("variant", type=Path)
    ap.add_argument("--gpu", type=int, default=0)
    args = ap.parse_args()
    for dims, side in [((192, 108, 288, 162), 3), ((144, 81, 288, 162), 4)]:
        rows = []
        for fmt in FORMATS:
            with Replay(args.exe, args.gpu, dims, fmt, args.control, args.variant, rolling=True) as rep:
                for g in (0, side):
                    check_motion_lookalikes(rep, g)
                    for changing in (False, True):
                        rows.append(test(rep, changing, g))
        a, b, x, y, low, high = np.array(rows).mean(axis=0)
        print(f"{dims[0]}x{dims[1]} {len(rows)} cases, MAE {a:.3f} to {b:.3f}, "
              f"change RMS {x:.3f} to {y:.3f}, branch RMS {low:.3f} to {high:.3f}")


if __name__ == "__main__":
    main()
