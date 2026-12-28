#!/usr/bin/env python3
"""Attribute crossed mode 70 measurements to planning or rendering."""
import argparse
from collections import defaultdict
import csv
import json
from pathlib import Path

from score import digest


def verify(path, reference):
    report = json.loads((path/'info.json').read_text())
    for file, sha in report['measurement_sha256'].items():
        if digest(path / file) != sha:
            raise ValueError('changed measurement '+file)
    if reference:
        ordinary = json.loads((reference/'info.json').read_text())
        if ordinary['fixture'] != report['fixture'] or ordinary['reverse']:
            raise ValueError('fixture mismatch')
        for arm, key in (('before', '00'), ('after', '11')):
            stream = ordinary[arm]
            if stream['input']['real_sha256'] != report[arm]['real_sha256']:
                raise ValueError('mismatched ordinary endpoint stream')
            for gap, outputs in report['output_sha256'].items():
                if stream['output_sha256'].get(gap) != outputs[key]:
                    raise ValueError(f'changed ordinary output for {gap} {arm}')


def effects(path, zones):
    groups = defaultdict(list)

    def read(name):
        with (path/(name+'.csv')).open() as inp:
            yield from csv.DictReader(inp)

    for both, old, new in zip(*(read(name) for name in ('both', 'render_before', 'render_after')),
                              strict=True):
        for field in ['gap', 'start', 'phase', 'zone', 'pixels']:
            if not both[field] == old[field] == new[field]:
                raise ValueError('mismatched samples')
        for field in ['e', 'q', 'severe', 'scaled_residual']:
            a, b = field+'0', field+'1'
            if both[a] != old[a] or both[b] != new[b]:
                raise ValueError('changed ordinary score')
            if not int(both['phase']) and (old[a] != new[a] or old[b] != new[b]):
                raise ValueError('endpoint motion effect')
        if zones and both['zone'] not in zones:
            continue
        phase = 'generated' if int(both['phase']) else 'real'
        groups[int(both['gap']), phase, both['zone']].append((both, old, new))
    if not groups:
        raise ValueError('missing matched measurements')
    for (gap, phase, zone), records in groups.items():
        n = sum(int(d['pixels']) for d, *_ in records)
        values = [path.name, gap, phase, zone, len(records), n]
        for field, scale in [('e', 3*n), ('severe', 1), ('scaled_residual', 3*n*gap)]:
            def total(arm, i):
                return sum(int(row[arm][field+str(i)]) for row in records)
            before, after = total(0, 0), total(0, 1)
            swap, other = total(1, 1), total(2, 0)
            # Average both paths through the two-factor crossover.
            plan = (other-before+after-swap)/2
            render = (swap-before+after-other)/2
            if plan+render != after-before:
                raise ValueError('non-additive split')
            values.extend(round(v/scale, 6) for v in (before, after, plan, render))
        worst = max(records, key=lambda x: float(x[0]['worst_tile']))[0]
        yield [*values, worst['worst_tile'], worst['start'], worst['phase'], worst['x'], worst['y']]


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('path', type=Path)
    p.add_argument('--reference', type=Path)
    p.add_argument('--zone', nargs='*', default=['all'])
    args = p.parse_args()
    verify(args.path, args.reference)
    print('report gap phase zone frames pixels mae0 mae1 plan_mae render_mae severe0 severe1',
          'plan_severe render_severe res0 res1 plan_res render_res worst_tile t p x y')
    for row in effects(args.path, args.zone):
        print(*row)
