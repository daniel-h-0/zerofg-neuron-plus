#!/usr/bin/env python3
"""Measure the image change when one dimension moves one pixel across a trained ratio.

Each sequence is rendered again from the same camera and uses the same
output pixel grid. Each size gets all its own responses. This isolates
spatial changes from the latency of replacing a live HTP graph.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import sys
import tempfile

import numpy as np



def changes(a, b):
    """RMS and 99th percentile of the unsigned change in eight-bit luma."""
    if a.shape != b.shape or a.dtype != np.uint8 or b.dtype != np.uint8:
        raise ValueError("expected paired byte planes")
    delta = np.abs(a.astype("i2") - b)
    count = np.bincount(delta.ravel(), minlength=256)
    rms = (count @ (np.arange(256)**2) / a.size)**.5
    p99 = np.searchsorted(count.cumsum(), a.size*.99)
    return [round(float(rms), 4), int(p99)]


def track(pictures):
    """Four steps from centre−2 through centre+2. The middle two touch the anchor."""
    if len(pictures) != 5 or not pictures[0] or any(p.keys() != pictures[0].keys() for p in pictures):
        raise ValueError("expected five sizes with identical arms")
    return {k: [changes(a[k], b[k]) for a, b in zip(pictures, pictures[1:])] for k in pictures[0]}


def window(frames, jitter):
    """Keep equal-length sequences, with one complete phase cycle after warmup."""
    first = 14 if jitter else 0
    if frames < first + (4 if jitter else 1):
        raise ValueError("need at least four images after the 14-frame warmup for jitter" if jitter else
                         "need at least one image")
    return slice(first, frames)


def sweep(args, scene):
    import qualify

    replay = qualify.replay
    if getattr(args, "lab13", None):
        from neighbor_workers import replay

    def luma(path):
        frames = np.memmap(path, "u1", "r").reshape(args.frames, 1080, 1920, 4)
        return np.stack([qualify.luma(f) for f in frames[window(args.frames, args.accumulator)]])

    result = {}
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        (folder/"tex").mkdir()
        qualify.run([sys.executable, "-c", qualify.pairs.PATCH, str(args.seeds[scene]),
                     qualify.pairs.TEXTURES, folder/"tex"], folder)
        for height in (540, 720):
            width = height * 16 // 9
            for mode, factor in (("raw", 1), ("aa", 2)):
                def one(w, h):
                    qualify.render(args, scene, (w*factor, h*factor), folder, aa=factor == 2,
                                   frames=args.frames, jitter=args.accumulator)
                    return replay(args, folder, w, h, 1920, 1080, args.frames, luma, jitter=args.accumulator)

                centre = one(width, height)
                for axis, dx, dy in (("x", 1, 0), ("y", 0, 1)):
                    key = f"{height}-{mode}-{axis}"
                    result[key] = track([one(width+i*dx, height+i*dy) if i else centre
                                         for i in range(-2, 3)])
                    print(scene, key, flush=True, file=sys.stderr)
    return result


def main():
    import qualify

    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("chain", type=Path)
    p.add_argument("render", type=Path)
    p.add_argument("--reference", type=Path)
    p.add_argument("--previous", type=Path)
    p.add_argument("--lab13", type=Path, help="compare the two Lab 13 specialists and general-only controls")
    p.add_argument("--gpu", type=int, default=0)
    p.add_argument("--npu", type=int, default=0)
    p.add_argument("--grid-full", action="store_true", help="include Grid Full alongside Lite")
    p.add_argument("--accumulator", action="store_true", help="compare registered RGSS results at 20%% display sharpening")
    p.add_argument("--frames", type=int, help="total frames (default 4, or 18 for RGSS)")
    p.add_argument("--jobs", type=int, default=1)
    p.add_argument("--scenes", nargs="+", choices=qualify.VALIDATION, default=list(qualify.VALIDATION))
    a = p.parse_args()
    if a.lab13 and (not a.reference or a.gpu or a.npu or a.previous or a.grid_full):
        p.error("--lab13 requires --reference and uses the two current defaults and Lab 13 Full")
    if a.accumulator and (a.gpu or a.npu):
        p.error("RGSS uses unsharpened corrections and a common 20 percent display setting")
    if a.frames is None:
        a.frames = 18 if a.accumulator else 4
    try:
        retained = window(a.frames, a.accumulator)
    except ValueError as exc:
        p.error(str(exc))
    if not 0 <= a.gpu <= 100 or not 0 <= a.npu <= 100 or min(a.jobs, a.frames) < 1:
        p.error("expected 0..100 percent, positive frames and jobs")
    if len(set(a.scenes)) != len(a.scenes):
        p.error("choose distinct scenes")
    a.curves = a.npu_curves = False
    a.seeds = {scene: qualify.VALIDATION[scene] for scene in a.scenes}
    paths = {}
    for key, value in vars(a).items():
        if key == "lab13" and value:
            from neighbor_workers import fingerprints
            paths[key] = fingerprints(value)
            a.lab13 = value.resolve()
        elif isinstance(value, Path):
            paths[key] = hashlib.sha256(value.read_bytes()).hexdigest()
            setattr(a, key, value.resolve())
    with ThreadPoolExecutor(a.jobs) as pool:
        rows = dict(zip(a.scenes, pool.map(lambda s: sweep(a, s), a.scenes)))
    print(json.dumps(dict(frames=a.frames, first=retained.start, seeds=a.seeds, gpu=a.gpu, npu=a.npu,
                          accumulator=a.accumulator, post=20 if a.accumulator else None, sha256=paths,
                          units=["rms", "p99"], offsets=[-2, -1, 0, 1, 2], changes=rows), separators=(",", ":")))


if __name__ == "__main__":
    main()
