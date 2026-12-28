#!/usr/bin/env python3
"""Probe a shared source-pixel boundary at fixed 1080p. Run phase.py CHAIN9.

Change the source length from 3/5 of the output by two pixels either way.
At output index N/2 - 3 the offset from the source's integer centre is
-2.5 * in/N - 0.5, exactly -2 at 3/5. All three inputs put the same
neighbourhood there. For N=1920 the two endpoints are 0.00521 pixels apart.
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

import numpy as np


def chart(width, height, vertical):
    """Two steps, three thin strokes, stripes, checker and diagonal wire."""
    length, span = (height, width) if vertical else (width, height)
    x = np.arange(length)[None, :] - length // 2 + 2
    y = np.arange(span // 8)[:, None]
    bands = [x >= 0, x > 0, x == 0, x == -1, x == 1, x % 2 == 0,
             (x + y) % 2 == 0, (x + y) % 7 == 0]
    mask = np.concatenate([np.broadcast_to(b, (len(y), length)) for b in bands])
    rgba = np.full((height, width, 4), 255, np.uint8)
    rgba[..., :3] = np.where(mask.T if vertical else mask, 200, 55)[..., None]
    return rgba


def probe(chain, vertical, args, reference=None, sharp=0):
    lines = []
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        (work / 'labels.txt').write_text('0 0 0 0\n')
        for delta in (-2, 0, 2):
            w, h = (1152, 648 + delta) if vertical else (1152 + delta, 648)
            pixels = chart(w, h, vertical)
            pixels.tofile(work / 'in.rgba')
            if reference:
                # Every channel of the chart has the same intensity.
                with (work/'answers').open('wb') as f:
                    subprocess.run([reference, str(w), str(h), '1920', '1080', str(sharp)],
                                   input=pixels[:, :, 0].tobytes(), stdout=f, check=True)
            run = subprocess.run([chain, 'in.rgba', 'labels.txt', 'out.rgba', f'size={w}x{h}',
                                  'out=1920x1080', *args], cwd=work, check=True,
                                 stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            if reference and b'Replayed 1 aligned knot frames.' not in run.stderr:
                raise RuntimeError("chain skipped the NPU response")
            out = np.fromfile(work / 'out.rgba', np.uint8).reshape(1080, 1920, 4)
            line = out[537, :, 0] if vertical else out[:, 957, 0]
            # Exclude where two test bands meet.
            lines.append(line.reshape(8, -1)[:, 10:-10].astype(int))
    return np.ptp(lines, axis=0).max(axis=1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('chain', type=Path)
    parser.add_argument('--sharp', type=int, nargs='+', default=[0, 20, 75, 100])
    route = parser.add_mutually_exclusive_group()
    route.add_argument('--reference', type=Path, help='test HTP quantization through the knots_ref executable')
    route.add_argument('--grid', action='store_true', help='use grid=any in place of mode 9')
    parser.add_argument('--check', action='store_true', help='fail on a visible step at a cell edge')
    a = parser.parse_args()
    failed = False
    for sharp in a.sharp:
        args = ['temporal=0', 'grid=any', f'sharp={sharp / 100:.2f}'] if a.grid else [f'stock=9:{sharp}']
        if not 0 <= sharp <= 100:
            parser.error("invalid sharpening percentage")
        if a.reference:
            args = ['knots=answers', f'sharp={sharp / 100:.2f}']
        for vertical in (False, True):
            peaks = probe(a.chain.resolve(), vertical, args, a.reference.resolve() if a.reference else None, sharp)
            print('y' if vertical else 'x', *args, 'peak spread in levels', *peaks, flush=True)
            # Allow interpolation and byte rounding over the finite step.
            failed |= bool(peaks[:6].max() > 3 or peaks[6:].max() > 5)
    if a.check and failed:
        raise SystemExit('discontinuous response at a source pixel boundary')


if __name__ == '__main__':
    main()
