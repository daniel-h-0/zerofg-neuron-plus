"""Compare two resolves with fixed and changing UI on the same rendered world."""

import argparse
from pathlib import Path

import numpy as np

from compare import Replay


# Output-space locations align to source texel boundaries at both scales.
LAYOUT = (
    ("caption", 78, 78, (253, 241, 228)),
    ("dark", 264, 186, (24, 30, 36)),
    ("small", 396, 336, (200, 222, 242)),
    ("faint", 546, 30, (211, 195, 178)),
    ("north", 720, 144, (255, 247, 233)),
    ("tally", 888, 114, (229, 170, 110)),
)


def masks(glyphs, height):
    entries = {}
    for label, top, left, color in LAYOUT:
        with np.load(glyphs / str(height) / (label + ".npz"), allow_pickle=False) as data:
            delta = data["rgb"].astype("i2") - data["clean"]
        if delta.ndim != 4 or delta.shape[0] != 24 or delta.shape[-1] != 3:
            raise ValueError(f"unexpected paired archive dimensions for {label}")
        opacity = np.abs(delta).max(axis=-1).astype("f").clip(0, 160) / 160
        y, x = top * height // 1080, left * height // 1080
        box = np.s_[y:y + opacity.shape[1], x:x + opacity.shape[2]]
        entries[label] = (opacity, box, np.asarray(color, dtype="f"))
    return entries


def paint(image, regions, t):
    for opacity, box, color in regions.values():
        alpha = opacity[t, ..., None]
        pixels = image[box][..., :3]
        pixels[:] = np.rint(pixels * (1 - alpha) + color * alpha)


def halo(active):
    pad = np.pad(active, 2)
    h, w = active.shape
    return np.logical_or.reduce([pad[y:y+h, x:x+w] for y in range(5) for x in range(5)])


def source(path, height, count):
    width = height * 16 // 9
    if path.stat().st_size != count * width * height * 4:
        raise ValueError(f"unexpected RGBA input size at {path.name}")
    return np.memmap(path, dtype="u1", mode="r", shape=(count, height, width, 4))


def evaluate(runner, renders, glyphs, h, changing):
    # Input 0 is phase 1 in this fixture. The high-resolution world is phase independent.
    scene = source(renders / f"clip_still_{h}_rgss4" / "input.rgba", h, 24)
    target = source(renders / "truth_still_1080.rgba", 1080, 1)[0]
    low = masks(glyphs, h)
    high = masks(glyphs, 1080)
    residual = np.full((1080, 1920), 128, dtype="u1")
    sequence = list(range(24)) if changing else [5] * 12
    selected = {label: halo(np.max(v[0][sequence], axis=0) > .08)
                for label, v in high.items()}
    if not all(np.any(reg) for reg in selected.values()):
        raise ValueError("empty ink mask")
    errors = {label: [] for label in selected}
    history = np.empty((8, h, h * 16 // 9, 4), dtype="u1")
    for i, t in enumerate(sequence):
        newest = history[i % 8]
        newest[:] = scene[i]
        paint(newest, low, t)
        if i < 7:
            continue
        frames = history[(i - np.arange(8)) % 8]
        _, gate, outputs, _ = runner.test(frames, residual, side=0, phase=i + 1)
        if np.any(gate[:, 0]):
            raise ValueError("expected local motion only")
        truth = target.copy()
        paint(truth, high, t)
        for label, keep in selected.items():
            box = high[label][1]
            diff = outputs[:, *box, :3][:, keep].astype("i2") - truth[box][keep, :3]
            errors[label].append(diff)
    for label, frames in errors.items():
        err = np.asarray(frames, dtype="f")
        # For fixed overlays the first output only closes the previous phase cycle.
        sample = err if changing else err[1:]
        mae = np.abs(sample).mean(axis=(0, 2, 3), dtype=np.float64)
        drift = np.sqrt((np.diff(err, axis=0) ** 2).mean(axis=(0, 2, 3), dtype=np.float64))
        p95 = np.percentile(np.abs(sample), 95, axis=(0, 2, 3))
        mode = "changing" if changing else "fixed"
        print(f"{h:4} {mode:8} {label:7} {sample.shape[0]:2} {sample.shape[2]:6}",
              *(f"{n:7.3f}" for n in (*mae, *drift, *p95)), flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("exe", type=Path)
    p.add_argument("base", type=Path)
    p.add_argument("candidate", type=Path)
    p.add_argument("renders", type=Path)
    p.add_argument("glyphs", type=Path)
    p.add_argument("--gpu", type=int, default=0)
    args = p.parse_args()
    print("size mode     label   n  pixels    maeA    maeB   jumpA   jumpB    p95A    p95B")
    for h in (540, 720):
        dims = (h * 16 // 9, h, 1920, 1080)
        with Replay(args.exe, args.gpu, dims, "rgba", args.base, args.candidate) as runner:
            for changing in (False, True):
                evaluate(runner, args.renders, args.glyphs, h, changing)


if __name__ == "__main__":
    main()
