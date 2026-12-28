"""Validate private direct ReallyZero pair scores on twenty retained recordings."""

import argparse
import csv
import hashlib
import json
import math
from collections import defaultdict
from pathlib import Path
from statistics import median

ROOT = Path(__file__).resolve().parent
REPORTS = '4e47fbd9edf5d39b13110bee571c461e9ab61dd2e0d1080f49084bab95602856'
INPUTS = '619f655121feb273b64a36ce540c2a49ae471813f3cb571a3ac57523002e49b0'
DRIVERS = {'host': 13, 'system': 8, 'turnip': 18}
MEASURES = 'rgb q severe single worst vertical horizontal temporal'.split()
ORDER = 'driver clip round pair start factor phase first discarded crcA crcB crcGT'.split()
FIELDS = (
    ORDER
    + 'crc0 crc1 ms0 ms1 changed better worse fixed added best_gain worst_loss'.split()
    + [item + str(index) for index in (0, 1) for item in MEASURES]
)
LIMIT = 1280 * 720


def require(ok, reason):
    if not ok:
        raise ValueError('Invalid witness measurement (' + str(reason) + ')')


def references():
    path = ROOT / 'inputs.csv'
    require(hashlib.sha256(path.read_bytes()).hexdigest() == INPUTS, 'input manifest')
    with path.open() as f:
        refs = list(csv.DictReader(f))
    clips = list(dict.fromkeys(r['clip'] for r in refs))
    require(len(clips) == 20 and len(refs) == 180, 'source count')
    require(
        [(r['clip'], int(r['frame'])) for r in refs] == [(clip, n) for clip in clips for n in range(9)],
        'source order',
    )
    return clips, [[int(r['rgba_crc32']) for r in refs[i : i + 9]] for i in range(0, 180, 9)]


def schedule():
    for gap in (2, 3, 4):
        for start in range(0, 9 - gap, gap):
            yield gap, start


def require_metrics(v, where):
    n = v['changed']
    require(all(v[k] >= 0 for k in FIELDS if k not in ('ms0', 'ms1')), where)
    require(0 <= v['crc0'] < 2**32 and 0 <= v['crc1'] < 2**32, where)
    require((v['crc0'] != v['crc1']) == bool(n), where)
    require(v['worse'] + v['better'] <= n <= LIMIT and v['fixed'] + v['added'] <= n, where)
    require(v['severe0'] - v['fixed'] == v['severe1'] - v['added'] >= 0, where)
    require(max(v['best_gain'], v['worst_loss']) <= 765 * min(n, 1024), where)
    before = v['rgb0']
    after = v['rgb1']
    require(-765 * v['better'] <= after - before <= 765 * v['worse'], where)
    require(abs(v['q1'] - v['q0']) <= 3 * 255**2 * n, where)
    require((v['best_gain'] or v['worst_loss']) or before == after, where)
    for i in ('0', '1'):
        require(v['single' + i] <= v['severe' + i] <= LIMIT, where)
        require(v['worst' + i] <= min(765 * 1024, v['rgb' + i]), where)
        require(v['rgb' + i] <= v['q' + i] <= 255 * v['rgb' + i] <= 765 * 255 * LIMIT, where)
        require(64 * v['severe' + i] <= v['rgb' + i], where)
        require(920 * v['worst' + i] >= v['rgb' + i], where)
        require(v['vertical' + i] <= 1280 * 719 * 510**2, where)
        require(v['horizontal' + i] <= 1279 * 720 * 510**2, where)
        require(v['temporal' + i] <= 1530 * LIMIT, where)
        if v['start'] == 0 and v['phase'] == 1:
            require(v['temporal' + i] == 0, where)
        if not n:
            require(all(v[k + '0'] == v[k + '1'] for k in MEASURES if k != 'temporal'), where)


def score(rows):
    def sums(key):
        return sum(v[key] for v in rows)

    result = dict(
        phases=len(rows),
        affected=sum(bool(v['changed']) for v in rows),
        improved=sum(v['rgb0'] > v['rgb1'] for v in rows),
        regressed=sum(v['rgb0'] < v['rgb1'] for v in rows),
    )
    for key in ('changed', 'better', 'worse', 'fixed', 'added'):
        result[key] = sums(key)
    for key in MEASURES:
        result[key] = sums(key + '1') - sums(key + '0')
    result['baseline_severe'] = sums('severe0')
    result['mae_delta'] = result['rgb'] / (3 * LIMIT * len(rows))
    result['worst_gain'] = max(v['best_gain'] for v in rows)
    result['worst_loss'] = max(v['worst_loss'] for v in rows)
    return result


