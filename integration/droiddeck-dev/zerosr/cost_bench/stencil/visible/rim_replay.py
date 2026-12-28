"""Replay retained RGBA recordings or the independent reflected-camera holdout in software."""
import argparse
from contextlib import ExitStack, contextmanager
import csv
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile

import numpy as np

from rim_probe import ARMS, HERE, build, require

DIAGNOSTIC = (73, 84, 13, 7, 3, 91, 14, 62, 47, 32, 55, 66, 60, 37, 5, 18)
SETS = {
    'diagnostic': (720, DIAGNOSTIC), 'first': (720, range(96, 128)),
    'second': (720, range(128, 192)), 'large': (1080, range(192, 224)),
    'final': (1080, range(224, 256)), 'recordings': (720, None),
    'remaining': (720, tuple(i for i in range(96) if i not in DIAGNOSTIC)),
}


def sha(data):
    return hashlib.sha256(data).hexdigest()


def evidence():
    path = HERE / 'inputs.json'
    require(build.digest(path) == '9b45d1f1818d5040f95d3d8dfaf01590f260df468d802e87151339abdc14685d',
            'retained inputs')
    return json.loads(path.read_text())


@contextmanager
def renderer(program, arm, choices=ARMS):
    require(arm in choices, arm)
    driver = os.environ.get('VK_DRIVER_FILES', '')
    require(Path(driver).name in ('lvp_icd.json', 'lvp_icd.x86_64.json') and ':' not in driver,
            'set VK_DRIVER_FILES to the software ICD only')
    with subprocess.Popen([program, arm], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
        def render(a, b, reset, count):
            require(1 <= count <= 3 and a.shape == b.shape and a.dtype == b.dtype == np.uint8, 'pair')
            proc.stdin.write(struct.pack('<II', count, int(reset)))
            proc.stdin.write(a)
            proc.stdin.write(b)
            proc.stdin.flush()
            data = proc.stdout.read(count * a.nbytes)
            require(len(data) == count * a.nbytes, arm + ' short output')
            return np.frombuffer(data, 'u1').reshape(count, *a.shape)
        try:
            yield render
        finally:
            proc.stdin.close()
        require(not proc.stdout.read(1) and proc.wait() == 0, arm + ' exit')


def recordings(root):
    for name, item in evidence()['recordings'].items():
        path = root / ('games' if name.endswith('_r1') else 'footage') / name / 'truth.rgba'
        require(build.digest(path) == item['source'], name + ' frames')
        frames = np.memmap(path, dtype='u1', mode='r').reshape(item['frames'], 720, 1280, 4)
        for gap in (2, 3, 4):
            for start in range(0, len(frames) - gap, gap):
                yield (name, start, start == 0, frames[start], frames[start + gap],
                       frames[start + 1:start + gap], False)


def projected(root, reflected, h, seeds):
    # The same CPU generator is shared with the Neuron+ screen.
    require(build.digest(reflected / 'grade.cpp') == '20753eb84f778d37c55ae031b9bafd5ca9322e7114df6b0c909fba5b76a901f1',
            'camera geometry')
    info = importlib.util.spec_from_file_location('reflected', reflected / 'schedule.py')
    schedule = importlib.util.module_from_spec(info)
    info.loader.exec_module(schedule)
    textures = []
    for name, fingerprint in evidence()['textures'][str(h)].items():
        data = (root / f'{name}-{h}.rgba').read_bytes()
        require(sha(data) == fingerprint, name)
        textures.append((name, data))
    with tempfile.TemporaryDirectory() as folder:
        program = schedule.build(h, Path(folder))
        for seed in seeds:
            name, source = textures[(seed // 4) % 2]
            _, travel, roll, layer, gap = schedule.spec(seed)
            frames = schedule.render(program, h, seed, source)
            label = f'{name}_seed{seed}_v{travel}_r{roll}_k{layer}'
            a, b, gt = (np.frombuffer(x, dtype='u1').reshape(-1, h, h * 16 // 9, 4) for x in frames)
            require(len(a) == len(b) == 1 and len(gt) == gap - 1, label)
            yield label, seed, True, a[0], b[0], gt, bool(layer)


def changed(x, y):
    return x.view('u4')[:, :, 0] != y.view('u4')[:, :, 0]


def measure(x, y, truth, letters, seed=None):
    require(x.shape == y.shape == truth.shape and np.all(y[..., 3] == 255) and
            np.all(x[..., 3] == 255), 'shape or alpha')
    h, w = x.shape[:2]
    j, i = np.nonzero(changed(x, y))
    target = truth[j, i, :3].astype('i2')
    before = np.abs(x[j, i, :3] - target)
    after = np.abs(y[j, i, :3] - target)
    fixed = (before.max(1) >= 64) & (after.max(1) < 64)
    added = (before.max(1) < 64) & (after.max(1) >= 64)
    delta = after.sum(1) - before.sum(1)
    hud = ((i > w // 12) & (i < w * 5 // 6) & (j >= h * 6 // 7) & (j < h * 6 // 7 + 34) & letters)
    tile = np.bincount(i // 32 + j // 32 * ((w + 31) // 32), weights=delta)
    # Two preselected edge tiles from the reflected-camera study.
    tile_x = {73: 0, 84: 960}.get(seed)
    watch = ((j >= 640) & (j < 672) & (i // 32 == tile_x // 32)
             if h == 720 and tile_x is not None else np.zeros(len(i), dtype=bool))
    return dict(neg=int(watch.sum()), neg_delta=int(delta[watch].sum()), moved=len(delta),
                better=int((delta < 0).sum()), worse=int((delta > 0).sum()),
                fixed=int(fixed.sum()), added=int(added.sum()), delta=int(delta.sum()),
                hud=int(hud.sum()), hud_delta=int(delta[hud].sum()), hud_bad=int(added[hud].sum()),
                worst=int(tile.max(initial=0)), best=int(tile.min(initial=0)))


def temporal(x0, y0, g0, x1, y1, g1):
    # Consecutive generated frames within the same interval. Count each
    # changed coordinate just once, even if it changed in both phases.
    j, i = np.nonzero(changed(x0, y0) | changed(x1, y1))

    def rgb(x):
        return x[j, i, :3].astype('i2')
    step = rgb(g1) - rgb(g0)
    base = np.abs(rgb(x1) - rgb(x0) - step).sum(1)
    trial = np.abs(rgb(y1) - rgb(y0) - step).sum(1)
    delta = trial - base
    return dict(adj=int(delta.sum()), adj_worse=int((delta > 0).sum()), adj_better=int((delta < 0).sum()))


def screen(program, records, arms, domain, out, *, choices=ARMS):
    require(arms and 'control' not in arms and len(set(arms)) == len(arms), 'trial arms')
    expected = evidence()['recordings'] if domain == 'recordings' else {}
    ordinary = {name: hashlib.sha256() for name in expected}
    with ExitStack() as stack:
        shaders = {k: stack.enter_context(renderer(program, k, choices)) for k in ('control', *arms)}
        writer = None
        previous = None
        for name, start, reset, a, b, gt, letters in records:
            left, right = sha(a), sha(b)
            require(reset or previous == left, 'discontinuous history')
            previous = right
            results = {k: fn(a, b, reset, len(gt)) for k, fn in shaders.items()}
            for index, target in enumerate(gt):
                before = results['control'][index]
                if expected:
                    ordinary[name].update(hashlib.sha256(before[..., :3].tobytes()).digest())
                for arm in arms:
                    after = results[arm][index]
                    stats = measure(before, after, target, letters, None if expected else start)
                    stats.update(temporal(results['control'][index-1], results[arm][index-1], gt[index-1],
                                          before, after, target) if index else dict(adj=0, adj_worse=0, adj_better=0))
                    row = dict(dataset=domain, clip=name, start=start, gap=len(gt)+1, phase=index+1,
                               arm=arm, **stats, left=left, right=right, truth=sha(target),
                               baseline=sha(before), candidate=sha(after))
                    if writer is None:
                        writer = csv.DictWriter(out, list(row))
                        writer.writeheader()
                    writer.writerow(row)
            out.flush()
        require(writer is not None, 'empty replay')
        for name, data in ordinary.items():
            require(expected[name]['ordinary'] == data.hexdigest(), name + ' ordinary output')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('build', 'inputs', 'output'):
        parser.add_argument(arg, type=Path)
    parser.add_argument('domain', choices=SETS)
    parser.add_argument('--arms', nargs='+', choices=ARMS[1:], default=['flat', 'cap', 'detail'])
    parser.add_argument('--reflected', type=Path)
    args = parser.parse_args()
    height, group = SETS[args.domain]
    if group is None:
        stream = recordings(args.inputs)
    else:
        if not args.reflected:
            parser.error('--reflected is required for camera scenes')
        stream = projected(args.inputs, args.reflected, height, group)
    with args.output.open('x') as f:
        screen(args.build / 'replay' / f'fg-{height}', stream, args.arms, args.domain, f)
