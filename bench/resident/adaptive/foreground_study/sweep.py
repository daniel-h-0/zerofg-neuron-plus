#!/usr/bin/env python3
"""Replay synthetic foreground motion, ambiguous patterns and covered edits offline."""
import argparse
from collections import Counter
import csv
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

from run import COLUMNS, HERE, build

OCCLUSION = ('slats', 'glass', 'faint', 'cross', 'parallax', 'blind')
STEPS = 12


def scenarios(groups, gap):
    for kind in groups:
        if kind in ('lattice', 'edit'):
            for shape in (0, 1, 2):
                yield kind, shape, 0
            continue
        if kind in ('glide', 'early', 'late'):
            for x, y in ((-11, -5), (-3, 2), (5, -7), (6, 5), (9, 12), (14, 1)):
                yield kind, x, y
            continue
        if kind in ('stripes', 'stripe_edit'):
            for shape in range(4 if kind == 'stripes' else 1):
                yield kind, shape, 0
            continue
        if kind == 'reverse':
            for x, y in ((-7, 2), (3, -3), (8, 0), (12, -4)):
                yield kind, x, y
            continue
        if kind == 'yaw' and gap == 2:
            for y in (0, 2, -4, 6, 10):
                for x in range(-16, 17):
                    if (y and x in (0, 2, 4, -4)) or (not y and (abs(x) <= 6 or x % 2 == 0)):
                        yield kind, x, y
        else:
            for x in (0, -2, 4, -8, 6, 8, 14):
                yield kind, x, 0


def generate(root, folder, height):
    exe = folder / f'generate-{height}'
    subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-ffunction-sections', '-Wl,--gc-sections', f'-DRESIDENT_HEIGHT={height}',
                    '-I', root, HERE / 'generate.cpp', '-o', exe], check=True)
    return exe


def generate_occlusion(folder, height):
    exe = folder / f'occlusion-{height}'
    subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-O3', '-Wall', '-Wextra', '-Werror',
                    f'-DRESIDENT_HEIGHT={height}', HERE / 'occlusion.cpp', '-o', exe], check=True)
    return exe


def validate(table, heights, groups, gaps, occlusion=(), variants=()):
    expected = Counter((h, f'{kind}_{x}_{y}', gap, 0, phase)
                       for h in heights for gap in gaps
                       for kind, x, y in scenarios(groups, gap)
                       for phase in range(1, gap))
    expected.update((h, f'test_{kind}_{h}_{v}', gap, start, phase)
                    for h in heights for kind in occlusion for v in variants
                    for gap in gaps for start in range(0, STEPS, gap) for phase in range(1, gap))
    with table.open() as stream:
        actual = Counter((int(row['height']), row['clip'], int(row['gap']),
                          int(row['start']), int(row['phase']))
                         for row in csv.DictReader(stream)
                         if row['arm'] == 'candidate' and row['zone'] == '-1')
    if actual != expected:
        raise RuntimeError('missing or unexpected candidate results')


def remember(known, key, source, size, gap):
    # All three paths have identical observations. A duplicate set
    # of hidden targets would make the ambiguity control ineffective.
    with source.open('rb') as stream:
        first = stream.read(size)
        interior = stream.read((gap - 1) * size)
        last = stream.read(size)
        if len(last) != size or stream.read(1):
            raise RuntimeError('incorrect motion control length')
    observed = hashlib.sha256(first + last).digest()
    hidden = hashlib.sha256(interior).digest()
    reference, seen = known.setdefault(key, (observed, set()))
    if reference != observed or hidden in seen:
        raise RuntimeError('invalid trajectory counterexample')
    seen.add(hidden)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    groups = ('yaw', 'camo', 'panel', 'lattice', 'edit')
    parser.add_argument('reference', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--candidate', type=Path, default=HERE.parent)
    extra = ('reverse', 'glide', 'late', 'early', 'stripes', 'stripe_edit')
    parser.add_argument('--set', nargs='+', choices=(*groups, *extra, *OCCLUSION), default=groups, dest='groups')
    parser.add_argument('--variant', nargs='+', choices=range(8), type=int,
                        help='occlusion variants only, 0–3 original (default), 4–7 alternate')
    parser.add_argument('--height', nargs='+', type=int, choices=(720, 1080), default=(720, 1080))
    parser.add_argument('--gap', nargs='+', type=int, choices=(2, 3, 4), default=(2, 3, 4))
    parser.add_argument('--consumers', choices=('reference', 'candidate'))
    args = parser.parse_args()
    if args.output.exists() or not args.output.parent.is_dir():
        parser.error('choose a new output file')
    occlusion = [kind for kind in args.groups if kind in OCCLUSION]
    if args.variant and not occlusion:
        parser.error('--variant requires at least one occlusion set')
    variants = args.variant or range(4)
    simple = [kind for kind in args.groups if kind not in OCCLUSION]
    for values in (args.height, args.gap, args.groups, variants):
        if len(values) != len(set(values)):
            parser.error('duplicate selection')
    with TemporaryDirectory(prefix='resident-sweep-') as name:
        folder = Path(name)
        table, rgba, ids = (folder / n for n in ('table.csv', 'clip.rgba', 'labels'))
        with table.open('x') as out:
            print(COLUMNS, file=out, flush=True)
            trajectories = {}
            for height in args.height:
                rgba.unlink(missing_ok=True)
                ids.unlink(missing_ok=True)
                score = build(args.reference, args.candidate, height, folder)
                if occlusion:
                    create = generate_occlusion(folder, height)
                    for kind in occlusion:
                        for v in variants:
                            subprocess.run([create, kind, str(v), str(STEPS), rgba, ids], check=True)
                            for gap in args.gap:
                                cmd = [score, f'test_{kind}_{height}_{v}', str(STEPS+1), str(gap),
                                       '70', rgba, ids, '-', '-']
                                if args.consumers:
                                    cmd.append(args.consumers)
                                subprocess.run(cmd, stdout=out, check=True)
                            rgba.unlink()
                            ids.unlink()
                if not simple:
                    continue
                create = generate(args.reference, folder, height)
                for gap in args.gap:
                    for kind, x, y in scenarios(simple, gap):
                        subprocess.run([create, kind, str(gap), str(x), str(y), rgba, ids], check=True)
                        if kind in ('glide', 'early', 'late'):
                            remember(trajectories, (height, gap, x, y), rgba,
                                     height * (height * 16 // 9) * 4, gap)
                        cmd = [score, f'{kind}_{x}_{y}', str(gap + 1), str(gap), '70', rgba, ids, '-', '-']
                        if args.consumers:
                            cmd.append(args.consumers)
                        subprocess.run(cmd, stdout=out, check=True)
        validate(table, args.height, simple, args.gap, occlusion, variants)
        with table.open('rb') as src, args.output.open('xb') as dst:
            shutil.copyfileobj(src, dst)


if __name__ == '__main__':
    main()
