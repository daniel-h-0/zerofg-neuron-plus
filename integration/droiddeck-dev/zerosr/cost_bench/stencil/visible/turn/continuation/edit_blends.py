"""Measure endpoint policies only after a matched, stateful GPU prediction."""
import argparse
import json
from pathlib import Path
import tempfile

import numpy as np

from edit_evidence import histories
from edit_rules import choices
from splice_score import read
from telemetry import CANDIDATE, packets, read_log, renderer, require, sha
from turn_score import control_score, metrics


def blend(a, b):
    return ((a.astype('u2') + b + 1) >> 1).astype('u1')


def alternatives(a, b, prediction):
    gap = len(prediction) + 1
    controls = [control_score.controls(a, b, p, gap) for p in range(1, gap)]
    middle = blend(a, b)
    yield 'gpu', prediction
    yield 'newer', [b]*(gap-1)
    yield 'nearest', [t['nearest'] for t in controls]
    yield 'crossfade', [t['blend'] for t in controls]
    yield 'half_crossfade', [blend(x, t['blend']) for x, t in zip(prediction, controls, strict=True)]
    yield 'half_center', [blend(x, middle) for x in prediction]


def station(recipe, cache, manifest):
    for item, a, b, truth in read(recipe, cache, manifest):
        if item['slot'] == 0:
            last = a
            boundary = b
        if item['slot'] == 1:
            require(item['role'] == 'edit' and np.array_equal(boundary, a), 'bad splice')
            yield [last, a, b], truth


def replay(folder, rows, log, groups, count, tmp):
    evidence = [json.loads(s) for s in rows.read_text().splitlines()]
    traces = read_log(log)
    require(len(evidence) == len(traces) == count * 3, 'incomplete source set')
    scorer = control_score.scorer(tmp)
    h = 1080 if count == 72 else 720
    with renderer(folder / f'replay/fg-{h}', 'control', CANDIDATE) as generate:
        for i, (images, truth) in zip(range(count), groups, strict=True):
            j = 3*i + 1
            if not choices(traces[j])['warm']:
                continue
            warmup, a, b = images
            n = len(truth['early'])
            lead = generate(warmup, a, True, n)
            result = generate(a, b, False, n)
            require(sha(lead) == evidence[j-1]['output'] and sha(result) == evidence[j]['output'],
                    'different generated history')
            yield grade(i, scorer, a, b, result, truth)


def grade(index, scorer, a, b, result, truth):
    scores = {}
    for name, frames in alternatives(a, b, result):
        scores[name] = {}
        for hidden, target in truth.items():
            score = metrics(scorer, a, b, target, frames)
            scores[name][hidden] = {k: sum(r[k] for r in score) for k in control_score.FIELDS}
    return dict(index=index, phases=len(result), pixels=len(result)*a.shape[0]*a.shape[1], scores=scores)


def original(folder, rows, log, source, cache, manifest, tmp):
    evidence = json.loads(rows.read_bytes())
    traces = read_log(log)
    scorer = control_score.scorer(tmp)
    with renderer(folder / 'replay/fg-1080', 'control', CANDIDATE) as generate:
        for row, a, b, target in packets(source, cache, manifest):
            i = row['id']
            if row['camera'] != 'cut':
                require(not choices(traces[i])['warm'], 'unexamined change')
                continue
            result = generate(a, b, row['slot'] == 0, len(target))
            require(sha(result) == evidence[i]['output'], 'different native output')
            if choices(traces[i])['warm']:
                yield grade(i, scorer, a, b, result, dict(observed=target))


def report(rows):
    entries = list(rows)
    total = sum(r['pixels'] for r in entries)
    result = dict(groups=len(entries), phases=sum(r['phases'] for r in entries), pixels=total)
    if not entries:
        return result
    for name in entries[0]['scores']:
        result[name] = {}
        for timing in entries[0]['scores'][name]:
            data = [q['scores'][name][timing] for q in entries]
            totals = {k: sum(q[k] for q in data) for k in control_score.FIELDS}
            losses = {k: sum(d[k] > q['scores']['gpu'][timing][k]
                             for d, q in zip(data, entries, strict=True))
                      for k in ('rgb', 'severe', 'bad_temporal', 'bad_gradient')}
            result[name][timing] = dict(**totals, mae=round(totals['rgb']/(3*total), 6),
                                        sharpness=round(totals['amplitude']/totals['reference'], 4),
                                        losing_groups=losses)
    result['sha256'] = sha(json.dumps(entries, sort_keys=True, separators=(',', ':')).encode())
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ('folder', 'rows', 'log', 'source'):
        parser.add_argument(field, type=Path)
    parser.add_argument('mode', choices=('development', 'evaluation', 'splices', 'original'))
    parser.add_argument('--cache', type=Path)
    parser.add_argument('--manifest', type=Path)
    args = parser.parse_args()
    if args.mode == 'original':
        with tempfile.TemporaryDirectory() as tmp:
            values = original(args.folder, args.rows, args.log, args.source, args.cache, args.manifest, Path(tmp))
            print(json.dumps(report(values), indent=2))
        raise SystemExit
    if args.mode == 'splices':
        stream = station(args.source, args.cache, args.manifest)
        count = 72
    else:
        stream = histories(args.source, args.mode == 'evaluation', targets=True)
        count = 144 if args.mode == 'evaluation' else 96
    with tempfile.TemporaryDirectory() as tmp:
        print(json.dumps(report(replay(args.folder, args.rows, args.log, stream, count, Path(tmp))), indent=2))
