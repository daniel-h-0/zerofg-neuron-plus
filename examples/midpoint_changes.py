"""Count repaired and newly damaged pixels on checked ×2 midpoints.

Use a clip_quality.py record --trace receipt and its tightly packed RGBA8 input.
Compare adjacent scalar modes at the same hidden frames, including unchanged
pictures. Temporal differences start with the second midpoint in the clip.
"""
import argparse
import csv
import hashlib
from pathlib import Path

import numpy as np

if __package__:
    from . import clip_chain as chain, clip_midpoints as mid, clip_quality
    from .clip_quality import digest, require
else:
    import clip_chain as chain
    import clip_midpoints as mid
    import clip_quality
    from clip_quality import digest, require


def brightness(rgb):
    """Four times the brightness proxy, with no rounding in the residual."""
    return rgb[:, :, 0].astype(np.int16) + 2*rgb[:, :, 1].astype(np.int16) + rgb[:, :, 2]


def errors(rgb, ref, luma, previous):
    d = rgb.astype(np.int16)-ref
    a = np.abs(d)
    total = a[:, :, 0]+a[:, :, 1]+a[:, :, 2]
    severe = (a[:, :, 0] >= 64) | (a[:, :, 1] >= 64) | (a[:, :, 2] >= 64)
    residual = brightness(rgb)-luma
    change = int(np.abs(residual-previous).sum()) if previous is not None else ""
    edge = boundary = shifted = inside = 0
    for axis in (0, 1):
        jump = np.diff(residual, axis=axis)
        edge += int(np.abs(jump)[np.abs(np.diff(luma, axis=axis)) >= 96].sum())
        energy = np.square(jump, dtype=np.int32).sum(axis=1-axis, dtype=np.int64)
        # Difference 0 crosses into source coordinate 1.
        zero, half = int(energy[31::32].sum()), int(energy[15::32].sum())
        boundary += zero
        shifted += half
        inside += int(energy.sum())-zero-half
    measures = dict(absolute=int(total.sum()), severe=int(severe.sum()),
                    squared=int(np.square(d, dtype=np.int32).sum(dtype=np.int64)),
                    edge=edge, grid0=boundary, grid16=shifted, interior=inside, temporal=change)
    return total, severe, residual, measures


def measure(before, after, truth, previous=(None, None)):
    """All images are H×W×3 RGB. Return current totals and both signed residuals."""
    require(all(im.dtype == np.uint8 and im.shape == truth.shape for im in (before, after, truth))
            and truth.ndim == 3 and truth.shape[2] == 3 and min(truth.shape) > 0, "RGB frame")
    require(len(previous) == 2 and (all(v is None for v in previous) or
            all(v is not None and v.dtype == np.int16 and v.shape == truth.shape[:2] for v in previous)),
            "residual pair")
    y = brightness(truth)
    a, s, u, first = errors(before, truth, y, previous[0])
    b, t, v, second = errors(after, truth, y, previous[1])
    diff = a-b
    out = dict(changed=int(np.any(before != after, axis=2).sum()),
               better=int((diff > 0).sum()), worse=int((diff < 0).sum()),
               saved=int(np.maximum(diff, 0).sum()), spent=int(np.maximum(-diff, 0).sum()),
               repaired=int((s & ~t).sum()), introduced=int((t & ~s).sum()))
    for side, stats in (("before", first), ("after", second)):
        out.update({f"{k}_{side}": value for k, value in stats.items()})
    return out, (u, v)


def verify(result, frame, scores):
    for side, values in zip(("before", "after"), scores, strict=True):
        r = values[frame]
        require(all(result[f"{col}_{side}"] == int(r[name]) for col, name in
                    (("absolute", "abs"), ("squared", "sq"), ("severe", "large"))),
                ("different image score", frame, side))
    require(result["changed"] == int(scores[1][frame]["changed"]), ("changes", frame))


def replay(src, exe, mode, start, scores):
    """Send only the real inputs to each process. Reconcile every output."""
    require(len(src) >= 3 and len(src) % 2, "complete pairs")
    a, b = (clip_quality.render(exe, src, m, 2, len(src)) for m in (mode-1, mode))
    previous = (None, None)
    for i, (left, right) in enumerate(zip(a[:, 0], b[:, 0], strict=True)):
        frame = start+2*i
        truth = src[2*i+1]
        result, previous = measure(left[:, :, :3], right[:, :, :3], truth[:, :, :3], previous)
        verify(result, frame, scores)
        yield frame, result


def checked_window(source, receipt, exe):
    """Validate the whole input prefix, including the final real endpoint."""
    settings, sides = chain.read(receipt)
    require(settings["gap"] == 2, "need a gap 2 trace")
    require(digest(exe) == settings["renderer"], "renderer changed")
    src = clip_quality.window(source, settings["height"], settings["frames"], 2)
    require(hashlib.sha256(src).hexdigest() == settings["input_sha256"], "different decoded input")
    frames = dict.fromkeys(range(0, len(src)-1, 2))
    return settings, src, [mid.midpoints(side, frames) for side in sides]


def compare(source, receipt, exe):
    settings, src, scores = checked_window(source, receipt, exe)
    mode = settings["candidate"]
    rows = [dict(height=settings["height"], before=mode-1, after=mode,
                 frame=frame, target=frame+1, rgba=settings["input_sha256"],
                 renderer=settings["renderer"], **values)
            for frame, values in replay(src, exe, mode, 0, scores)]
    require(digest(exe) == settings["renderer"], "renderer changed")
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("renderer", type=Path, help="matching footage executable")
    parser.add_argument("source", type=Path)
    parser.add_argument("receipt", type=Path)
    parser.add_argument("output", type=Path, help="new CSV file")
    args = parser.parse_args()
    require(not args.output.exists(), args.output)
    rows = compare(args.source, args.receipt, args.renderer)
    with args.output.open("x", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


if __name__ == "__main__":
    main()
