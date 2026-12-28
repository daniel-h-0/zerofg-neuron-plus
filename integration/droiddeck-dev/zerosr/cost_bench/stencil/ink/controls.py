"""Reduce the retained local controls to fingerprints and paired image counts. No image export."""
import argparse
from collections import Counter
import csv
import difflib
import hashlib
import json
from pathlib import Path

from study import build, require

SHAPES = {'pre': 45, 'ev4': 27, 'post': 41, 'challenge': 99}
FIELDS = 'clip t phase gap reset input_a input_b base generated truth n rgb0 rgb1 severe0 severe1 fixed added changed worse temp0 temp1'.split()


def table(path):
    with path.open() as f:
        return list(csv.DictReader(f))


def fingerprint(rows, fields):
    data = json.dumps([[row[k] for k in fields] for row in rows], separators=(',', ':')).encode()
    return hashlib.sha256(data).hexdigest()


def signal(reference, result):
    control, rows = table(reference), table(result)
    require(len(control) == len(rows) == 896, 'signal size')
    keys = [k for k in control[0] if k not in ('pair_ms', 'fill')]
    require(fingerprint(control, keys) == fingerprint(rows, keys), 'signal disagreement')
    require(all(r['driver'] == '13' and r['alpha_errors'] == r['blit'] == '0' for r in rows),
            'unexpected signal output')
    require(Counter(r['retry'] for r in rows) == {'0': 448, '1': 448}, 'retry count')
    return dict(rows=len(rows), sha256=fingerprint(rows, keys))


def recordings(reference, result):
    control, rows = table(reference), table(result)
    clips = set(r['clip'] for r in rows)
    keys = [k for k in control[0] if k != 'runner']
    require(len(control) == len(rows) == 1786 and len(clips) == 20, 'recorded population')
    require(fingerprint(control, keys) == fingerprint(rows, keys), 'recording disagreement')
    require(all(r['output'] == r['reference'] for r in rows), 'changed RGB')
    require(len({r['runner'] for r in rows}) == 1, 'mixed executables')
    return dict(clips=len(clips), phases=len(rows), sha256=fingerprint(rows, keys),
                by_gap=dict(Counter(r['gap'] for r in rows)))


def summarize(rows):
    def total(k):
        return sum(int(r[k]) for r in rows)
    require(all(int(r['fixed']) - int(r['added']) == int(r['severe0']) - int(r['severe1']) for r in rows),
            'severe pixel count')
    return dict(phases=len(rows), changed=total('changed'), worse=total('worse'),
                fixed=total('fixed'), added=total('added'), rgb_delta=total('rgb1') - total('rgb0'),
                temporal_delta=total('temp1') - total('temp0'))


def study(root):
    totals = {}
    for domain, n in SHAPES.items():
        for height in ((720,) if domain == 'challenge' else (720, 1080)):
            label = f'{domain}-{height}'
            rows = [r for r in table(root / f'{label}-1.csv') if r['zone'] == '-1']
            require(len(rows) == n, 'missing samples')
            require(all(int(r['h']) == height and int(r['n']) == height * (height * 16 // 9)
                        and r['gap'] == '2' and r['phase'] == '1' for r in rows), 'size or phase')
            # Discard exploratory CPU motion estimates. This receipt is
            # strictly about the pictures emitted by the Vulkan engines.
            record = dict(summary=summarize(rows), sha256=fingerprint(rows, FIELDS))
            if domain == 'challenge':
                cases = sorted(set(r['clip'] for r in rows))
                record['cases'] = {k: summarize([r for r in rows if r['clip'] == k]) for k in cases}
            if height == 720 and domain != 'post':
                linked = {(r['clip'], r['t']): r for r in rows}
                events = [r for r in table(root / f'{label}-events.csv') if r['zone'] == '-1']
                events_by_arm = {}
                for arm in ('uniform', 'early', 'wait'):
                    group = [r for r in events if r['arm'] == arm]
                    keys = [(r['clip'], r['t']) for r in group]
                    require(len(keys) == len(set(keys)) == (27 if domain == 'challenge' else 18),
                            'event population')
                    if arm == 'uniform':
                        first = keys
                    else:
                        require(keys == first, 'event order')
                    for row, key in zip(group, keys, strict=True):
                        measured = linked[key]
                        require([row[c] for c in 'abxy'] ==
                                [measured[c] for c in ('input_a', 'input_b', 'base', 'generated')],
                                'counterfactual changed observations')
                        if arm == 'uniform':
                            require(row['gt'] == measured['truth'] and summarize([row]) == summarize([measured]),
                                    'uniform replay mismatch')
                    events_by_arm[arm] = summarize(group)
                record['events'] = events_by_arm
            totals[label] = record
    return totals


def confidence(host, extended):
    """Keep the rejected HUD ablations as short diffs against the same source."""
    control = host / 'hold/control/df_down.comp'
    before = control.read_text().splitlines(True)
    trials = {}
    anchors = {}
    for series in ('hold', 'hold2', 'hold3'):
        for domain, count in (('reg', 72), ('pre', 45), ('post', 41), ('ev4', 27)):
            path = extended / series / f'{domain}-720.csv'
            if series == 'hold2' and domain == 'ev4':
                continue
            samples = [r for r in table(path) if r['zone'] == '-1']
            for arm in sorted(set(r['arm'] for r in samples)):
                records = [r for r in samples if r['arm'] == arm]
                require(len(records) == count, 'unpaired HUD controls')
                reference = fingerprint(records, 'clip start gap phase reset a b truth base'.split())
                require(anchors.setdefault(domain, reference) == reference, 'different HUD inputs')
                if arm not in trials:
                    source = host / 'hold' / arm / 'df_down.comp'
                    after = source.read_text().splitlines(True)
                    edits = []
                    for op, a, b, x, y in difflib.SequenceMatcher(a=before, b=after, autojunk=False).get_opcodes():
                        if op != 'equal':
                            edits.append([a, b, ''.join(after[x:y])])
                    trial = before.copy()
                    for start, end, part in reversed(edits):
                        trial[start:end] = [part]
                    require(''.join(trial) == ''.join(after), 'HUD shader recipe')
                    trials[arm] = dict(changes=edits, shader=build.digest(source), net_severe_fixed={})
                score = summarize(records)
                trials[arm]['net_severe_fixed'][domain] = score['fixed'] - score['added']
    require(len(trials) == 18, 'incomplete HUD trials')
    return dict(source=build.digest(control), anchors=anchors, trials=trials)


def analyze(host, extended, evidence):
    results = {'ink': study(extended / 'edge2'), 'conservative': study(extended / 'edge3')}
    results['hud'] = confidence(host, extended)
    for name in ('edge2', 'joined'):
        result = {}
        result['signal'] = signal(evidence / 'signal/host/fg-control.csv', host / f'{name}-covered.csv')
        result['recordings'] = recordings(evidence / 'receipts/registered-cpfast.csv',
                                          host / f'{name}-registered.csv')
        result['runner'] = build.digest(host / f'{name}-registered')
        results[name + '_negative_controls'] = result
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('host', 'extended', 'evidence'):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    print(json.dumps(analyze(args.host, args.extended, args.evidence), indent=2))
