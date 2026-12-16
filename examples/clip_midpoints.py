"""Measure hidden ×2 frames against both endpoints, their blend and two modes.

Use one clip_quality.py record --trace receipt and its raw RGBA source.
OpenCV is used only for analysis. Neither tracks nor references reach the renderer.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path

import numpy as np

if __package__:
    from . import clip_chain as chain
    from .clip_quality import require
else:
    import clip_chain as chain
    from clip_quality import require


def plane(frame):
    import cv2

    # Fixed screen sampling density across the two target sizes.
    small = cv2.resize(frame, (640, 360), interpolation=cv2.INTER_AREA)
    return cv2.cvtColor(small, cv2.COLOR_RGBA2GRAY)


def motion(a, b):
    import cv2

    # One point per 20x20 region. Weight sky, repeated fences and the HUD
    # by screen coverage, not by the number of keypoints a detector finds.
    x, y = np.meshgrid(np.arange(10, 640, 20), np.arange(10, 360, 20))
    p = np.stack([x.ravel(), y.ravel()], axis=1).astype('f')
    config = dict(winSize=(17, 17), maxLevel=3, minEigThreshold=1e-4)
    q, found, err = cv2.calcOpticalFlowPyrLK(a, b, p, None, **config)
    q[found.ravel() == 0] = p[found.ravel() == 0]
    r, back, res = cv2.calcOpticalFlowPyrLK(b, a, q, None, **config)

    def norm(v):
        return np.sqrt((v*v).sum(axis=1))

    ok = (found.ravel() != 0) & (back.ravel() != 0) & (norm(r-p) <= .75)
    ok &= (err.ravel() <= 18.) & (res.ravel() <= 18.)
    ok &= ((q >= 4) & (q < [636, 356])).all(axis=1)
    # Distances are screen pixels at width 1280 between real frames.
    v = (q[ok] - p[ok])*2
    n = len(v)
    z = np.median(v, axis=0) if n else np.zeros(2)
    d = norm(v)
    med, p90 = np.quantile(d, [.5, .9]) if n else (0., 0.)
    share = float(np.mean(norm(v-z) <= max(1., .35*med))) if n else 0.
    moved = float((d >= .5).mean()) if n else 0.
    cells = (p[ok, 0]//160) + 4*(p[ok, 1]//120)
    cover = np.count_nonzero(np.bincount(cells.astype(int), minlength=12) >= 4)
    return classify(n, cover, med, p90, share, moved, *z)


def classify(tracks, cells, median, p90, coherent, moving, dx, dy):
    """Keep speed independent of whether the image resembles a single pan."""
    require(0 <= tracks <= 576 and 0 <= cells <= 12 and 4*cells <= tracks, "track counts")
    require(0 <= median <= p90 and 0 <= coherent <= 1 and 0 <= moving <= 1 and
            all(math.isfinite(x) for x in (median, p90, dx, dy)), "invalid displacement")
    if tracks < 144 or cells < 6:
        speed = "uncertain"
    elif median < .5:
        speed = "near_static"
    elif median <= 4:
        speed = "slow"
    elif median <= 16:
        speed = "gentle"
    elif median <= 32:
        speed = "moderate"
    else:
        speed = "fast"
    if speed == "uncertain":
        kind = "uncertain"
    elif speed == "near_static":
        kind = "still" if p90 < 1.5 else "local"
    else:
        kind = "pan" if coherent >= .60 else "mixed"
    return dict(speed=speed, kind=kind, tracks=int(tracks), cells=int(cells),
                median=float(median), p90=float(p90), coherent=float(coherent),
                moving=float(moving), dx=float(dx), dy=float(dy))


def baselines(a, b, reference):
    """Price a repeated source and a simple crossfade after motion classification.

    Always compare with both endpoints. In particular, never choose the closer
    one per image or drop a repeated reference from the primary denominator.
    """
    import cv2

    a, b, ref = (cv2.cvtColor(x, cv2.COLOR_RGBA2RGB) for x in (a, b, reference))
    blend = ((cv2.add(a, b, dtype=cv2.CV_16U) + 1) >> 1).astype(np.uint8)
    result = dict(abs_pair=int(cv2.norm(a, b, cv2.NORM_L1)))
    for label, value in (("hold", a), ("next", b), ("blend", blend)):
        error = cv2.absdiff(value, ref)
        ok = cv2.inRange(error, (0, 0, 0), (63, 63, 63))
        result["abs_"+label] = int(error.sum())
        result["severe_"+label] = ok.size - cv2.countNonZero(ok)
    return result


def measure(stream, height, starts, span, expected, *, prefix=False):
    """Hash every decoded byte but pass only even positions to tracking."""
    require(height in (720, 1080) and 3 <= span <= 37 and span % 2 == 1, "layout")
    width = height*16//9
    size = height*width*4
    digest = hashlib.sha256()
    pairs = {}
    for start in starts:
        for i in range(span):
            raw = stream.read(size)
            require(len(raw) == size, ("short decode", start, i))
            digest.update(raw)
            rgba = np.frombuffer(raw, np.uint8).reshape(height, width, 4)
            if i % 2 == 0:
                current = plane(rgba)
                if i:
                    frame = start+i-2
                    require(frame not in pairs, "duplicate pair")
                    movement = motion(previous, current)
                    pairs[frame] = dict(**movement, **baselines(first, rgba, reference))
                previous, first = current, rgba
            else:
                reference = rgba
    if not prefix:
        require(not stream.read(1), "surplus decode")
    require(digest.hexdigest() == expected, "different decoded frames")
    return pairs


def midpoints(rows, frames):
    selected = {}
    for row in rows:
        if int(row["gap"]) != 2:
            continue
        frame = int(row["frame"])
        require(frame not in selected and int(row["phase"]) == 1, ("repeated or invalid midpoint", frame))
        selected[frame] = row
    require(selected.keys() == frames.keys(), "different endpoint pairs")
    return selected


def scored(sides, frames, height):
    """One output per real pair, including cuts, unchanged images and failures."""
    before, after = (midpoints(values, frames) for values in sides)
    scale = 3*height*(height*16//9)
    for frame, movement in frames.items():
        a, b = before[frame], after[frame]
        yield dict(frame=frame, **movement, before=int(a["mode"]), after=int(b["mode"]),
                   path_before=chain.path(a), path_after=chain.path(b),
                   changed=int(b["changed"]), mae_before=int(a["abs"])/scale,
                   mae_after=int(b["abs"])/scale, severe_before=int(a["large"]),
                   severe_after=int(b["large"]), abs_before=int(a["abs"]),
                   abs_after=int(b["abs"]), sq_before=int(a["sq"]), sq_after=int(b["sq"]))


def compare(source, receipt):
    """Use the displayed window and its closing endpoint, even for an even frame count."""
    settings, sides = chain.read(receipt)
    require(settings["gap"] == 2, "need a gap 2 trace")
    height, count = settings["height"], settings["frames"]
    span = count + (count % 2 == 0)
    size = height * (height*16//9) * 4
    require(source.stat().st_size % size == 0, "partial input frame")
    with source.open("rb") as stream:
        frames = measure(stream, height, [0], span, settings["input_sha256"], prefix=True)
    return dict(**settings, pairs=list(scored(sides, frames, height)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("receipt", type=Path)
    args = parser.parse_args()
    print(json.dumps(compare(args.source, args.receipt), indent=2, allow_nan=False))
