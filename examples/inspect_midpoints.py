"""Inspect two modes on the same ×2 midpoint in a private, self-contained page.

Use a clip_quality.py record --trace receipt with --gap 2. Each --pair takes
the first real frame index and a title. The HTML embeds lossless images of
the two endpoints, withheld frame and both generated outputs.
"""
import argparse
import base64
import json
from pathlib import Path
import zlib

import numpy as np

if __package__:
    from . import clip_quality, midpoint_changes as audit
    from .clip_quality import digest, require
else:
    import clip_quality
    import midpoint_changes as audit
    from clip_quality import digest, require


def spots(before, after, ref):
    """Scan equal 96 px squares, every eight pixels, including the last full square."""
    height, width, _ = ref.shape
    require(height >= 96 and width >= 96 and not (height % 8 or width % 8), "crop dimensions")

    def tiles(a):
        d = np.abs(a.astype(np.int16)-ref)
        costs = d.reshape(height//8, 8, width//8, 8, 3).sum(axis=(1, 3, 4), dtype=np.int64)
        p = np.pad(costs.cumsum(axis=0).cumsum(axis=1), ((1, 0), (1, 0)))
        return p[12:, 12:]-p[:-12, 12:]-p[12:, :-12]+p[:-12, :-12]

    x, y = tiles(before), tiles(after)
    result = {}
    for name, matrix in (("gain", x-y), ("loss", y-x), ("error", y)):
        i, j = np.unravel_index(matrix.argmax(), matrix.shape)
        if matrix[i, j] > 0:
            result[name] = [int(8*j+48), int(8*i+48)]
    return result


def item(title, note, mode, source, before, after, expected=None):
    require(source.dtype == np.uint8 and source.ndim == 4 and source.shape[0] == 3 and
            source.shape[3] == 4 and all(im.dtype == np.uint8 and im.shape == source.shape[1:]
                                         for im in (before, after)), "three RGBA frames and two outputs")
    a, ref, b = source[:, :, :, :3]
    old, new = before[:, :, :3], after[:, :, :3]
    result, _ = audit.measure(old, new, ref)
    if expected is not None:
        audit.verify(result, *expected)
    # Store signed differences modulo 256. Unpacking restores the original RGB bytes.
    stack = np.stack([ref, old-ref, new-old, a-ref, b-ref])
    data = base64.b64encode(zlib.compress(stack.tobytes(), 3)).decode("ascii")
    h, w = ref.shape[:2]
    return dict(title=title, note=note, mode=mode, width=w, height=h, stats=result,
                points=spots(old, new, ref), rgb=data)


def checked(source, receipt, exe, requests):
    settings, src, scores = audit.checked_window(source, receipt, exe)
    mode = settings["candidate"]
    require(requests and len(dict(requests)) == len(requests), "empty or repeated pair")
    require(all(frame in scores[0] for frame, _ in requests), "frame outside ×2 trace")
    entries = []
    for frame, title in requests:
        triple = src[frame:frame+3]
        outputs = [clip_quality.render(exe, triple, k, 2, 3)[0, 0] for k in (mode-1, mode)]
        note = f"Real {frame} and {frame+2} · hidden {frame+1}"
        entries.append(item(title, note, mode, triple, *outputs, (frame, scores)))
    require(digest(exe) == settings["renderer"], "renderer changed")
    return entries


def save(output, items):
    require(items, "no examples")
    template = Path(__file__).with_name("midpoints.html").read_text(encoding="utf-8")
    first, last = template.split("/*PAIRS*/[]")
    payload = json.dumps(items, separators=(",", ":"), allow_nan=False).replace("<", "\\u003c")
    with output.open("x", encoding="utf-8", newline="\n") as f:
        f.write(first)
        f.write(payload)
        f.write(last)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("renderer", type=Path, help="matching footage executable")
    parser.add_argument("source", type=Path)
    parser.add_argument("receipt", type=Path)
    parser.add_argument("output", type=Path, help="new local HTML file")
    parser.add_argument("--pair", nargs=2, action="append", required=True, metavar=("A", "TITLE"))
    args = parser.parse_args()
    require(not args.output.exists(), args.output)
    requests = [(int(start), title) for start, title in args.pair]
    save(args.output, checked(args.source, args.receipt, args.renderer, requests))


if __name__ == "__main__":
    main()
