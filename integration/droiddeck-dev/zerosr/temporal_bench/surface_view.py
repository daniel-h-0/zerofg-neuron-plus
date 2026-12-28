"""Build a self-contained visual check from four private matchups.

No full frames, filesystem paths or player metadata enter the page.
Each lossless image is a vertical strip of eight original RGB regions.
Compare pixels before and after encoding to catch colour conversion.
"""

import argparse
import base64
import io
import json
import re
from pathlib import Path

import numpy as np
import surface_tiles

# The first two windows match the field of view in the owner's report.
# For a 16x view retain both rows straddling the final half pixel.
VIEWS = (
    (
        "Canopy",
        "live-ac7k_w1",
        "1280x720",
        (883, 693, 240, 135),
        (947, 713, 970, 749),
        "grid",
    ),
    (
        "Sky",
        "live-ac7j_p1",
        "1280x720",
        (1312, 367, 120, 68),
        (1316, 370, 1428, 431),
        "fine",
    ),
    (
        "Highlight",
        "live-ac7i_k1",
        "1136x639",
        (874, 705, 160, 90),
        (948, 744, 960, 756),
        "change",
    ),
    (
        "Fine texture",
        "live-ac7i_k2",
        "1280x720",
        (790, 717, 160, 90),
        (863, 755, 877, 769),
        "fine",
    ),
)
# Same marked pixels with less context, for constrained remote previews.
COMPACT = {
    "Canopy": (888, 694, 144, 81),
    "Highlight": (906, 723, 96, 54),
    "Fine texture": (822, 735, 96, 54),
}
LABELS = {
    "full": "Lab 13 Full",
    "npu13": "Lab 13 NPU",
    "gpu": "First GPU",
    "npu": "First NPU",
    "r3-gpu": "R3 GPU",
    "r3-npu": "R3 NPU",
    "r5-gpu": "R5 GPU",
    "r5-npu": "R5 NPU",
    "r6-gpu": "R6 GPU",
    "r6-npu": "R6 NPU",
}


def routes():
    return {
        f"{mode}-{key}": f"{label} · {mode}"
        for mode in ("jitter", "single")
        for key, label in LABELS.items()
        if mode == "jitter" or not key.startswith(("r5-", "r6-"))
    }


def read(folder, window):
    from PIL import Image

    x, y, w, h = window
    if w < 1 or h < 1 or x < 0 or y < 0 or x + w > 1920 or y + h > 1080:
        raise ValueError("invalid crop")
    for i in range(15, 23):
        with Image.open(folder / f"{i}.webp") as frame:
            if frame.size != (1920, 1080):
                raise ValueError("expected a 1080p replay")
            yield np.array(frame.crop((x, y, x + w, y + h)).convert("RGB"))


def strip(images):
    from PIL import Image

    if (
        images.dtype != np.uint8
        or images.ndim != 4
        or images.shape[0] != 8
        or images.shape[3] != 3
    ):
        raise ValueError("expected eight RGB crops")
    pixels = images.reshape(-1, *images.shape[2:])
    out = io.BytesIO()
    Image.fromarray(pixels).save(out, "WEBP", lossless=True, method=5)
    with Image.open(out) as decoded:
        if not np.array_equal(decoded.convert("RGB"), pixels):
            raise ValueError("stored pixels differ from replay")
    return base64.b64encode(out.getvalue()).decode("ascii")


def measure(patch, field):
    """Pooled RMS then eight readings. The loop around is never scored."""
    measured = surface_tiles.inspection(patch)
    if field == "change":
        y = patch @ np.array([0.25, 0.5, 0.25])
        steps = np.sqrt(np.square(np.diff(y, axis=0)).mean((1, 2)))
        return [round(measured[3], 6), None, *steps.round(6).tolist()]
    column = {"grid": 1, "fine": 0}[field]
    values = [
        surface_tiles.inspection(np.broadcast_to(im, patch.shape))[column]
        for im in patch
    ]
    return np.round([measured[column], *values], 6).tolist()


def location(window, box):
    x, y, w, h = window
    a, b, r, t = box
    if not (0 <= x <= a < r <= x + w and 0 <= y <= b < t <= y + h):
        raise ValueError("patch outside crop")
    return [a - x, b - y, r - x, t - y]


def generate(frames, extra=None, *, revised=None, compact=False):
    views = []
    paths = {"r5": extra or frames, "r6": revised or frames}
    for title, clip, size, window, box, field in VIEWS:
        if compact:
            window = COMPACT.get(title, window)
        mark = location(window, box)
        x, y, r, t = mark
        profiles = {}
        for key in routes():
            root = paths.get(key.split("-")[1], frames)
            images = np.stack(list(read(root / clip / size / key, window)))
            values = measure(images[:, y:t, x:r], field)
            profiles[key] = {"webp": strip(images), "rms": values}
        views.append(
            {
                "title": title,
                "clip": clip,
                "size": size,
                "field": field,
                "rect": window,
                "mark": mark,
                "profiles": profiles,
            }
        )
    return views


def render(views, origin=""):
    if origin:
        label = r"[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?"
        match = re.fullmatch(
            rf"https://{label}\.{label}\.ts\.net(?::([1-9][0-9]{{0,4}}))?/?", origin
        )
        if not match or int(match[1] or 443) > 65535:
            raise ValueError("expected a private Tailscale HTTPS origin")
    payload = {"views": views, "labels": routes(), "origin": origin.rstrip("/")}
    data = json.dumps(
        payload, ensure_ascii=False, separators=(",", ":"), allow_nan=False
    )
    template = Path(__file__).with_suffix(".html").read_text(encoding="utf-8")
    if template.count("/*replays*/null") != 1:
        raise ValueError("expected one replay placeholder in the template")
    return template.replace("/*replays*/null", data.replace("<", "\\u003c"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frames", type=Path, help="Gallery frames/original")
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--candidate", type=Path, help="Optional separate tree with jitter-r5-* frames"
    )
    parser.add_argument(
        "--revised", type=Path, help="Optional separate tree with jitter-r6-* frames"
    )
    parser.add_argument("--origin", default="")
    parser.add_argument("--compact", action="store_true")
    args = parser.parse_args()
    source = generate(
        args.frames, args.candidate, revised=args.revised, compact=args.compact
    )
    html = render(source, args.origin)
    args.output.write_text(html, encoding="utf-8")
    for view in source:
        print(
            view["title"],
            *(
                f"{name}={item['rms'][0]}"
                for name, item in view["profiles"].items()
                if name
                in (
                    "jitter-full",
                    "jitter-npu",
                    "jitter-r3-npu",
                    "jitter-r5-npu",
                    "jitter-r6-npu",
                )
            ),
        )
    print(args.output.stat().st_size, "bytes")


if __name__ == "__main__":
    main()
