"""Check the exact same seam controls on reconstructed input with nonzero endpoint errors."""
import argparse
import json
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from chain import inputs, renderer, require, samples, sha, verify
from seam import METHODS, compare, methods, sparse


def residual(index, frame, truth):
    def pixels(data):
        return data.reshape(-1, 4)[index, :3]
    return pixels(frame).astype(np.int16) - pixels(truth)


def replay(program, records, pinned, *, evaluate=compare):
    with renderer(program, 'control') as base, renderer(program, 'detail') as trial:
        for sample, row in zip(records, pinned, strict=True):
            clip, start, reset, a, b, ga, gm, gb, labels = sample
            x, y = base(a, b, reset, 1), trial(a, b, reset, 1)
            require((row['clip'], row['start']) == (clip, start), 'input sequence')
            for k, data in dict(left=a, right=b, source_a=ga, source_b=gb, labels=labels,
                                truth=gm, baseline=x[0], candidate=y[0]).items():
                require(row[k] == sha(data), 'changed ' + k)
            pair = sparse(x, y, gm[None])
            if pair is None:
                require(row['moved'] == 0, 'missing correction')
                continue
            index, data = pair
            left, right = residual(index, a, ga), residual(index, b, gb)
            for result in evaluate(index, data, a.shape[:2], left, right):
                if result['method'] == 'hard':
                    require(all(result[k] == row[k] for k in ('delta', 'moved', 'added', 'fixed'))
                            and result['temporal_delta'] == row['residual'], 'wrong original score')
                yield dict(clip=clip, start=start, **result)


def score(build, source, retained, joint, results, *, evaluate=compare, names=METHODS):
    measured = {}
    for mode in ('pre', 'post'):
        rows, count = [], 0
        for h in (720, 1080):
            pinned = json.loads((results / f'{mode}-{h}.json').read_text())
            verify(pinned, inputs()[str(h)][mode])
            count += len(pinned)
            stream = samples(source, retained, joint, h, mode)
            for row in replay(build / f'replay/fg-{h}', stream, pinned, evaluate=evaluate):
                rows.append(dict(height=h, **row))
        measured[mode] = dict(frames=count, methods=methods(rows, names))
        for method, total in measured[mode]['methods'].items():
            group = [r for r in rows if r['method'] == method]
            total['both'] = sum(r['delta'] < 0 and r['temporal_delta'] < 0 for r in group)
            total['exceptions'] = [
                {k: r[k] for k in ('height', 'clip', 'start', 'delta', 'temporal_delta')}
                for r in group if r['delta'] > 0 or r['temporal_delta'] > 0]
    return measured


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('build', 'source', 'retained', 'joint', 'results'):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    print(json.dumps(score(**vars(args)), indent=2))
