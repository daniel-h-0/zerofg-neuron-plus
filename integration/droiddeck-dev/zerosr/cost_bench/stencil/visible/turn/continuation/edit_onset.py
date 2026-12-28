"""Try sudden motion after a hold or minimal scroll on continuous examples."""
import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import tempfile

import numpy as np

from coast_score import prep
from edit_evidence import challenge
from edit_review import digest, table
from edit_rules import choices
from telemetry import CANDIDATE, packets, read_log, renderer, require, sha
from turn_score import control_score, local, metrics


# Current intervals selected by the warm detector with prior correlation
# at 1.0. Crucially no duplicated lead-in is visible to a cold solver.
# Indices refer to the signed fixtures, independent of new output scores.
SELECT = {
    ('challenge', 720): (60,),
    ('challenge', 1080): (33, 49, 59),
    ('coast', 720): (73, 74, 75, 76, 77, 103),
    ('coast', 1080): (42, 47, 48, 49, 65, 66, 68, 69, 73, 74, 75, 76, 77, 99, 100, 102, 103),
    ('station', 1080): (109, 110, 142, 144, 146, 147),
}


def clips(study, cache, manifest, height, tmp):
    h = height
    for row, a, b, truth in challenge(study, h, tmp, targets=True):
        if row['id'] in SELECT['challenge', h]:
            yield 'challenge', row['id'], a, b, truth
    coast, program = prep(study, study / 'turns', h, tmp)
    for base, scene in enumerate(('clear', 'block', 'slats', 'rails')):
        frames = [np.frombuffer(data, 'u1').reshape(h, h * 16 // 9, 4)
                  for data in coast.frames(program, h, scene)]
        for index, pair in enumerate(coast.pairs(), base * 26):
            if index in SELECT['coast', h]:
                l, r = pair['left'], pair['right']
                yield 'coast', index, frames[l], frames[r], frames[l+1:r]
    if h == 1080:
        for row, a, b, truth in packets(study / 'turns/station', cache, manifest):
            if row['id'] in SELECT['station', h]:
                require(not row['change'], 'unexpected edit')
                yield 'station', row['id'], a, b, truth


# Preset split using the existing continuous controls. These cases
# passed the initial decision with same-position correlation > 0.30.
LIT = {**SELECT, ('coast', 720): (), ('coast', 1080): (68, 69)}


def light(image, k, gap, profile):
    # A linear in-time RGB8 brightness or contrast ramp. Endpoints
    # and all withheld phases follow the same display transform.
    code = np.arange(256, dtype=np.int32)
    if profile == 'bright':
        change = (12*k + gap//2) // gap
    else:
        require(profile == 'contrast', 'lighting')
        change = ((code-128)*k + gap) // (2*gap)
    lut = np.clip(code + change, 0, 255).astype('u1')
    out = image.copy()
    out[..., :3] = lut[image[..., :3]]
    return out


def score(study, cache, manifest, reference, trial, tmp, lighting=False):
    scorer = control_score.scorer(tmp)
    for h in (720, 1080):
        with ExitStack() as stack:
            def engine(folder):
                return stack.enter_context(renderer(folder / f'replay/fg-{h}', 'control', CANDIDATE))
            old, new = engine(reference), engine(trial)
            for source, index, a, b, truths in clips(study, cache, manifest, h, tmp):
                count = len(truths)
                if lighting and index not in LIT[source, h]:
                    continue
                for tag in (('bright', 'contrast') if lighting else ('held', 'scroll')):
                    prev = a.copy()
                    end, targets = b, truths
                    if lighting:
                        end = light(b, count+1, count+1, tag)
                        targets = [light(t, i, count+1, tag) for i, t in enumerate(truths, 1)]
                    if tag == 'scroll':
                        prev[:, :-1] = a[:, 1:]
                    lead = old(prev, a, True, count)
                    require(sha(lead) == sha(new(prev, a, True, count)), 'changed warm up')
                    before = old(a, end, False, count)
                    after = new(a, end, False, count)
                    row = dict(source=source, index=index, height=h, lead=tag, phases=count,
                               baseline=sha(before), shader=sha(after))
                    if row['baseline'] != row['shader']:
                        row['before'] = metrics(scorer, a, end, targets, before)
                        row['after'] = metrics(scorer, a, end, targets, after)
                        row['detail'] = [local(x, y, t) for x, y, t in zip(before, after, targets, strict=True)]
                    yield row


def observations(rows, log, gate='warm', lighting=False):
    subset = LIT if lighting else SELECT
    records = table(rows)
    require(len(records) == 2 * sum(map(len, subset.values())), 'incomplete onset check')
    for name, h in subset:
        for phase in (('bright', 'contrast') if lighting else ('held', 'scroll')):
            require([r['index'] for r in records if (r['source'], r['height'], r['lead']) == (name, h, phase)]
                    == list(subset[name, h]), 'unexpected onset')
    traces = read_log(log)
    flags = [int(s[5:]) for s in log.read_text().splitlines() if s.startswith('soft=')]
    require(len(traces) == len(records)*4 and len(flags) == len(records)*2, 'missing decisions')
    for i, (r, q) in enumerate(zip(records, traces[3::4], strict=True)):
        require(traces[i*4] == traces[i*4+1] and traces[i*4+2] == q, 'different cut evidence')
        require(traces[i*4]['fresh'] and not q['fresh'], 'invalid history')
        require(not flags[i*2] and flags[i*2+1] == choices(q)[gate] == ('before' in r), 'wrong flag')
        r['cautious'] = choices(q)['cautious']
    return records


def report(records):
    result = dict(sha256=digest(records))
    for tag in sorted({r['lead'] for r in records}):
        selected = [r for r in records if r['lead'] == tag]
        changed = [r for r in selected if 'after' in r]
        def values(key, side):
            return [s[key] for r in changed for s in r[side]]
        result[tag] = dict(pairs=len(selected), phases=sum(r['phases'] for r in selected),
                           changed=len(changed), cautious=sum(r['cautious'] for r in selected),
                           affected=sum(r['phases'] for r in changed), ids=[
                           [r['source'], r['height'], r['index']] for r in changed])
        for key in ('rgb', 'severe', 'bad_temporal', 'bad_gradient'):
            a, b = values(key, 'before'), values(key, 'after')
            result[tag][key] = dict(before=sum(a), after=sum(b),
                                    losses=sum(y > x for x, y in zip(a, b, strict=True)))
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(required=True, dest='action')
    for action, parameters in [('score', ('study', 'cache', 'manifest', 'reference', 'trial')),
                               ('report', ('rows', 'log'))]:
        cmd = modes.add_parser(action)
        for field in parameters:
            cmd.add_argument(field, type=Path)
        cmd.add_argument('--lighting', action='store_true')
        if action == 'report':
            cmd.add_argument('--gate', choices=('warm', 'cautious'), default='warm')
    args = vars(parser.parse_args())
    if args.pop('action') == 'score':
        with tempfile.TemporaryDirectory() as tmp:
            for entry in score(**args, tmp=Path(tmp)):
                print(json.dumps(entry), flush=True)
    else:
        print(json.dumps(report(observations(**args)), indent=2))
