"""Chronological turn controls. Extend a signed pair by one interval on either side."""
import argparse
from contextlib import ExitStack
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np

import cases
from probe import change
from turn_score import CANDIDATE, REFERENCE, control_score, pair, renderer, require, sha, summarize


def schedules():
    for seed, dx, spin, gap in cases.HELD[:3]:
        for tag, roll in [('yaw', 0), ('combined', spin)]:
            yield 'anchor', tag, (seed, dx, roll, 0, gap)
    for seed, dx, spin, gap in [(22, 128, 72, 4), (27, -192, -88, 3), (42, -104, 43, 2), (47, 168, -118, 4)]:
        for kind, tag in enumerate(['clear', 'slats', 'panel', 'strip', 'narrow']):
            yield 'further', tag, (seed, dx, spin, kind, gap)


def build(study, h, folder):
    cases.fixture(study)
    source = (study / 'turns/render.cpp').read_text()
    site = source[source.index('    // Send both observable'):]
    source = change(source, site, '''    for (int k=-gap;k<=2*gap;++k)emit(k);
    return 0;
}
''')
    src = folder / 'chronological.cpp'
    src.write_text(source)
    program = folder / f'chronological-{h}'
    subprocess.run([os.environ.get('TURNS_CXX', 'g++'), '-std=c++17', '-O3', '-Wall', '-Wextra',
                    '-Werror', f'-DRESIDENT_HEIGHT={h}', src, '-o', program], check=True)
    return program


def observations(program, h, cfg):
    seed, dx, roll, kind, gap = cfg
    w = h*16//9
    f = w*(.27+.13*(seed % 4))
    yaw = 3*math.atan(abs(dx)*.5/f)
    depth = math.cos(yaw) - math.hypot(w*.5, h*.5) / f * math.sin(yaw)
    require(seed % 5 == 2 and depth > .12, 'view crosses procedural back plane')
    raw = subprocess.check_output([program, *map(str, cfg)])
    frames = np.frombuffer(raw, dtype=np.uint8).reshape(3*gap+1, h, w, 4)
    for k in range(3):
        yield frames[k*gap], frames[(k+1)*gap], frames[k*gap+1:(k+1)*gap]


def run(rows, study, reference, candidate, folder):
    scorer = control_score.scorer(folder)
    for h in (720, 1080):
        ref = reference / f'replay/fg-{h}'
        program = build(study, h, folder)
        anchors = {(r['seed'], r['group']): r for r in rows['held'] if r['height'] == h}
        with ExitStack() as stack:
            control = stack.enter_context(renderer(ref, 'control', REFERENCE))
            marker = stack.enter_context(renderer(ref, 'mark', REFERENCE))
            arc = stack.enter_context(renderer(candidate / f'replay/fg-{h}', 'control', CANDIDATE))
            npu = stack.enter_context(cases.neuron(cases.build_neuron(study, h, folder), h))
            for split, label, cfg in schedules():
                seed, _, _, _, gap = cfg
                for index, (a, b, t) in enumerate(observations(program, h, cfg)):
                    request = a, b, index == 0, gap-1
                    old = control(*request)
                    diagnostic = marker(*request).copy()
                    alpha = diagnostic[0, 0, 0, 3]
                    require(alpha in (0, 255) and (diagnostic[..., 3] == alpha).all(), 'cut marker')
                    diagnostic[..., 3] = 255
                    require(np.array_equal(diagnostic, old), 'changed diagnostic')
                    flags, n = npu(*request)
                    meta = dict(split=split, group=label, seed=seed, interval=index)
                    row = pair(meta, scorer, old, arc(*request), n, flags, bool(alpha == 0), a, b, t)
                    if split == 'anchor' and index == 1:
                        anchor = anchors[seed, label]
                        require(anchor['packet'] == row['packet'], 'different anchor')
                        row['cold'] = {k: anchor[k] for k in ('cut', 'changed')}
                        row['cold']['rgb'] = sum(s['rgb'] for s in anchor['scores']['trial'])
                    yield row
                print(h, label, seed, file=sys.stderr)


def report(rows):
    require(len(rows) == 156, 'incomplete chronology')
    selected = [r for r in rows if 'cold' in r]
    require(len(selected) == 12, 'anchor coverage')
    missing = [r for r in selected if r['cold']['changed'] and not r['changed']]
    cold = dict(count=len(selected), recovered=sum(r['cold']['changed'] for r in selected),
                warm_recovered=sum(r['changed'] for r in selected),
                cold_only=[[r['height'], r['group'], r['seed']] for r in missing])
    result = dict(anchor=cold)
    for i in range(3):
        group = [r for r in rows if r['interval'] == i]
        result[str(i)] = summarize(group)
    result['sha256'] = hashlib.sha256(json.dumps(rows, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for kind in ('rows', 'study', 'reference', 'candidate'):
        parser.add_argument(kind, type=lambda p: Path(p).resolve())
    parser.add_argument('--detail', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        records = list(run(json.loads(args.rows.read_bytes()), args.study, args.reference, args.candidate, Path(tmp)))
    if args.detail:
        with args.detail.open('x') as stream:
            json.dump(records, stream)
    print(json.dumps(report(records), indent=2))
