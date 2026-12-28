"""Verify shader readback, all bypassed groups and changed local errors independently."""
import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import tempfile

from edit_blends import histories, report, station
from edit_review import digest, table
from edit_rules import choices
from telemetry import CANDIDATE, HERE, packets, read_log, renderer, require, sha
from turn_score import control_score, local, metrics

SETS = {'development': ('edit-development', 288), 'evaluation': ('edit-evaluation', 432),
        'splice': ('splice-gpu', 216), 'cut': ('trace-station', 37),
        'recordings': ('trace-recordings', 1016), 'chain': ('trace-chain', 172)}


def witness(source, trial, key, gate):
    name, count = SETS[key]
    a = source / (name + '.log')
    b = trial / ('actual-' + key + '.log')
    traces, replay = read_log(a), read_log(b)
    if key == 'cut':
        require(len(traces) == 222, 'incomplete Station')
        traces = traces[-count:]
    require(len(traces) == count and traces == replay, 'changed detector evidence')
    def records(log, prefix):
        return [s for s in log.read_text().splitlines() if s.startswith(prefix)]
    words = records(b, 'decision=')
    require(words == records(a, 'decision=')[-count:], 'different integer reductions')
    flags = [int(s[5:]) for s in records(b, 'soft=')]
    require(flags == [int(choices(q)[gate]) for q in traces], 'different decision in shader')
    proof = dict(groups=count, decisions=digest(words), changed=sum(flags))
    if key in ('chain', 'recordings'):
        pin = (HERE.parent / (key + '.json')).read_bytes()
        require((source / (name + '.json')).read_bytes() == pin ==
                (trial / ('actual-' + key + '.json')).read_bytes(), 'different ordinary output')
        require(not any(flags), 'unexpected repair')
        proof.update(json.loads(pin))
        return proof, [], [], traces
    if key == 'cut':
        old = json.loads((source / (name + '.json')).read_bytes())[-count:]
        new = json.loads((trial / 'actual-cut.json').read_bytes())
    else:
        old = table(source / (name + '.jsonl'))
        new = table(trial / ('actual-' + key + '.jsonl'))
    def identity(r):
        return {k: v for k, v in r.items() if k not in ('output', 'scores', 'repeats_B')}
    for x, y, flag in zip(old, new, flags, strict=True):
        require(identity(x) == identity(y), 'changed input')
        require((x['output'] != y['output']) == bool(flag), 'unexpected output')
        if flag:
            require(x.get('slot', 1) == 1 and x.get('role', 'edit') == 'edit' and x.get('change', True),
                    'changed continuous control')
    proof.update(before=digest(old), after=digest(new), bypass=count-sum(flags))
    return proof, old, new, traces


def groups(key, captures, study, cache, original, splices):
    if key == 'cut':
        for meta, a, b, t in packets(study / 'turns/station', cache, original):
            if meta['camera'] == 'cut':
                yield meta['id'] - 185, meta['slot'] == 0, (a, b), dict(observed=t)
    else:
        if key == 'splice':
            stream = station(study / 'turns/station', cache, splices)
        else:
            stream = histories(captures, key == 'evaluation', targets=True)
        for i, (images, truth) in enumerate(stream):
            yield 3*i + 1, False, tuple(images), truth


def score(scorer, key, engine, rows, traces, inputs, gate):
    for i, reset, frames, targets in inputs:
        rules = choices(traces[i])
        if key != 'cut' and not rules[gate]:
            continue
        a, b = frames[-2:]
        n = len(next(iter(targets.values())))
        pair = []
        for render, evidence in zip(engine, rows, strict=True):
            if len(frames) == 3:
                require(sha(render(frames[0], a, True, n)) == evidence[i-1]['output'], 'changed lead')
            result = render(a, b, reset, n)
            require(sha(result) == evidence[i]['output'], 'different render')
            pair.append(result)
        if not rules[gate]:
            continue
        scores = {}
        per_phase = {}
        for name, output in zip(('gpu', 'shader'), pair):
            scores[name], per_phase[name] = {}, {}
            for hidden, truth in targets.items():
                values = metrics(scorer, a, b, truth, output)
                per_phase[name][hidden] = values
                scores[name][hidden] = {k: sum(row[k] for row in values) for k in control_score.FIELDS}
        detail = {}
        for hidden, truth in targets.items():
            detail[hidden] = [local(x, y, t) for x, y, t in zip(*pair, truth, strict=True)]
        yield dict(index=i, phases=n, pixels=n*a.shape[0]*a.shape[1], scores=scores, detail=detail,
                   phase=per_phase, cautious=rules['cautious'])


def totals(rows):
    result = report(rows)
    if not rows:
        return result
    for timing, selection in result['shader'].items():
        detail = [phase for r in rows for phase in r['detail'][timing]]
        selection['local'] = {k: sum(d[k] for d in detail)
                              for k in ('fixed', 'introduced', 'tiles', 'better', 'worse')}
        selection['local']['worst_rgb'] = max(q['worst_rgb'] for q in detail)
        selection['losing_phases'] = {k: sum(y[k] > x[k] for r in rows for x, y in zip(
            r['phase']['gpu'][timing], r['phase']['shader'][timing], strict=True))
            for k in ('rgb', 'severe', 'bad_gradient', 'bad_temporal')}
    return result


def actual(source, observed, reference, candidate, captures, study, cache, original, splices, key, gate):
    proof, old, new, traces = witness(source, observed, key, gate)
    if not old:
        return proof
    height = 720 if key in ('development', 'evaluation') else 1080
    with ExitStack() as stack:
        scorer = control_score.scorer(Path(stack.enter_context(tempfile.TemporaryDirectory())))
        engines = [stack.enter_context(renderer(p / f'replay/fg-{height}', 'control', CANDIDATE))
                   for p in (reference, candidate)]
        inputs = groups(key, captures, study, cache, original, splices)
        rows = list(score(scorer, key, engines, (old, new), traces, inputs, gate))
    require(len(rows) == proof['changed'], 'incomplete rescore')
    proof['observed'] = totals(rows)
    proof['cautious_subset'] = totals([r for r in rows if r['cautious']])
    return proof


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ('source', 'observed', 'reference', 'candidate', 'captures', 'study', 'cache', 'original', 'splices'):
        parser.add_argument(field, type=Path)
    parser.add_argument('key', choices=tuple(SETS))
    parser.add_argument('--gate', choices=('warm', 'cautious'), default='warm')
    print(json.dumps(actual(**vars(parser.parse_args())), indent=2))