def timing(rows):
    before, after = zip(*rows)
    diff = [b - a for a, b in rows]

    def p90(values):
        return sorted(values)[math.ceil(0.9 * len(values)) - 1]

    return dict(
        pairs=len(rows),
        control_ms=round(median(before), 5),
        trial_ms=round(median(after), 5),
        paired_change_ms=round(median(diff), 5),
        paired_p90_ms=round(p90(diff), 5),
        trial_p90_ms=round(p90(after), 5),
        fg_headroom_60hz_ms=round(1000 / 60 - p90(after), 5),
    )


def verify(path, driver, smoke=False):
    require(driver in DRIVERS and (not smoke or driver == 'host'), 'driver or smoke mode')
    clips, inputs = references()
    rounds = 1 if smoke else 4
    with path.open(newline='') as f:
        reader = csv.DictReader(f)
        require(reader.fieldnames == FIELDS, 'header')
        rows = list(reader)
    require(len(rows) == 280 * rounds, 'sample count')
    j = 0
    proof = {}
    scores = defaultdict(list)
    samples = defaultdict(list)
    # Only round zero holds independent score data. The two timed rounds
    # and discarded-command rerun must reproduce its output CRCs.
    for index, clip in enumerate(clips):
        truth = inputs[index]
        for r in range(rounds):
            for pair, (gap, start) in enumerate(schedule()):
                pair_time = None
                active = False
                for phase in range(1, gap):
                    row = rows[j]
                    j += 1
                    where = f'row {j}, clip {index}, repeat {r}, factor {gap}, step {start}+{phase}'
                    require(set(row) == set(FIELDS) and all(v is not None for v in row.values()), where)
                    v = {
                        k: (float(value) if k in ('ms0', 'ms1') else int(value))
                        for k, value in row.items()
                    }
                    known = (
                        DRIVERS[driver],
                        index,
                        r,
                        pair,
                        start,
                        gap,
                        phase,
                        (index + r + pair) % 2,
                        int(r == 3),
                        truth[start],
                        truth[start + gap],
                        truth[start + phase],
                    )
                    require(tuple(v[k] for k in ORDER) == known, where)
                    require_metrics(v, where)
                    values = (v['ms0'], v['ms1'])
                    require(all(math.isfinite(cost) and 0 < cost < 3000 for cost in values), where)
                    if phase == 1:
                        pair_time = values
                    else:
                        require(values == pair_time, where)
                    active |= bool(v['changed'])
                    key = (index, pair, phase)
                    digest = tuple(v[k] for k in FIELDS[9:] if k not in ('ms0', 'ms1'))
                    if r:
                        require(proof[key] == digest, where)
                    else:
                        proof[key] = digest
                        for category in ('all', clip, 'x' + str(gap)):
                            scores[category].append(v)
                if r in (1, 2):
                    for category in ('all', clip, 'x' + str(gap), 'on' if active else 'off'):
                        samples[category].append(pair_time)
    require(len(proof) == 280 and j == len(rows) and (smoke or len(samples['all']) == 320), 'coverage')
    return dict(
        driver=driver,
        clips=len(clips),
        rows=j,
        scores={k: score(v) for k, v in scores.items()},
        timing={k: timing(v) for k, v in samples.items()} if driver != 'host' else {},
    )


def official(name):
    path = ROOT / 'reports.sha256'
    require(hashlib.sha256(path.read_bytes()).hexdigest() == REPORTS, 'report manifest')
    pins = {
        filename: digest
        for digest, filename in (line.split() for line in path.read_text().splitlines())
    }
    require(name in pins, 'report name')
    report = ROOT / name
    require(hashlib.sha256(report.read_bytes()).hexdigest() == pins[name], 'report digest')
    return report


def verify_evidence():
    official('software.csv')
    return [verify(official(driver + '-fg-720.csv'), driver) for driver in ('system', 'turnip')]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report', nargs='?', type=Path)
    parser.add_argument('--driver', choices=DRIVERS)
    parser.add_argument('--smoke', action='store_true')
    args = parser.parse_args()
    if bool(args.report) != bool(args.driver) or (args.smoke and args.driver != 'host'):
        parser.error('Supply report and --driver together, with --smoke only for host')
    result = verify(args.report, args.driver, args.smoke) if args.report else verify_evidence()
    print(json.dumps(result, sort_keys=True, indent=2))
