"""Grade identical endpoint predictions against both possible compound rotations."""
import argparse
from contextlib import ExitStack
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import tempfile

import numpy as np

import cases
from turn_score import CANDIDATE, METRICS, REFERENCE, control_score, metrics, renderer, require, sha

PINS = {
    'paths.py': 'ec641687ab766c4cbe5d139e2a15ddb8c09bbb25476c8d951ab4eb2122cd83ac',
    'paths.json': '46f291f2dc365f32852a3e3e7de1261c1604191edcd4fa64556e414a6d144f99',
    'fixed_axis.h': '9757d9e8d3527294906188214c5f34d996094a7a7292adc7328352d47c219568',
}


def path_cases(study):
    turns = cases.fixture(study)
    for name, value in PINS.items():
        require(sha((study / 'turns' / name).read_bytes()) == value, name)
    spec = importlib.util.spec_from_file_location('paths', study / 'turns/paths.py')
    paths = importlib.util.module_from_spec(spec)
    sys.path.insert(0, str(study / 'turns'))
    try:
        spec.loader.exec_module(paths)
    finally:
        sys.path.pop(0)
    return turns, paths


def paired(folder, study, source, h, reference, candidate):
    turns, paths = path_cases(study)
    programs = dict(euler=turns.build(h, folder), fixed=paths.build_fixed(h, folder))
    score = control_score.scorer(folder)
    with ExitStack() as stack:
        base = stack.enter_context(renderer(reference / f'replay/fg-{h}', 'control', REFERENCE))
        arc = stack.enter_context(renderer(candidate / f'replay/fg-{h}', 'control', CANDIDATE))
        npu = stack.enter_context(cases.neuron(cases.build_neuron(study, h, folder), h))
        for sample, label in (('axes', 'development'), ('held', 'held')):
            saved = {r['seed']: r for r in source[sample] if r['height'] == h and r['group'] == 'combined'}
            for config, signatures in paths.schedule(h, label):
                seed, _, _, gap = config
                earlier = saved.pop(seed)
                require(signatures['euler'] == earlier['packet'], 'unexpected camera input')
                raw = paths.render(programs, h, config, signatures)
                pairs = {k: np.frombuffer(v, np.uint8).reshape(gap + 1, h, h * 16 // 9, 4) for k, v in raw.items()}
                a, b = pairs['euler'][:2]
                request = a, b, True, gap - 1
                flags, device = npu(*request)
                outputs = dict(control=base(*request), trial=arc(*request), neuron=device)
                require(flags == earlier['flags'], 'changed scalar flags')
                results = {}
                for arm, frames in outputs.items():
                    require(sha(frames) == earlier[arm], 'prediction changed')
                    for path, images in pairs.items():
                        scores = metrics(score, a, b, images[2:], frames)
                        if path == 'euler':
                            require(scores == earlier['scores'][arm], 'reference scores differ')
                        results.setdefault(path, {})[arm] = scores
                yield dict(split=sample, height=h, seed=seed, gap=gap, changed=earlier['changed'], results=results)
            require(not saved, 'incomplete path coverage')


def summarize(group):
    result = dict(pairs=len(group), changed=sum(r['changed'] for r in group))
    selected = [r for r in group if r['changed']]
    require(selected, 'missing rescues')
    result['phases'] = sum(r['gap'] - 1 for r in selected)
    pixels = sum((r['gap'] - 1) * r['height'] ** 2 * 16 // 9 for r in selected)
    for path in ('euler', 'fixed'):
        losses = []
        for row in selected:
            z = row['results'][path]
            for i, (before, after) in enumerate(zip(z['control'], z['trial'], strict=True), 1):
                worse = [field for field in METRICS if after[field] > before[field]]
                if worse:
                    losses.append([row['height'], row['seed'], i, worse])
        result[path] = dict(losses=losses)
        for arm in ('control', 'trial', 'neuron'):
            frames = [q for row in selected for q in row['results'][path][arm]]
            score = {field: sum(t[field] for t in frames) for field in METRICS}
            score['mae'] = round(score['rgb'] / (3 * pixels), 6)
            result[path][arm] = score
    result['sha256'] = hashlib.sha256(json.dumps(group, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('rows', 'study', 'reference', 'candidate'):
        parser.add_argument(key, type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    source = json.loads(args.rows.read_bytes())
    samples = []
    for h in (720, 1080):
        with tempfile.TemporaryDirectory() as folder:
            samples.extend(paired(Path(folder), args.study, source, h, args.reference, args.candidate))
    print(json.dumps({k: summarize([r for r in samples if r['split'] == k]) for k in ('axes', 'held')}, indent=2))
