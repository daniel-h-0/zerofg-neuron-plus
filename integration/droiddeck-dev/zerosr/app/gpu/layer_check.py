#!/usr/bin/env python3
"""Compare the opt-in repair with a separate fast build using matched Vulkan fixtures."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import re
import tempfile

import numpy as np

from check_gpu_shaders import verify_linked
from export_zerofg import verify_tree
from quality_check import H, W, background, compile_check, make_cases, neighbors, render


ELIGIBLE = {'diamonds', 'aperture', 'center', 'slats'}


def cases():
    """Leave the intermediate images entirely outside both Vulkan runs."""
    scene = background(1261)
    y, x = np.ogrid[:H, :W]

    def pair_frame(t, clipped):
        frame = np.full((H, W, 4), 255, 'u1')
        frame[..., :3] = scene[48-2*t:48-2*t+H, 384+3*t:384+3*t+W]
        if clipped:
            u, v = x + 4*t, y + 26 - t
            cover = ((u + (v//31)*11 + 19) % 41 < 17) | (v % 31 < 6)
            cover &= (x >= W//8+11) & (x < W*5//8-3)
        else:
            cover = abs((x-3*t) % 42-21) + abs((y+2*t) % 38-19) < 20
        frame[cover] = [13, 17, 32, 255]
        return frame

    for n in (2, 3, 4):
        yield 'diamonds', [pair_frame(t, False) for t in range(n+1)]
        yield 'aperture', [pair_frame(t, True) for t in range(n+1)]
    for name, frames in make_cases():
        if name in {'center', 'slats', 'covered_edit', 'stopped', 'fast', 'periodic_forward',
                    'periodic_reverse', 'panel', 'wide_edit', 'exposure', 'flash_recover'}:
            yield name, frames


def count(mask):
    return int(np.count_nonzero(mask))


def measure(old, new, target):
    """Attribute an isolated severe error to a changed pixel or a cleared neighbor."""
    ref = target[..., :3].astype(np.int16)
    a, b = abs(old - ref), abs(new - ref)
    delta = (b-a).sum(axis=2)
    bad_a, bad_b = a.max(axis=2) >= 64, b.max(axis=2) >= 64
    isolated_a, isolated_b = bad_a & ~neighbors(bad_a), bad_b & ~neighbors(bad_b)
    changed = np.any(old != new, axis=2)
    tiles = np.add.reduceat(np.add.reduceat(delta, np.arange(0, delta.shape[0], 32), 0),
                            np.arange(0, delta.shape[1], 32), 1)
    return dict(changed=count(changed), delta_rgb=int(delta.sum()),
                fixed=count(bad_a & ~bad_b), introduced=count(~bad_a & bad_b),
                isolated_delta=count(isolated_b)-count(isolated_a),
                isolated_unchanged=count(~isolated_a & isolated_b & ~changed),
                worse_rgb=count(delta > 0), worse_max=count(b.max(axis=2) > a.max(axis=2)),
                tiles_worse=count(tiles > 0))


def assess(old, new, truth, first, last):
    """One pair is compatible with continued motion, a late start and a sudden stop."""
    metrics = measure(old, new, truth)
    if (metrics['worse_rgb'] or metrics['worse_max'] or metrics['introduced']
            or metrics['tiles_worse'] or (metrics['changed'] and metrics['delta_rgb'] >= 0)):
        raise ValueError(f'Hidden target regression {metrics}')
    for name, endpoint in (('late', first), ('stopped', last)):
        alternate = measure(old, new, endpoint)
        if alternate['worse_rgb'] or alternate['worse_max']:
            raise ValueError(f'{name} endpoint regression {alternate}')
        metrics[name + '_fixed'] = alternate['fixed']
    return metrics


def build(folder, tmp, repair):
    config = (folder / 'CMakeCache.txt').read_text()
    fg = Path(re.search(r'^FG_DIR:(?:FILEPATH|PATH)=(.+)$', config, re.M)[1])
    pin = json.loads(Path(__file__).with_name('zerofg.json').read_text())
    verify_tree(fg, pin, patched=True, layer_repair=repair)
    library = folder / 'zerofg/libzerofg.a'
    digest = hashlib.sha256(library.read_bytes()).hexdigest()
    # Neither arm installs the camera readback instrumentation.
    binary = compile_check(folder, tmp, 'repair' if repair else 'fast')
    return binary, digest, library, fg


def run(fast, repair):
    with tempfile.TemporaryDirectory(dir=repair) as temp:
        a, first_hash, first, _ = build(fast, Path(temp), False)
        b, second_hash, second, root = build(repair, Path(temp), True)
        verify_linked(root, second, first)
        for compat in (False, True):
            changed = fixed = total = 0
            wins = set()
            for name, frames in cases():
                warm = name == 'flash_recover'
                controls = render(a, frames, compat, warm)[0]
                results = render(b, frames, compat, warm)[0]
                for phase, (old, new, truth) in enumerate(zip(controls, results, frames[1:-1], strict=True), 1):
                    key = dict(backend='Compat' if compat else 'Auto', case=name,
                               factor=len(frames)-1, phase=phase)
                    total += 1
                    if name not in ELIGIBLE and not np.array_equal(old, new):
                        raise ValueError(f'Unexpected intervention {key}')
                    try:
                        row = assess(old, new, truth, frames[0], frames[-1])
                    except ValueError as exc:
                        raise ValueError(f'{key} {exc}') from exc
                    changed += int(row['changed'] > 0)
                    fixed += row['fixed']
                    if row['fixed']:
                        wins.add(name)
                    yield dict(**key, **row, fast=first_hash, repair=second_hash,
                               fast_rgb=hashlib.sha256(old.tobytes()).hexdigest(),
                               repair_rgb=hashlib.sha256(new.tobytes()).hexdigest())
            if wins != ELIGIBLE:
                raise ValueError(f'Missing positive controls for {key["backend"]} {sorted(ELIGIBLE - wins)}')
            print(key['backend'], total, 'targets,', changed, 'changed,', fixed, 'severe fixed')


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Run without -O to keep the Vulkan validation checks active')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('fast', type=Path)
    parser.add_argument('repair', type=Path)
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    rows = list(run(args.fast.resolve(), args.repair.resolve()))
    if args.report:
        with args.report.open('w', newline='') as report:
            writer = csv.DictWriter(report, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
