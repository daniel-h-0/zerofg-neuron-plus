"""Verify the complete four-repetition original or filtered offscreen replay."""
import argparse
from collections import defaultdict
import csv
import json
import math
from pathlib import Path
from statistics import median

from packet import EVIDENCE, digest, receipt

FIELDS = ('driver height round id case start factor phase first discarded '
          'crcA crcB crcGT crc0 crc1 ms0 ms1 body changed worse stray rgb0 rgb1 '
          'severe0 severe1 fixed added bar0 bar1 alpha late early mismatch off deltaA deltaB').split()
DRIVER = {'system': 8, 'host': 13, 'turnip': 18}
MATCHED = ('town_clean', 'forest_clean', 'town_slats', 'town_blind', 'forest_slats')
MOVING = ('reed', 'rising', 'reverse', 'same-ink', 'cross-ink', 'soft', 'screen', 'pan')
VETO = ('edge', 'stopped', 'flash', 'arrive', 'blink', 'cut', 'repaint', 'single-ink',
        'fast', 'dim', 'micro', 'tiny', 'opposed', 'same-split')
PAIRS = ([(k, t, 2) for k in MATCHED for t in (17, 18, 19)] +
         [(k, 0, n) for k in MOVING for n in (2, 3, 4)] + [(k, 0, 4) for k in VETO])


FILTERED = EVIDENCE.parent / 'filtered'
FILTERED_REPORTS = 'd62ecb4c3decb6d868776f0d72fb06511a4c7279920b0d00fdaf8cb6f99f37af'


def filtered_pairs():
    for method in ('raw', 'half', 'box', 'contrast'):
        for case in ('town_clean', 'town_slats', 'forest_slats'):
            for t in (17, 18, 19):
                yield f'{method}.{case}', t, 2
        if method != 'raw':
            cases = ('reed', 'cross-ink', 'soft') if method == 'half' else MOVING + VETO
            for case in cases:
                yield f'{method}.{case}', 0, 4


def category(case):
    if case in MATCHED:
        return 'clean' if case.endswith('_clean') else 'matched'
    if case in ('reed', 'rising', 'reverse'):
        return 'new'
    if case in ('same-ink', 'cross-ink', 'screen'):
        return 'crossing'
    return 'reject'


def require(ok, details):
    if not ok:
        raise ValueError(f'Invalid stencil report ({details})')


def timings(samples):
    before, after = zip(*samples)
    delta = [b - a for a, b in samples]
    def p90(items):
        return sorted(items)[math.ceil(len(items) * .9) - 1]
    return dict(pairs=len(samples), control_median_ms=round(median(before), 4),
                trial_median_ms=round(median(after), 4), paired_median_ms=round(median(delta), 4),
                paired_p90_ms=round(p90(delta), 4), trial_p90_ms=round(p90(after), 4),
                remaining_60hz_ms_at_p90=round(1000 / 60 - p90(after), 4))


def load(path):
    with path.open(newline='') as f:
        reader = csv.DictReader(f)
        require(reader.fieldnames == FIELDS, 'header')
        return list(reader)


def official(name, filtered=False):
    if filtered:
        manifest = FILTERED / 'reports.sha256'
        require(digest(manifest) == FILTERED_REPORTS, 'filtered evidence list has changed')
        reports = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
        require(name in reports and digest(FILTERED / name) == reports[name], name)
        return FILTERED / name
    path = EVIDENCE / name
    require(digest(path) == receipt()['csv'][name]['sha256'], 'device CSV has changed')
    return path


