"""Calibrate the camera sample test on frozen geometry with 1080p truth.

'phases' contains the original four input pictures and 'world' the four
corresponding supersampled snapshot references. 'centre' is the reference
with projection off. The single-frame replay ends with the unjittered
input. The temporal replay cycles the four inputs for 23 draws.
"""

import argparse
import json
from pathlib import Path

import camera_samples as camera
import numpy as np


def calibration(low, shown, projected, centre, temporal):
    """All arrays are luma on a 0..255 scale. Use the same screen in both modes."""
    _, h, w = low.shape
    oh, ow = centre.shape
    if len(low) != 4 or projected.shape != (4, oh, ow) or shown.shape != (4 if temporal else 5, oh, ow):
        raise ValueError("expected one four-phase cycle and the matching references")
    # A 639-row source ends with a partial tile. Exclude it from the
    # screen but retain all rows for the full-image RMS.
    raw = low[np.arange(24) % 4]
    th, tw = h - h % 8, w - w % 8
    tiles = camera.tiles(raw[:, :th, :tw], 0)
    if tiles.sum() < 16:
        raise ValueError("too few stationary tiles")
    mask = np.zeros((h, w), bool)
    mask[:th, :tw] = tiles.repeat(8, 0).repeat(8, 1)
    sy = np.floor((np.arange(oh) + 0.5) * h / oh).astype(int)
    sx = np.floor((np.arange(ow) + 0.5) * w / ow).astype(int)
    region = mask[sy[:, None], sx]
    error = shown[:4] - (centre if temporal else projected)
    results = {"image": camera.rms(error), "masked": camera.rms(error[:, region])}
    if not temporal:
        results["plain"] = camera.rms(shown[-1] - centre)
        results["plain_masked"] = camera.rms((shown[-1] - centre)[region])
    cycle = (shown[i % 4] for i in range(15, 23))
    return {**results, **camera.measure(cycle, raw, 15, (w, h), (0, 0), mask, 0, temporal)}


def pictures(path, count, w=1920, h=1080):
    if path.stat().st_size != count * w * h * 4:
        raise ValueError(f"expected {count} RGBA8 pictures at {w} x {h} in {path}")
    return np.memmap(path, "u1", "r").reshape(count, h, w, 4)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("phases", type=Path)
    p.add_argument("world", type=Path)
    p.add_argument("centre", type=Path)
    p.add_argument("display", type=Path)
    p.add_argument("--size", required=True, choices=[f"{w}x{h}" for w, h in camera.SIZES])
    p.add_argument("--temporal", action="store_true")
    a = p.parse_args()
    w, h = map(int, a.size.split("x"))
    low = camera.luma(pictures(a.phases, 4, w, h))
    projected = camera.luma(pictures(a.world, 4))
    centre = camera.luma(pictures(a.centre, 1)[0])
    frames = pictures(a.display, 23 if a.temporal else 5)
    # Last four settled draws, in phase order starting at zero.
    shown = camera.luma(frames[[20, 21, 22, 19]] if a.temporal else frames)
    print(json.dumps(calibration(low, shown, projected, centre, a.temporal), allow_nan=False, indent=2))


if __name__ == "__main__":
    main()
