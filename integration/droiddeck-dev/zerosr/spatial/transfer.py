#!/usr/bin/env python3
"""Downsample archived pictures, then recover them through the actual spatial chain.

Supply one or more raw, top-down RGBA8 sequences of the same resolution.
The default compares three separate stills from each stream. With
--changes, keep every frame in order and add a pan of known displacement.
"""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import tempfile

import numpy as np


def reduce_axis(pixels, length, area):
    """Integrate pixel footprints, or sample once at the centre with linear interpolation."""
    n = pixels.shape[0]
    if not 0 < length <= n:
        raise ValueError("expected a reduction")
    q = n / length
    u = np.arange(length)
    if not area:
        p = (u + .5)*q - .5
        i = p.astype(int)
        f = (p-i).astype("f4")[:, None, None]
        return pixels[i]*(1-f) + pixels[np.minimum(i+1, n-1)]*f
    out = np.zeros((length, *pixels.shape[1:]), "f4")
    for j in range(int(np.ceil(q))+1):
        i = (u*q).astype(int) + j
        span = np.maximum(0, np.minimum(i+1, (u+1)*q) - np.maximum(i, u*q))
        out += pixels[i.clip(0, n-1)] * (span/q).astype("f4")[:, None, None]
    return out


def reduce_image(rgba, w, h, area):
    rows = reduce_axis(rgba.astype("f4"), h, area)
    cols = reduce_axis(rows.transpose(1, 0, 2), w, area)
    return np.rint(cols.transpose(1, 0, 2)).clip(0, 255).astype("u1")


def stream(path, w, h):
    length, tail = divmod(path.stat().st_size, w*h*4)
    if tail or length < 3:
        raise ValueError(f"expected at least three whole frames in {path.name}")
    return np.memmap(path, "u1", "r", shape=(length, h, w, 4))


