"""Challenge an RGB ordering test under ordinary exposure and gradual color changes."""
import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import tempfile

import numpy as np

from edit_actual import groups, witness
from edit_onset import clips, light, LIT, SELECT
from edit_review import digest, table
from edit_rules import choices
from telemetry import CANDIDATE, packets, read_log, renderer, require, sha
from turn_score import control_score, metrics


def appearance(a, b):
    # 12 × 8 centers, without selecting the HUD or using scene labels.
    # Count both directions of each RGB ordering, with an 8-level tie.
    h, w, _ = a.shape
    y = ((2*np.arange(8)+1)*h//16).reshape(8, 1)
    x = (2*np.arange(12)+1)*w//24

    def vote(frame):
        p = frame[y, x, :3].astype('i2')
        t = p-np.roll(p, -1, axis=2)
        return np.dstack((t > 8, t < -8))

    left, right = vote(a), vote(b)
    delta = np.abs(left.sum((0, 1))-right.sum((0, 1)))
    split = (left.astype('i2')-right).reshape(2, 4, 2, 6, 6).sum((1, 3)).reshape(4, 6)
    return int(delta.max()), int((np.abs(split).max(1) > 6).sum()), list(map(int, delta))


def selected(a, b, q, index, label):
    d, n, ch = appearance(a, b)
    return dict(index=index, delta=d, regions=n, channels=ch, warm=bool(choices(q)['warm']),
                cautious=bool(choices(q)['cautious']), label=label)


def tint(frame, amount, k, gap):
    change = (abs(amount)*k + gap//2) // gap
    if amount < 0:
        change = -change
    output = frame.copy()
    for c, shift in ((0, change), (2, -change)):
        output[..., c] = np.clip(frame[..., c].astype('i2') + shift, 0, 255)
    return output


def colored(study, cache, original, reference, trial, tmp):
    scorer = control_score.scorer(tmp)
    with ExitStack() as stack:
        def solver(root):
            return stack.enter_context(renderer(root / 'replay/fg-1080', 'control', CANDIDATE))
        old, new = solver(reference), solver(trial)
        for meta, a, b, truths in packets(study / 'turns/station', cache, original):
            if meta['id'] not in SELECT['station', 1080]:
                continue
            gap = len(truths) + 1
            for amount in (-16, 16):
                end = tint(b, amount, gap, gap)
                target = [tint(t, amount, k, gap) for k, t in enumerate(truths, 1)]
                require(sha(old(a, a, True, gap-1)) == sha(new(a, a, True, gap-1)), 'different lead')
                before, after = old(a, end, False, gap-1), new(a, end, False, gap-1)
                d, n, ch = appearance(a, end)
                record = dict(index=meta['id'], tint=amount, phases=gap-1, delta=d, regions=n, channels=ch,
                              baseline=sha(before), shader=sha(after))
                if record['baseline'] != record['shader']:
                    record['before'] = metrics(scorer, a, end, target, before)
                    record['after'] = metrics(scorer, a, end, target, after)
                yield record


def collect(folder, captures, study, cache, original, splices, tmp):
    data = {}
    for key in ('development', 'evaluation', 'cut', 'splice'):
        proof, old, new, traces = witness(folder, folder, key, 'warm')
        data[key] = [selected(frames[-2], frames[-1], traces[i], i, 'native')
                     for i, _, frames, _ in groups(key, captures, study, cache, original, splices)
                     if choices(traces[i])['warm']]
    by_case = {}
    for h in (720, 1080):
        for source, index, a, b, truth in clips(study, cache, original, h, tmp):
            for lead in ('held', 'scroll', 'bright', 'contrast'):
                if lead in ('bright', 'contrast') and index not in LIT[source, h]:
                    continue
                end = b if lead in ('held', 'scroll') else light(b, len(truth)+1, len(truth)+1, lead)
                by_case[source, index, h, lead] = appearance(a, end)
    for tag in ('onset', 'light'):
        records = data[tag] = []
        rows = table(folder / (tag + '.jsonl'))
        traces = read_log(folder / (tag + '.log'))[3::4]
        for j, (row, q) in enumerate(zip(rows, traces, strict=True)):
            key = tuple(row[k] for k in ('source', 'index', 'height', 'lead'))
            d, n, ch = by_case[key]
            records.append(dict(index=j, delta=d, regions=n, channels=ch, warm=bool(choices(q)['warm']),
                                cautious=bool(choices(q)['cautious']), label=list(key)))
    return data


def summary(folder):
    data = json.loads((folder / 'chroma.json').read_bytes())
    rows = data['tint'] = table(folder / 'tint.jsonl')
    traces = read_log(folder / 'tint.log')
    require(len(traces) == 4*len(rows) and len(rows) == 12, 'incomplete tint control')
    require([(r['index'], r['tint']) for r in rows] == [
        (i, k) for i in SELECT['station', 1080] for k in (-16, 16)], 'wrong exposure')
    for i, (r, q) in enumerate(zip(rows, traces[3::4], strict=True)):
        require(q == traces[4*i+2] and traces[4*i] == traces[4*i+1], 'different history')
        r['warm'] = choices(q)['warm']
        require(r['warm'] == ('before' in r), 'unexpected tint response')
    result = dict(sha256=digest(data))
    for key, records in data.items():
        active = [r for r in records if r['warm'] and r['delta'] > 24]
        broad = [r for r in active if r['regions'] >= 3]
        result[key] = dict(screened=len(records), shifted=len(active), broad=len(broad))
        if key == 'tint':
            for field in ('rgb', 'severe', 'bad_gradient', 'bad_temporal'):
                a, b = [[q[field] for r in broad for q in r[k]] for k in ('before', 'after')]
                result[key][field] = dict(before=sum(a), after=sum(b),
                                          losses=sum(y > x for x, y in zip(a, b, strict=True)), phases=len(a))
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(required=True, dest='action')
    for action, arguments in [('tint', ('study', 'cache', 'original', 'reference', 'trial')),
                              ('sample', ('folder', 'captures', 'study', 'cache', 'original', 'splices'))]:
        mode = modes.add_parser(action)
        for argument in arguments:
            mode.add_argument(argument, type=Path)
    args = vars(parser.parse_args())
    with tempfile.TemporaryDirectory() as tmp:
        if args.pop('action') == 'tint':
            for example in colored(**args, tmp=Path(tmp)):
                print(json.dumps(example), flush=True)
        else:
            print(json.dumps(collect(**args, tmp=Path(tmp)), indent=2))
