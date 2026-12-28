#!/usr/bin/env python3
"""Layer and stroke controls with exact endpoints, including an ambiguous repeat."""
import argparse
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

import numpy as np

from run import COLUMNS, build


def texture(h, seed, high):
    rng = np.random.default_rng(seed)
    w = h * 16 // 9
    if high:
        return rng.integers(16, 232, (h, w, 3), dtype='u1')
    # Several spatial scales, low enough contrast for lettering to stand out.
    def patch(step):
        shape = ((h + step - 1) // step, (w + step - 1) // step, 1)
        return rng.integers(0, 40, shape, dtype='u1').repeat(step, 0).repeat(step, 1)[:h, :w]
    return 40 + patch(29) + patch(7) + rng.integers(0, 12, (h, w, 3), dtype='u1')


def scrolling(h, background, t, kind):
    w = h * 16 // 9
    image = np.full((h, w, 4), 255, dtype='u1')
    ids = np.ones((h, w), dtype='u1')
    rgb = image[:, :, :3]
    rgb[:] = np.roll(background, 6 * t, axis=1)
    if kind in ('repeat', 'alternate'):
        # A texture with two different, equally exact displacements of
        # -12 and +28 per two observations. Keep the surrounding layers
        # independent so the entire frame has no single scroll velocity.
        rows = slice(h // 3 + 9, 2 * h // 3 + 9)
        period = 40
        rate = -6 if kind == 'repeat' else 14
        rgb[rows] = background[rows][:, (np.arange(w) - t * rate) % period]
        ids[rows] = 3
        rgb[2 * h // 3 + 9:] = np.roll(background[2 * h // 3 + 9:], (t, -3 * t), axis=(0, 1))
    if kind == 'strip':
        rgb[:h // 4] = (69, 118, 137)
        rows = slice(h // 3, h // 3 + 96)
        rgb[rows] = np.roll(background[rows], 3 * t, axis=1)
        ids[rows] = 3
    if kind in ('sprite', 'both'):
        y, x = np.ogrid[:79, :133]
        mask = (x + 3 * y) % 13 < 7
        left, top = w // 2 - 3 * t, h // 2 + t
        rows, cols = slice(top, top + 79), slice(left, left + 133)
        rgb[rows, cols][mask] = background[:79, :133][mask]
        ids[rows, cols][mask] = 4
    if kind in ('panel', 'both'):
        top, left = h // 4 + 3, w // 5 + 3
        rows, cols = slice(top, top + 128), slice(left, left + 208)
        y, x = np.ogrid[:128, :208]
        rgb[rows, cols] = np.where(((x + y) % 2)[..., None], [224, 237, 244], [11, 20, 43])
        ids[rows, cols] = 6
    return image, ids


def lettering(h, background, t, kind):
    w = h * 16 // 9
    image = np.full((h, w, 4), 255, dtype='u1')
    ids = np.ones((h, w), dtype='u1')
    rgb = image[:, :, :3]
    camera = 6 * (abs(t - 8) if kind == 'reverse' else t)
    rgb[:] = np.roll(background, camera, axis=1)
    if kind in ('jitter', 'phase'):
        offset = (1, 0) if t % 4 < 2 else (0, -1)
        rgb[:] = (3 * rgb.astype('u2') + np.roll(rgb, offset, axis=(0, 1)) + 2) // 4

    # Varying stroke widths and mixed opacity are common in a small
    # antialiased readout. The broken bars can also be ordinary scenery.
    if kind in ('tally', 'moving_tally', 'ticker_tally', 'phase'):
        shift = {'ticker_tally': 128 * t, 'moving_tally': 3 * t}.get(kind, 0)
        for i, top in enumerate((68, 228, 404, h - 276, h - 100)):
            y, x = np.ogrid[:16, :w - 194]
            x = (x + shift + 48 * i) % 256
            # Two stems, one crosspiece, a hook and a dot.
            d = np.maximum(np.abs(x - 56.5), np.abs(y - 8.) - 5.)
            d = np.minimum(d, np.maximum(np.abs(x - 68.5), np.abs(y - 6.) - 4.))
            d = np.minimum(d, np.maximum(np.abs(y - 7.75), np.abs(x - 62) - 6))
            d = np.minimum(d, np.maximum(np.abs(y - 2.25), np.abs(x - 66) - 2.))
            d = np.minimum(d, np.maximum(np.abs(x - 68.), np.abs(y - 13)))
            weight = np.clip((1.45 + .16 * i) - d, 0., 1.) * (.62 + .055 * i)
            box = np.s_[top:top + 16, 97:w - 97]
            color = 255
            rgb[box] = np.rint(rgb[box] + (color - rgb[box].astype('i2')) * weight[..., None])
            ids[box][weight > 0] = 6 if kind in ('tally', 'phase') else 3
        return image, ids

    # Four repeating rows of thin, antialiased marks at different heights,
    # opacities and subpixel positions. No fonts or prerecorded images.
    # 'ticker' moves by exactly one period per observed pair. Its real
    # observations equal 'fixed' at all times, yet every hidden target differs.
    shift = {'ticker': 56 * t, 'moving': 3 * t}.get(kind, 0)
    for i, top in enumerate((73, 219, h - 226, h - 98)):
        y, x = np.ogrid[:32, :w - 194]
        x = (x + shift + 17 * i) % 112
        d = np.minimum(np.abs(x - 32.25), np.abs(x - 44.25))
        vertical = np.maximum(d, np.abs(y - 15) - 9)
        arm = np.maximum(np.abs(x - 38) - 6, np.abs(y - 15.5))
        foot = np.maximum(np.abs(x - 43) - 4, np.abs(y - 24.25))
        dist = np.minimum(np.minimum(vertical, arm), foot)
        if kind == 'count':
            dist = np.minimum(dist, np.maximum(np.abs(x - 38) - 6, np.abs(y - 6 - (t // 2) % 3)))
        weight = np.clip((1.85 + .23 * i) - dist, 0., 1.) * (.72 + i * .075)
        box = np.s_[top:top + 32, 97:w - 97]
        color = 242 if i % 2 == 0 else 8
        rgb[box] = np.rint(rgb[box] + (color - rgb[box].astype('i2')) * weight[..., None])
        ids[box][weight > 0] = 6 if kind in ('fixed', 'jitter', 'reverse', 'count') else 3
    return image, ids


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('policy', choices=('layers', 'strokes'))
    parser.add_argument('adaptive', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--height', type=int, choices=(720, 1080), nargs='+')
    parser.add_argument('--seed', type=int, default=50773)
    args = parser.parse_args()
    strokes = args.policy == 'strokes'
    heights = args.height or ([1080] if strokes else [720, 1080])
    if len(heights) != len(set(heights)) or (strokes and heights != [1080]):
        parser.error('choose distinct heights, only 1080 for strokes')
    if args.output.exists() or not args.output.parent.is_dir():
        parser.error('choose a new output file')
    groups = (('fixed', 'ticker', 'moving', 'jitter', 'reverse', 'count',
               'tally', 'ticker_tally', 'moving_tally', 'phase') if strokes else
              ('base', 'panel', 'sprite', 'both', 'strip', 'repeat', 'alternate'))
    generate = lettering if strokes else scrolling
    with TemporaryDirectory(prefix='resident-policy-') as name:
        folder = Path(name)
        table, rgba, labels = (folder / n for n in ('table.csv', 'clip.rgba', 'labels'))
        with table.open('x') as out:
            print(COLUMNS, file=out, flush=True)
            for h in heights:
                score = build(args.adaptive, args.adaptive, h, folder, args.policy)
                background = texture(h, args.seed, not strokes)
                count = 17 if strokes else 9
                for kind in groups:
                    with rgba.open('wb') as pixels, labels.open('wb') as regions:
                        for t in range(count):
                            frame, ids = generate(h, background, t, kind)
                            if kind in ('ticker', 'ticker_tally', 'alternate'):
                                stationary = {'ticker': 'fixed', 'ticker_tally': 'tally',
                                              'alternate': 'repeat'}[kind]
                                other, _ = generate(h, background, t, stationary)
                                if np.array_equal(frame, other) != (t % 2 == 0):
                                    raise AssertionError('ambiguous control is invalid')
                            frame.tofile(pixels)
                            ids.tofile(regions)
                    for gap in ([2] if strokes else [2, 3, 4]):
                        subprocess.run([score, kind, str(count), str(gap), '70', rgba, labels, '-', '-',
                                        args.policy], check=True, stdout=out)
        with table.open('rb') as src, args.output.open('xb') as dst:
            shutil.copyfileobj(src, dst)


if __name__ == '__main__':
    main()
