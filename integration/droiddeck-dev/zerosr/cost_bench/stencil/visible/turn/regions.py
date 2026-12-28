"""Rescore every repair with fixed-axis and Euler paths, disjoint spatial bins and local losses."""
import argparse
from contextlib import ExitStack
import ctypes
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np

import cases
from timing import shifted
from trajectory import path_cases
from turn_score import CANDIDATE, METRICS, control_score, metrics, renderer, require, sha

BINS = ('center', 'middle', 'sides', 'corners')
FIELDS = ('pixels', 'old', 'new', 'grad_old', 'grad_new', 'severe_old', 'severe_new',
          'fixed', 'introduced', 'tiles_worse', 'tiles_better')


def evaluator(folder):
    library = folder / 'regions.so'
    subprocess.run(['g++', '-O3', '-std=c++17', '-shared', '-fPIC', Path(__file__).with_suffix('.cpp'),
                    '-o', library], check=True)
    call = ctypes.CDLL(str(library)).regions
    call.restype = None
    contiguous = np.ctypeslib.ndpointer
    call.argtypes = [ctypes.c_int] * 2 + [contiguous(dtype=np.uint8, ndim=3, flags='C_CONTIGUOUS')] * 3 + [
        contiguous(dtype=np.uint64, ndim=2, flags='C_CONTIGUOUS')]

    def score(old, new, truth):
        h, w, c = old.shape
        require(new.shape == old.shape == truth.shape and c == 4 and 0 < h * w < 2**28, 'frame shape')
        bins = np.zeros((len(BINS), len(FIELDS)), dtype=np.uint64)
        call(w, h, old, new, truth, bins)
        return {zone: dict(zip(FIELDS, map(int, row), strict=True)) for zone, row in zip(BINS, bins, strict=True)}
    return score


def measure(source, study, textures, candidate, folder):
    _, paths = path_cases(study)
    grade, score = evaluator(folder), control_score.scorer(folder)
    for h in (720, 1080):
        signed = {cfg[0]: sig for label in ('development', 'held') for cfg, sig in paths.schedule(h, label)}
        with ExitStack() as stack:
            arc = stack.enter_context(renderer(candidate / f'replay/fg-{h}', 'control', CANDIDATE))
            cpu = stack.enter_context(cases.neuron(cases.build_neuron(study, h, folder), h))
            for name, table in source.items():
                for row in table:
                    if row['height'] != h or not row['changed']:
                        continue
                    require(row['cut'] and row.get('reset', True), 'unexpected repair')
                    a, b, intervals = shifted(row, folder, study, textures, 0)
                    aa, bb, alternate = shifted(row, folder, study, textures, 'fixed')
                    require(np.array_equal(a, aa) and np.array_equal(b, bb), 'changed endpoints')
                    require([sha(a), sha(b)] == row['endpoints'], 'source identity')
                    seed, gap = row['seed'], row['gap']
                    flags, neuron = cpu(a, b, True, gap - 1)
                    require(flags == row['flags'], 'scalar flags')
                    images = dict(control=np.stack([b]*(gap-1)), trial=arc(a, b, True, gap-1), neuron=neuron)
                    require(all(sha(image) == row[k] for k, image in images.items()), 'changed renderer output')
                    for kind, truth in [('euler', intervals), ('fixed', alternate)]:
                        digest = hashlib.sha256(bytes((gap, seed)))
                        for frame in (a, b, truth):
                            digest.update(frame)
                        if kind == 'euler':
                            require(digest.hexdigest() == row['packet'], 'unmatched recipe')
                        if row['group'] == 'combined':
                            require(digest.hexdigest() == signed[seed][kind], 'fixed-axis reference')
                        values = {k: metrics(score, a, b, truth, v) for k, v in images.items()}
                        if kind == 'euler':
                            require(all(row['scores'][k] == value for k, value in values.items()), 'source metric')
                        for i, (old, new, target) in enumerate(zip(images['control'], images['trial'], truth, strict=True)):
                            bins = grade(old, new, target)
                            for key, ref, arm in [('old', 'rgb', 'control'), ('new', 'rgb', 'trial'),
                                                  ('grad_new', 'gradient', 'trial'), ('severe_new', 'severe', 'trial')]:
                                require(sum(q[key] for q in bins.values()) == values[arm][i][ref], key)
                            yield dict(path=kind, packet=digest.hexdigest(), group=row['group'], seed=seed, height=h,
                                       gap=gap, phase=i+1, split=name, zones=bins,
                                       scores={arm: q[i] for arm, q in values.items()})


def summarize(rows):
    def stats(values):
        pixels = sum(row['height']**2 * 16 // 9 for row in values)
        losses = []
        for r in values:
            z = r['scores']
            worse = [k for k in METRICS if z['trial'][k] > z['control'][k]]
            if worse:
                losses.append([r['height'], r['group'], r['seed'], r['phase'], worse])
        result = dict(phases=len(values), losses=losses)
        for key in ('control', 'trial', 'neuron'):
            scores = [v['scores'][key] for v in values]
            metrics = {k: sum(q[k] for q in scores) for k in METRICS}
            result[key] = dict(**metrics, mae=round(metrics['rgb'] / (3*pixels), 6))
        return result

    summary = {}
    for name in ('euler', 'fixed'):
        selected = [r for r in rows if r['path'] == name]
        require(len(selected) == 125, 'incomplete phase coverage')
        part = stats(selected)
        part['zones'] = {}
        for zone in BINS:
            bins = [r['zones'][zone] for r in selected]
            values = {key: sum(q[key] for q in bins) for key in FIELDS}
            for key in ('old', 'new'):
                values[key + '_mae'] = round(values[key] / (3*values['pixels']), 6)
            for key in ('', 'grad_', 'severe_'):
                values[key + 'losses'] = sum(q[key+'old'] < q[key+'new'] for q in bins)
            part['zones'][zone] = values
        part['groups'] = {k: stats([r for r in selected if r['group'] == k]) for k in sorted({r['group'] for r in selected})}
        summary[name] = part
    summary['sha256'] = sha(json.dumps(rows, sort_keys=True, separators=(',', ':')).encode())
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('rows', 'study', 'textures', 'candidate'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    parser.add_argument('--detail', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        results = list(measure(json.loads(args.rows.read_text()), args.study, args.textures, args.candidate, Path(tmp)))
    if args.detail:
        with args.detail.open('x') as output:
            json.dump(results, output)
    print(json.dumps(summarize(results), indent=2))