def select(path, w, h):
    frames = stream(path, w, h)
    return frames[[0, len(frames)//2, -1]]


PAN = 7
MARGIN = 24
CHANGE_METRICS = ["luma_rms", "change_rms", "pan_luma_rms", "pan_change_rms"]


def ordered(paths, w, h):
    """Append seven one-pixel diagonal offsets of each middle frame."""
    groups, counts = [], []
    for path in paths:
        frames = stream(path, w, h)
        counts.append(len(frames))
        groups.append(frames)
        mid = frames[len(frames)//2]
        groups.append(np.stack([np.roll(mid, (i, i), axis=(0, 1)) for i in range(PAN)]))
    return np.concatenate(groups), counts


def change_scores(output, targets, counts, margin=MARGIN):
    """Return one row per stream. Never difference across clips or into a pan."""
    def y(frame):
        return sum(frame[..., i]*np.float32(c) for i, c in enumerate((.299, .587, .114)))

    def blur(x):
        a = .25*(x[2:] + 2*x[1:-1] + x[:-2])
        return .25*(a[:, 2:] + 2*a[:, 1:-1] + a[:, :-2])

    if (output.shape != targets.shape or not counts or min(counts) < 3 or
            len(targets) != sum(counts) + PAN * len(counts) or
            margin < PAN or min(targets.shape[1:3]) < 2*margin + 3):
        raise ValueError("incomplete clips or empty pan crop")
    rows, i = [], 0
    for n in counts:
        row = []
        for pan in (False, True):
            errors, changes = [], []
            last = None
            for j in range(PAN if pan else n):
                e = y(output[i]) - y(targets[i])
                i += 1
                if pan:
                    # Track exactly the same interior pixels at all offsets,
                    # away from wrapping and the support of either filter.
                    e = e[margin+j:-margin+j, margin+j:-margin+j]
                errors.append(np.mean(e**2, dtype="f8"))
                r = blur(e)
                if last is not None:
                    changes.append(np.mean((last-r)**2, dtype="f8"))
                last = r
            row.extend(round(float(np.mean(v)**.5), 6) for v in (errors, changes))
        rows.append(row)
    return rows


def scores(output, targets):
    def high(y):
        b = y
        for _ in range(2):
            a = .25*(b[2:] + 2*b[1:-1] + b[:-2])
            b = .25*(a[:, 2:] + 2*a[:, 1:-1] + a[:, :-2])
        return y[2:-2, 2:-2] - b

    def y(z):
        return .299*z[..., 0] + .587*z[..., 1] + .114*z[..., 2]

    rows = []
    for src, ref in zip(output, targets, strict=True):
        a, b = src[..., :3].astype("f4"), ref[..., :3].astype("f4")
        u, v = y(a), y(b)
        p, t = high(u), high(v)
        rows.append([np.mean((u-v)**2), np.mean((a-b)**2), np.mean((p-t)**2),
                     np.mean(p*t), np.mean(t*t)])
    err, rgb, hp, cross, energy = np.mean(rows, axis=0, dtype="f8")
    return [round(x, 5) for x in (err**.5, rgb**.5, hp**.5, cross/max(energy, 1.e-9))]


def size(value):
    try:
        w, h = map(int, value.split("x"))
        if min(w, h) >= 64 and max(w, h) <= 8192:
            return w, h
    except ValueError:
        pass
    raise argparse.ArgumentTypeError("expected WxH with 64 to 8192 pixels per side")


def main():
    import qualify
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("chain", type=Path)
    ap.add_argument("frames", type=Path, nargs="+")
    ap.add_argument("--previous", type=Path)
    ap.add_argument("--reference", type=Path)
    ap.add_argument("--out", type=size, default="1280x720")
    ap.add_argument("--sizes", nargs="+", type=size, required=True)
    ap.add_argument("--point", action="store_true", help="sample once with a triangle filter")
    ap.add_argument("--changes", action="store_true", help="use ordered clips and known one-pixel pans")
    ap.add_argument("--gpu", type=int, default=0)
    ap.add_argument("--npu", type=int, default=0)
    ap.add_argument("--curves", action="store_true")
    ap.add_argument("--npu-curves", action="store_true", help="rerun the integer reference for each NPU setting")
    a = ap.parse_args()
    if a.npu_curves and not a.reference:
        ap.error("--npu-curves requires --reference")
    ow, oh = a.out
    if not 0 <= a.gpu <= 100 or not 0 <= a.npu <= 100:
        ap.error("sharpness is a percentage")
    if any(w > ow or h > oh or (w, h) == a.out for w, h in a.sizes):
        ap.error("inputs must be smaller than the output")
    if len(set(a.sizes)) != len(a.sizes) or len(set(p.resolve() for p in a.frames)) != len(a.frames):
        ap.error("give unique sizes and sequences")
    hashes = {}
    for key in ("chain", "previous", "reference"):
        path = getattr(a, key)
        if path:
            hashes[key] = hashlib.sha256(path.read_bytes()).hexdigest()
            setattr(a, key, path.resolve())
    extra = {}
    metrics = ["luma_rms", "rgb_rms", "high_pass_rms", "detail"]
    if a.changes:
        ratio = max(max(ow/w, oh/h) for w, h in a.sizes)
        margin = max(MARGIN, PAN + int(np.ceil(6*ratio)))
        if min(ow, oh) < 2*margin + 3:
            ap.error("output too small to track an interior pan at this scale")
        truth, counts = ordered(a.frames, ow, oh)
        extra = dict(counts=counts, pan=PAN, margin=margin)
        metrics = CHANGE_METRICS
    else:
        truth = np.concatenate([select(p, ow, oh) for p in a.frames])
    hashes["targets"] = hashlib.sha256(truth).hexdigest()
    results = {}
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        (folder/"labels.txt").write_text("".join(f"{i} 0 0 0\n" for i in range(len(truth))))

        def measure(path):
            output = np.memmap(path, "u1", "r", shape=truth.shape)
            if a.changes:
                return change_scores(output, truth, counts, margin)
            return scores(output, truth)

        for w, h in a.sizes:
            key = f"{w}x{h}"
            with (folder/"in.rgba").open("wb") as f:
                for frame in truth:
                    reduce_image(frame, w, h, not a.point).tofile(f)
            results[key] = qualify.replay(a, folder, w, h, ow, oh, len(truth), measure)
            print(key, file=sys.stderr, flush=True)
    print(json.dumps(dict(out=a.out, frames=len(truth), sha256=hashes, gpu=a.gpu, npu=a.npu,
                          sampling="point" if a.point else "area",
                          metrics=metrics, **extra, scores=results), indent=1))


if __name__ == "__main__":
    main()
