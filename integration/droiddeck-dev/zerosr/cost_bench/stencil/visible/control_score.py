"""Endpoint, timing and gradient controls for the signed visible-edge GPU replay."""
import argparse
import ctypes
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import seam
from rim_replay import recordings, renderer, require, sha
from chain import inputs, samples, verify

FIELDS = ('rgb', 'severe', 'gradient', 'bad_gradient', 'temporal', 'bad_temporal', 'amplitude', 'reference')


def scorer(folder):
    library = folder / 'error.so'
    subprocess.run(['g++', '-std=c++17', '-O3', '-fPIC', '-shared', HERE / 'control_error.cpp',
                    '-o', library], check=True)
    fn = ctypes.CDLL(str(library)).evaluate
    fn.restype = None
    types = np.ctypeslib.ndpointer
    fn.argtypes = [ctypes.c_int] * 3 + [types(dtype=np.uint8, ndim=3, flags='C_CONTIGUOUS')] * 6 + [
        types(dtype=np.uint64, ndim=1, flags='C_CONTIGUOUS')]

    def measure(last, *frames):
        h, w, channels = frames[0].shape
        require(channels == 4 and 0 < w * h < 2 ** 28 and len(frames) == 6 and
                all(f.shape == frames[0].shape for f in frames), 'invalid RGBA8 pair')
        out = np.zeros(len(FIELDS), np.uint64)
        fn(w, h, last, *frames, out)
        return dict(zip(FIELDS, map(int, out), strict=True))
    return measure


def controls(a, b, phase, gap):
    require(1 <= phase < gap <= 4, 'factor')
    # Nearest favors the earlier real at a tie. Blend in stored byte codes.
    mix = (a.astype(np.uint16) * (gap - phase) + b.astype(np.uint16) * phase + gap // 2) // gap
    return dict(hold=a, nearest=a if phase * 2 <= gap else b, blend=mix.astype(np.uint8))


def scores(measure, a, b, truth, control, detail, *, left=None, right=None):
    previous, prior = {}, a if left is None else left
    result = []
    for phase, (target, x, y) in enumerate(zip(truth, control, detail, strict=True), 1):
        frames = controls(a, b, phase, len(truth) + 1)
        frames.update(control=x, detail=y)
        cache, row = {}, {}
        for name, frame in frames.items():
            old = previous.get(name, a)
            pair = id(frame), id(old)
            if pair not in cache:
                cache[pair] = measure(phase == len(truth), frame, target, old, prior, b,
                                      b if right is None else right)
            row[name] = cache[pair]
        result.append(row)
        previous, prior = frames, target
    return result


def pool(rows):
    phases = [s for r in rows for s in r['scores']]
    result = dict(pairs=len(rows), frames=len(phases),
                  pixels=sum(r['height'] ** 2 * 16 // 9 * len(r['scores']) for r in rows))
    for name in phases[0]:
        group = [s[name] for s in phases]
        result[name] = {key: sum(x[key] for x in group) for key in group[0]}
        if name != 'control':
            for field in ('rgb', 'gradient', 'temporal'):
                delta = [s['control'][field] - s[name][field] for s in phases]
                result[name][field + '_control_better'] = sum(v < 0 for v in delta)
                result[name][field + '_control_worse'] = sum(v > 0 for v in delta)
    return result


def raw(measure, build, source):
    fingerprints = hashlib.sha256()
    program = build / 'replay/fg-720'
    with renderer(program, 'control') as base, renderer(program, 'detail') as trial:
        for clip, start, reset, a, b, truth, _ in recordings(source):
            x = base(a, b, reset, len(truth))
            y = trial(a, b, reset, len(truth))
            for u, v in zip(x, y, strict=True):
                fingerprints.update(hashlib.sha256(u).digest() + hashlib.sha256(v).digest())
            yield dict(clip=clip, start=start, group=str(1 + len(truth)), height=720,
                       scores=scores(measure, a, b, truth, x, y))
    require(fingerprints.hexdigest() == seam.EXPECTED, 'changed replay')


def chain(measure, build, source, retained, joint, results):
    for mode in ('pre', 'post'):
        for h in (720, 1080):
            pinned = json.loads((results / f'{mode}-{h}.json').read_text())
            verify(pinned, inputs()[str(h)][mode])
            program = build / f'replay/fg-{h}'
            with renderer(program, 'control') as base, renderer(program, 'detail') as trial:
                for record, row in zip(samples(source, retained, joint, h, mode), pinned, strict=True):
                    clip, start, reset, a, b, ga, gm, gb, labels = record
                    x, y = base(a, b, reset, 1), trial(a, b, reset, 1)
                    require((row['clip'], row['start']) == (clip, start), 'sequence')
                    for k, data in dict(left=a, right=b, source_a=ga, source_b=gb, labels=labels,
                                        truth=gm, baseline=x[0], candidate=y[0]).items():
                        require(row[k] == sha(data), 'changed ' + k)
                    yield dict(clip=clip, start=start, height=h, group=mode,
                               scores=scores(measure, a, b, gm[None], x, y, left=ga, right=gb))


def summarize(rows):
    result = dict(all=pool(rows))
    for key in sorted(set(r['group'] for r in rows)):
        result[key] = pool([r for r in rows if r['group'] == key])
    result['sha256'] = hashlib.sha256(json.dumps(rows, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return result


def validate(out, recorded):
    prior = json.loads((HERE / ('seam-results.json' if recorded else 'seam-chain.json')).read_text())
    for key in (('all',) if recorded else ('pre', 'post')):
        ref = prior if recorded else prior[key]
        hard = ref['methods']['hard']
        row = out[key]
        change = {k: row['detail'][k] - row['control'][k] for k in FIELDS}
        require(row['frames'] == ref['frames'] and change['rgb'] == hard['delta'] and
                change['severe'] == hard['added'] - hard['fixed'] and
                change['gradient'] == hard['edge_delta'] + hard['inner_delta'] and
                change['bad_gradient'] == hard['edge_added'] + hard['inner_added']
                - hard['edge_fixed'] - hard['inner_fixed'] and
                change['temporal'] == hard['temporal_delta'] and
                change['bad_temporal'] == hard['temporal_added'] - hard['temporal_fixed'] and
                row['detail']['rgb_control_better'] == hard['frames_worse'] and
                row['detail']['rgb_control_worse'] == hard['frames_better'], 'changed control')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    kind = parser.add_mutually_exclusive_group(required=True)
    kind.add_argument('--recordings', type=Path)
    kind.add_argument('--chain', nargs=4, metavar=('PACE', 'LAYERS', 'JOINT', 'RESULTS'), type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        measure = scorer(Path(temp))
        stream = (raw(measure, args.build, args.recordings) if args.recordings else
                  chain(measure, args.build, *args.chain))
        out = summarize(list(stream))
    require(out['all']['frames'] == (1786 if args.recordings else 172), 'incomplete controls')
    validate(out, args.recordings is not None)
    print(json.dumps(out, indent=2))
