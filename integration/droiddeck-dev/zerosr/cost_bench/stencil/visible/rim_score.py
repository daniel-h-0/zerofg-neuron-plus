"""Reject missing samples and report severe changes, local losses and adjacent phase residuals."""
import argparse
import csv
from collections import defaultdict
import hashlib
import json
from pathlib import Path

from rim_replay import SETS, evidence, require

ADDITIVE = ('moved', 'better', 'worse', 'fixed', 'added', 'delta', 'hud', 'hud_delta', 'hud_bad',
            'neg', 'neg_delta', 'adj', 'adj_better', 'adj_worse')
CHECKS = ('left', 'right', 'truth', 'baseline', 'candidate')


def summary(rows):
    require(rows, 'empty group')
    result = dict(frames=len(rows), changed=sum(r['moved'] > 0 for r in rows),
                  improved=sum(r['delta'] < 0 for r in rows), lost=sum(r['delta'] > 0 for r in rows),
                  transitions=sum(r['phase'] > 1 for r in rows),
                  smoother=sum(r['adj'] < 0 for r in rows), rougher=sum(r['adj'] > 0 for r in rows),
                  worst=max(r['worst'] for r in rows), best=min(r['best'] for r in rows))
    result.update({k: sum(r[k] for r in rows) for k in ADDITIVE})
    return result


def intervals(rows):
    # When real endpoints are the truth sequence, their error is zero.
    # Residual change into the first and out of the last generated frame
    # then equals each respective frame's RGB error. At x2 both count.
    cycles = []
    total = 0
    for r in rows:
        if r['phase'] == 1:
            total = r['delta']
        total += r['adj']
        if r['phase'] == r['gap'] - 1:
            cycles.append(total + r['delta'])
    return dict(pairs=len(cycles), better=sum(v < 0 for v in cycles),
                worse=sum(v > 0 for v in cycles), residual=sum(cycles), largest=max(cycles))


def losses(rows):
    # Identify the phase to replay, including local damage on a winning frame.
    def maximum(key):
        item = max(rows, key=lambda r: r[key])
        return {k: item[k] for k in ('clip', 'start', 'gap', 'phase', key)}

    return dict(tile_loss=sum(r['worst'] > 0 for r in rows),
                tile_loss_on_win=sum(r['worst'] > 0 and r['delta'] < 0 for r in rows),
                severe_on_win=sum(r['added'] > 0 and r['delta'] < 0 for r in rows),
                maxima=[maximum(key) for key in ('worst', 'delta', 'adj', 'added')
                        if any(r[key] > 0 for r in rows)])


def schedule(domain):
    seeds = SETS[domain][1]
    if seeds is not None:
        for seed in seeds:
            code = hashlib.sha256(f'holdout reflected bilinear scene {seed}'.encode()).digest()
            gap = 2 + code[4] % 3
            for phase in range(1, gap):
                yield seed, gap, phase
    else:
        for name, clip in evidence()['recordings'].items():
            for gap in (2, 3, 4):
                for start in range(0, clip['frames']-gap, gap):
                    for phase in range(1, gap):
                        yield name, start, gap, phase


def score(records, domain, arms, *, subset=None):
    groups = defaultdict(list)
    ordinary = {}
    for raw in records:
        item = raw.copy()
        for key in ('gap', 'phase', 'start', 'worst', 'best', *ADDITIVE):
            item[key] = int(item[key])
        arm = item['arm']
        require(arm in arms and item['dataset'] == domain, 'arm or input set')
        require(all(len(item[key]) == 64 and len(bytes.fromhex(item[key])) == 32 for key in CHECKS),
                'output digest')
        fields = (item['clip'], item['start'], item['gap'], item['phase'])
        key = fields if domain == 'recordings' else fields[1:]
        require(len(key) == 4 or f"_seed{item['start']}_" in item['clip'], 'wrong scene')
        values = tuple(item[k] for k in CHECKS[:-1])
        require(ordinary.setdefault(key, values) == values, 'mismatched controls')
        require((item['baseline'] == item['candidate']) == (item['moved'] == 0), 'wrong identity')
        require(all(item[k] >= 0 for k in ADDITIVE if k not in ('delta', 'adj', 'hud_delta', 'neg_delta')),
                'negative count')
        require(item['best'] <= 0 <= item['worst'] and item['hud_bad'] <= item['added'] and
                item['better'] + item['worse'] <= item['moved'] and
                item['fixed'] + item['added'] <= item['moved'], 'impossible counts')
        require(item['phase'] > 1 or not (item['adj'] or item['adj_better'] or item['adj_worse']),
                'absent transition')
        groups[arm].append((key, item))

    expected = list(schedule(domain)) if subset is None else subset
    outputs = {}
    for arm in arms:
        require([key for key, _ in groups[arm]] == expected, 'missing or reordered phase')
        rows = [r for _, r in groups[arm]]
        digest = hashlib.sha256()
        for row in rows:
            for key in CHECKS:
                digest.update(bytes.fromhex(row[key]))
        totals = dict(all=summary(rows), losses=losses(rows), replay=digest.hexdigest())
        if domain == 'recordings':
            totals['clips'] = {k: summary([r for r in rows if r['clip'] == k])
                               for k in dict.fromkeys(item[0] for item in expected)}
        totals['factors'] = {n: summary([r for r in rows if r['gap'] == n]) for n in (2, 3, 4)}
        totals['intervals'] = {'all': intervals(rows), **{
            n: intervals([r for r in rows if r['gap'] == n]) for n in (2, 3, 4)}}
        outputs[arm] = totals
    return outputs


def report(root):
    result = {}
    for name in SETS:
        with (root / (name + '.csv')).open() as f:
            if name == 'diagnostic':
                arms = ['clip', 'echo', 'flat', 'cap', 'detail']
            elif name == 'remaining':
                arms = ['detail']
            else:
                arms = ['flat', 'cap', 'detail']
            result[name] = score(csv.DictReader(f), name, arms)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    print(json.dumps(report(parser.parse_args().directory), indent=2))
