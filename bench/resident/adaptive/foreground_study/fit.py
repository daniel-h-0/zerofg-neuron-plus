#!/usr/bin/env python3
"""Cross-check whether one threshold can safely disable a foreground decision."""
import argparse
from collections import defaultdict
import csv
from pathlib import Path


def key(r):
    return (r['clip'], int(r['height']), int(r['gap']), int(r['start']),
            int(r['x']) // 32, int(r['y']) // 32)


def features(points):
    """Only endpoint features. No reference pixels or class labels."""
    n = len(points)

    def ratio(fn):
        return round(100 * sum(fn(p) for p in points) / n)

    def mean(field):
        values = [p[field] for p in points if p[field] >= 0]
        return round(sum(values) / len(values)) if values else -1

    def both(p, prefix):
        return p[prefix + '_ab'] >= 0 and p[prefix + '_ba'] >= 0

    def margin(p, left, right):
        if not both(p, left) or not both(p, right):
            return False
        return all(p[left + suffix] + 4 < p[right + suffix] for suffix in ('_ab', '_ba'))

    return dict(
        both_visible=ratio(lambda p: both(p, 'camera')),
        fg_support=ratio(lambda p: both(p, 'fg') and max(p['fg_ab'], p['fg_ba']) <= 24),
        camera_wins=ratio(lambda p: margin(p, 'camera', 'fg')),
        local_wins=ratio(lambda p: margin(p, 'local', 'camera')),
        other_wins=ratio(lambda p: margin(p, 'other', 'local')),
        fg_wins=ratio(lambda p: margin(p, 'fg', 'camera')),
        interior=ratio(lambda p: p['mask'] == 3),
        coverage=ratio(lambda p: p['mask'] >= 2),
        overlay=ratio(lambda p: p['overlay_region'] != 0),
        changed_vote=ratio(lambda p: p['vote'] != p['ordinary']),
        speed=abs(points[0]['fg_x16']) + abs(points[0]['fg_y16']),
        **{field: mean(field) for field in ('still', 'gradient', 'fg_ab', 'fg_ba',
                                            'camera_ab', 'camera_ba', 'local_ab', 'local_ba')})


def samples(tiles, landings, arm):
    # Apply the same decision to every phase of the pair.
    targets = defaultdict(list)
    with tiles.open() as f:
        for r in csv.DictReader(f):
            if r['arm'] == arm:
                targets[key(r)].append(tuple(int(r[x]) for x in
                                             ('delta', 'fixed', 'added', 'pixels')))
    tree = 'after' if arm.startswith('candidate_') else 'before'
    records = {}
    with landings.open() as f:
        tile, points = None, []

        def flush():
            if tile is not None:
                if tile in records:
                    raise ValueError('duplicate landing tile')
                expected = min(32, tile[1] - 32 * tile[-1]) // 2
                if len(points) != expected:
                    raise ValueError('incomplete landing tile')
                records[tile] = features(points)

        for row in csv.DictReader(f):
            if row['tree'] != tree:
                continue
            here = key(row)
            if here not in targets:
                continue
            if here != tile:
                flush()
                tile, points = here, []
            points.append({k: int(v) for k, v in row.items() if k not in ('clip', 'tree')})
        flush()
    if targets.keys() != records.keys():
        raise ValueError(f'{len(targets.keys() - records.keys())} changed tiles lack observations')
    return [(k, records[k], v) for k, v in targets.items()]


def select(training):
    # One decision stump, formed from training observations only. Unknown
    # values always abstain. Demand both lower absolute error and no net
    # increase in severe pixels over the selected training examples.
    best, fit = (0, 0), None
    for field in training[0][1]:
        rows = defaultdict(list)
        for _, x, target in training:
            if x[field] >= 0:
                rows[x[field]].append(target)
        for descending in (False, True):
            gain = saved = count = 0
            for threshold in sorted(rows, reverse=descending):
                for target in rows[threshold]:
                    count += 1
                    for delta, fixed, added, _ in target:
                        gain -= delta
                        saved += fixed - added
                if count >= 64 and gain > 0 and saved >= 0 and (gain, saved) > best:
                    best = gain, saved
                    fit = (field, descending, threshold)
    return fit


def fires(rule, x):
    if not rule:
        return False
    field, descending, threshold = rule
    value = x[field]
    return value >= 0 and (value >= threshold if descending else value <= threshold)


def stats(rows, rule):
    changes = [(k[0], d, f, a, n) for k, x, target in rows if fires(rule, x)
               for d, f, a, n in target]
    return (len(changes), len({clip for clip, *_ in changes}),
            sum(d < 0 for _, d, *_ in changes), sum(d > 0 for _, d, *_ in changes),
            sum(d for _, d, *_ in changes), sum(f for _, _, f, _, _ in changes),
            sum(a for _, _, _, a, _ in changes),
            f'{max([0] + [d / (3 * n) for _, d, _, _, n in changes]):.6f}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tiles', type=Path)
    parser.add_argument('landings', type=Path)
    parser.add_argument('arm', help='one isolated arm, e.g. reference_no_repaint')
    parser.add_argument('--test', nargs='+', required=True, help='held-out clip names')
    args = parser.parse_args()
    if not args.arm.startswith(('reference_', 'candidate_')):
        parser.error('choose one consumer comparison')
    data = samples(args.tiles, args.landings, args.arm)
    train = [row for row in data if row[0][0] not in args.test]
    test = [row for row in data if row[0][0] in args.test]
    if not train or not test:
        parser.error('both partitions need changed tiles')
    fit = select(train)
    if fit:
        print('rule', fit[0], '>=' if fit[1] else '<=', fit[2])
    else:
        print('abstain')
    print('partition pair_tiles selected_phases clips wins losses delta fixed added worst_tile')
    for name, rows in (('train', train), ('test', test)):
        print(name, len(rows), *stats(rows, fit))


if __name__ == '__main__':
    main()