def verify(path, height, driver, filtered=False):
    require(height in (720, 1080) and driver in DRIVER, 'driver or height')
    # Cross-driver inputs must match the pinned original Qualcomm record.
    reference = load(official(f'system-fg-{height}.csv', filtered))
    pairs = list(filtered_pairs()) if filtered else PAIRS
    phases = 177 if filtered else 105
    rows = load(path)
    require(len(rows) == len(reference) == 4 * phases, 'row count')
    size = height * (height * 16 // 9)
    totals = defaultdict(lambda: defaultdict(int))
    samples = defaultdict(list)
    first_run = {}
    index = 0
    for repeat in range(4):
        for i, (case, start, factor) in enumerate(pairs):
            active = False
            method, _, name = case.rpartition('.')
            group = category(name)
            categories = (group, method, f'{method}-{group}') if method else (group,)
            for phase in range(1, factor):
                row = rows[index]
                where = f'row {index + 1}, {case}'
                index += 1
                require(set(row) == set(FIELDS) and row['case'] == case, where)
                value = {k: (float(v) if k in ('ms0', 'ms1') else int(v))
                         for k, v in row.items() if k != 'case'}
                keys = ('driver', 'height', 'round', 'id', 'start', 'factor', 'phase', 'first', 'discarded')
                expected = (DRIVER[driver], height, repeat, i, start, factor, phase,
                            (i + repeat) % 2, int(repeat == 3))
                require(tuple(value[k] for k in keys) == expected, where)
                require(all(row[k] == reference[index-1][k] for k in ('crcA', 'crcB', 'crcGT')), where)
                require(all(0 <= value[k] < 2**32 for k in ('crc0', 'crc1')), where)

                changes = value['changed']
                require(all(0 <= value[k] <= size for k in FIELDS[17:-2]
                            if k not in ('rgb0', 'rgb1')), where)
                require(0 <= value['rgb1'] <= value['rgb0'] <= 765 * size, where)
                require(value['severe0'] - value['fixed'] == value['severe1'], where)
                require(value['bar0'] - value['fixed'] == value['bar1'], where)
                require(value['bar0'] <= min(value['body'], value['severe0']), where)
                require(value['fixed'] <= changes <= value['body'], where)
                require(changes >= max(value['early'], value['late']), where)
                require(max(abs(value['deltaA']), abs(value['deltaB'])) <= 765 * changes, where)
                require((value['crc0'] != value['crc1']) == bool(changes) ==
                        (value['rgb0'] != value['rgb1']), where)
                require(not any(value[k] for k in ('worse', 'stray', 'added', 'alpha', 'mismatch', 'off')), where)
                if group in ('clean', 'reject'):
                    require(changes == 0, where)
                active |= bool(changes)
                proof = tuple(row[k] for k in FIELDS[10:] if k not in ('ms0', 'ms1'))
                if repeat:
                    require(proof == first_run[i, phase], where)
                else:
                    first_run[i, phase] = proof
                    for label in categories:
                        group_totals = totals[label]
                        group_totals['phases'] += 1
                        group_totals['activated'] += bool(changes)
                        for key in FIELDS[17:]:
                            group_totals[key] += value[key]

                pair_time = value['ms0'], value['ms1']
                require(all(math.isfinite(t) and 0 < t < 3000 for t in pair_time), where)
                if phase == 1:
                    sample = pair_time
                else:
                    require(pair_time == sample, where)
            if repeat in (1, 2):
                for key in ('all', *categories, 'on' if active else 'off', 'x' + str(factor)):
                    samples[key].append(sample)
    require(index == 4 * phases and len(first_run) == phases and
            len(samples['all']) == 2 * len(pairs), 'schedule')
    if filtered:
        require(totals['raw-matched']['activated'] == 6, 'missing raw improvements')
        for method in ('half', 'box', 'contrast'):
            require(totals[method]['fixed'] > 0, method)
    else:
        require(totals['matched']['activated'] == 9, 'missing matched improvements')
    for group in ('matched', 'new', 'crossing'):
        require(totals[group]['fixed'] > 0, group)
    return {'driver': driver, 'height': height, 'scores': dict(totals),
            'timing': {} if driver == 'host' else {k: timings(v) for k, v in samples.items()}}


def verify_evidence(filtered=False):
    return [verify(official(f'{driver}-fg-{h}.csv', filtered), h, driver, filtered)
            for driver in ('system', 'turnip') for h in (720, 1080)]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('csv', nargs='?', type=Path)
    parser.add_argument('--driver', choices=DRIVER)
    parser.add_argument('--height', type=int, choices=(720, 1080))
    parser.add_argument('--filtered', action='store_true')
    args = parser.parse_args()
    if bool(args.csv) != bool(args.driver) or bool(args.csv) != bool(args.height):
        parser.error('Supply the CSV, driver and height together')
    records = ([verify(args.csv, args.height, args.driver, args.filtered)]
               if args.csv else verify_evidence(args.filtered))
    print(json.dumps(records, sort_keys=True, indent=2))
