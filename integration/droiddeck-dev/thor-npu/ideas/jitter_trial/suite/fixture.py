"""Prepare private replay inputs. Never distribute game captures."""
import argparse
from pathlib import Path

import numpy as np


def fold(rgb):
    v = rgb[:, :, :3].astype(np.uint32)
    y = ((v * [13933, 46871, 4732]).sum(axis=2) + 32768) // 65536
    h, w = y.shape
    return y.astype(np.uint8).reshape(h // 2, 2, w // 2, 2).transpose(0, 2, 1, 3).copy()


def resize(rgb, h, w):
    # Spatial reference for timing. No synthetic frame enters a temporal history.
    from PIL import Image
    return np.asarray(Image.fromarray(rgb).resize((w, h), Image.Resampling.BICUBIC))


def write(root, source, height, shift, frames=4):
    w = height * 16 // 9
    root.mkdir(parents=True, exist_ok=True)
    for i in range(frames):
        raw = np.fromfile(source / f'in_{i:02d}.rgba', dtype=np.uint8)
        rgba = raw.reshape(720, 1280, 4)
        if height != 720:
            rgba = resize(rgba, height, w)
        if shift:
            rgba = rgba[:, np.minimum(np.arange(w) + shift * (0, 1, 2, 1)[i%4], w - 1)]
        with (root / f'frame{i}').open('wb') as f:
            f.write(fold(rgba).tobytes())
            f.write(resize(rgba, 1080, 1920).tobytes())


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('source', type=Path)
    ap.add_argument('root', type=Path)
    ap.add_argument('--height', type=int, choices=(720, 540), default=720)
    ap.add_argument('--shift', type=int, choices=range(33), default=0)
    ap.add_argument('--frames', type=int, choices=range(4, 33), default=4)
    args = ap.parse_args()
    write(args.root, args.source, args.height, args.shift, args.frames)
