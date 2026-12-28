#!/usr/bin/env python3
"""Summarize paired MAE, severe events and subframe residual from score.py."""
import argparse
import csv
from pathlib import Path
from collections import defaultdict


def summarize(paths, zones, by_phase):
    groups = defaultdict(list)
    for path in paths:
        with (path / 'targets.csv').open() as stream:
            for row in csv.DictReader(stream):
                if zones and row['zone'] not in zones:
                    continue
                label = int(row['phase'])
                if not label:
                    label = 'real'
                elif not by_phase:
                    label = 'generated'
                groups[(path.name, int(row['gap']), label, row['zone'])].append(row)
    if not groups:
        raise ValueError('no matching targets')
    for (name, gap, phase, zone), rows in groups.items():
        def total(field):
            return sum(int(row[field]) for row in rows)
        n = total('pixels')
        r = max(rows, key=lambda row: float(row['worst_tile']))
        yield [name, gap, phase, zone, len(rows), n, total('changed'),
               *[round(total(f'e{i}')/(3*n), 6) for i in range(2)],
               total('severe0'), total('severe1'), total('fixed'), total('added'),
               *[round(total(f'scaled_residual{i}')/(3*n*gap), 6) if phase != 'real'
                 else '-' for i in range(2)], round(float(r['worst_tile']), 6),
               r['start'], r['phase'], r['x'], r['y']]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('path', type=Path, nargs='+')
    parser.add_argument('--zone', nargs='*', default=['all'], help='omit values to show all masks')
    parser.add_argument('--by-phase', action='store_true')
    args = parser.parse_args()
    print('report gap phase zone frames pixels changed mae0 mae1 bad0 bad1 fixed added',
          'residual0 residual1 worst_tile t p x y')
    for row in summarize(args.path, args.zone, args.by_phase):
        print(*row)
