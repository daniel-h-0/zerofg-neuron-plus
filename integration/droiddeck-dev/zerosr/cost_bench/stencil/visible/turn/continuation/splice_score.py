"""One GPU prediction, scored against both plausible native Station splice times."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import tempfile

import numpy as np

from telemetry import CANDIDATE, read_log, require, renderer, sha, signed
from station_score import TOOLS
from turn_score import control_score, metrics

SPLICES = 'd85230b5752b17556976ec35c1e39d7a987acec90658d871f8f913c0516436b1'
FIELDS = ('rgb', 'severe', 'bad_temporal', 'bad_gradient')


def read(recipe, cache, manifest):
    path = recipe / 'station.py'
    signed(path, TOOLS)
    spec = importlib.util.spec_from_file_location('_station', path)
    station = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(station)
    entries = json.loads(signed(manifest, SPLICES))
    cameras = {name for row in entries for name, _ in (row['left'], row['right'])}
    images = {(name, i): np.frombuffer(data, 'u1').reshape(1080, 1920, 4)
              for name in sorted(cameras) for i, data in enumerate(station.frames(name, cache))}
    for row in entries:
        a, b = images[tuple(row['left'])], images[tuple(row['right'])]
        truth = {k: [images[tuple(p)] for p in row[k]] for k in ('early', 'late')}
        for frames, hashes in [([a, b], row['endpoints']), *((truth[k], row[k+'_hashes']) for k in truth)]:
            require(all(sha(f) == d['sha256'] for f, d in zip(frames, hashes, strict=True)), 'wrong native frame')
        yield row, a, b, truth


def run(tree, recipe, cache, manifest, tmp):
    scorer = control_score.scorer(tmp)
    with renderer(tree / 'replay/fg-1080', 'control', CANDIDATE) as generate:
        for row, a, b, targets in read(recipe, cache, manifest):
            gap = row['gap']
            prediction = generate(a, b, row['slot'] == 0, gap-1)
            outputs = dict(gpu=prediction)
            if row['role'] == 'edit':
                outputs.update(newer=[b]*(gap-1), nearest=[a if p*2 <= gap else b for p in range(1, gap)])
            else:
                require(row['early'] == row['late'], 'ambiguous continuous truth')
                del targets['late']
            scores = {}
            for choice, pictures in outputs.items():
                scores[choice] = {}
                for hidden, truth in targets.items():
                    data = metrics(scorer, a, b, truth, pictures)
                    scores[choice][hidden] = {k: sum(v[k] for v in data) for k in FIELDS}
            yield dict(id=row['id'], gap=gap, role=row['role'], scores=scores, output=sha(prediction),
                       repeats_B=all(np.array_equal(f, b) for f in prediction))


def summarize(rows, telemetry):
    result = {}
    require(len(rows) == len(telemetry) == 216, 'incomplete splice history')
    for name in ('before', 'edit', 'after'):
        pairs = [(r, q) for r, q in zip(rows, telemetry, strict=True) if r['role'] == name]
        require(len(pairs) == 72, 'missing splice')
        groups = len(pairs)
        phases = sum(r['gap'] - 1 for r, _ in pairs)
        require(all(not q['cut'] or r['repeats_B'] for r, q in pairs), 'wrong cut policy')
        item = result[name] = dict(groups=groups, phases=phases, detected=sum(q['cut'] for _, q in pairs))
        for mode in pairs[0][0]['scores']:
            data = item[mode] = {}
            for hidden in pairs[0][0]['scores'][mode]:
                values = [r['scores'][mode][hidden] for r, _ in pairs]
                total = {k: sum(v[k] for v in values) for k in FIELDS}
                data[hidden if name == 'edit' else 'continuous'] = dict(
                    **total, mae=round(total['rgb'] / (1920*1080*phases*3), 6))
    result['sha256'] = hashlib.sha256(json.dumps(rows, separators=(',', ':'), sort_keys=True).encode()).hexdigest()
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(required=True, dest='action')
    for action, args in [('score', ('tree', 'recipe', 'cache', 'manifest')), ('report', ('rows', 'log'))]:
        opts = modes.add_parser(action)
        for key in args:
            opts.add_argument(key, type=Path)
    values = vars(parser.parse_args())
    if values.pop('action') == 'score':
        with tempfile.TemporaryDirectory() as tmp:
            for record in run(**values, tmp=Path(tmp)):
                print(json.dumps(record), flush=True)
    else:
        data = [json.loads(line) for line in values['rows'].read_text().splitlines()]
        print(json.dumps(summarize(data, read_log(values['log'])), indent=2))
