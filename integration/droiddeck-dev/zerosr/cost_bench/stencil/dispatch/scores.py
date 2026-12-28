"""Check the direct Auto replay controls and count each timed pair only once."""

import argparse
import csv
import hashlib
import json
from math import ceil, isfinite
from pathlib import Path
from statistics import median

from dispatch_option import HERE, OPTIONS, build, require, verify_inputs

ARMS = tuple(k for k in OPTIONS if k != 'descriptor')
DRIVER = {'host': 13, 'system': 8, 'turnip': 18}
ROUNDS = {'descriptor': 6, 'shaders': 4}
FIELDS = {
    'shaders': ('driver height id round pair start factor phase abandon slot arm '
                'crcA crcB ref result changed maximum high ms').split(),
    'descriptor': ('driver height round id case trip mult phase first abort crcA crcB ref candidate '
                   'old_calls new_calls old_writes new_writes old_cpu_ns new_cpu_ns old_gpu_ms new_gpu_ms').split(),
}


def reference(mode, driver, height):
    """Ordinary direct output from the earlier independent two-arm comparisons."""
    recordings = mode == 'shaders' and height == 720
    folder = 'witness' if recordings else 'evidence'
    name = 'system' if driver == 'host' else driver
    filename = HERE.parent / folder / f'{name}-fg-{height}.csv'
    items = {}
    with filename.open() as f:
        for row in csv.DictReader(f):
            if row['round'] != '0':
                continue
            factor, phase = int(row['factor']), int(row['phase'])
            if recordings:
                pair = int(row['pair'])
                i, start = 8 * int(row['clip']) + pair, int(row['start'])
            else:
                i = int(row['id'])
                pair = i % 3 if i < 15 else 0
                start = pair * factor
            items[i, phase] = (pair, start, factor, row.get('case'), row['crcA'], row['crcB'], row['crc0'])
    require(len(items) == (280 if recordings else 105), 'missing control')
    return items


def order(i, r, slot):
    n = len(ARMS)
    return ARMS[(i + 1 + (n - 1 - slot if r % 2 else slot) + r // 2) % n]


def timing(samples):
    def p90(x):
        return sorted(x)[ceil(len(x) * .9) - 1]

    a, b, first = zip(*samples)
    delta = [y - x for x, y in zip(a, b)]
    result = dict(pairs=len(a), before=median(a), after=median(b), paired=median(delta),
                  faster=sum(d < 0 for d in delta), p90_before=p90(a), p90_after=p90(b), p90_paired=p90(delta))
    for flag, key in ((0, 'ordinary_first'), (1, 'trial_first')):
        group = [d for d, f in zip(delta, first) if flag == f]
        if group:
            result[key] = median(group)
    return {name: round(value, 6) for name, value in result.items()}


def ordered_schedule(mode, height, refs, rounds):
    # The shader recordings keep all four passes for a clip together.
    clips = mode == 'shaders' and height == 720
    for clip in range(20 if clips else 1):
        for r in range(rounds):
            for i, phase in refs:
                if not clips or i // 8 == clip:
                    yield r, i, phase


def validate(rows, mode, driver, height):
    expected = reference(mode, driver, height)
    host = driver == 'host'
    rounds = 1 if host else ROUNDS[mode]
    desc = mode == 'descriptor'
    arms = ('descriptor',) if desc else ARMS
    require(len(rows) == rounds * len(arms) * len(expected), 'incomplete or extra data')
    sequence = iter(rows)
    phases = {}
    clock = {}
    factors = {}
    reports = {k: [] for k in arms}
    fingerprint = hashlib.sha256()
    for r, i, phase in ordered_schedule(mode, height, expected, rounds):
        pair, start, factor, case, ca, cb, original = expected[i, phase]
        factors[i] = factor
        for slot in range(len(arms)):
            row = next(sequence)
            where = (driver, height, i, phase, r, slot)
            require(list(row) == FIELDS[mode] and all(row.values()), where)
            require((int(row['driver']), int(row['height']), int(row['id']), int(row['phase']), int(row['round']))
                    == (DRIVER[driver], height, i, phase, r), where)
            require((row['crcA'], row['crcB']) == (ca, cb), where)
            require(int(row['abort' if desc else 'abandon']) == int(not host and r == rounds - 1), where)
            require(int(row['mult' if desc else 'factor']) == factor, where)
            require(int(row['trip' if desc else 'pair']) == pair, where)
            if not host:
                require(row['ref'] == original, ('ordinary CRC', where))
            if desc:
                arm = 'descriptor'
                first = (r + i) % 2
                require(int(row['first']) == first and row['case'] == case, where)
                calls = ((32 if height == 720 else 36) * (factor - 1), 8 * (factor - 1) + 2)
                for metric in ('calls', 'writes'):
                    require(tuple(int(row[arm_name + '_' + metric]) for arm_name in ('old', 'new')) == calls, where)
                require(row['ref'] == row['candidate'], where)
                values = (int(row['old_cpu_ns']) / 1000, int(row['new_cpu_ns']) / 1000,
                          float(row['old_gpu_ms']), float(row['new_gpu_ms']))
                identity = (row['ref'], row['candidate'], 0, 0, 0)
            else:
                arm = order(i, r, slot)
                require(row['arm'] == arm and int(row['slot']) == slot and int(row['start']) == start, where)
                changed, maximum, high = (int(row[k]) for k in ('changed', 'maximum', 'high'))
                require(0 <= high <= changed <= height * (height * 16 // 9), where)
                require(0 <= maximum <= 255 and bool(changed) == bool(maximum), where)
                require(bool(high) == (maximum > 1) and bool(changed) == (row['result'] != row['ref']), where)
                require(arm != 'ref' or not changed, where)
                first = slot
                values = (float(row['ms']),)
                identity = (row['ref'], row['result'], changed, maximum, high)
            key = i, phase, arm
            require(all(0 <= int(c) < 2**32 for c in identity[:2]), where)
            require(all(v > 0 and isfinite(v) for v in values), where)
            require(phases.setdefault(key, identity) == identity, ('round mismatch', where))
            require(clock.setdefault((r, i, arm), (first, values)) == (first, values), ('repeated timing', where))
            fingerprint.update((','.join(row[k] for k in row if k != 'ms' and not k.endswith(('_ns', '_ms'))) + '\n').encode())
            if not r:
                reports[arm].append(identity)
        if not desc:
            require(len({phases[i, phase, a][0] for a in arms}) == 1, ('reference drift', where))
    result = dict(driver=driver, height=height, pairs=len(factors), phases=len(expected), rounds=rounds,
                  digest_without_timings=fingerprint.hexdigest())
    if desc:
        result['writes_per_pair'] = {m: [(32 if height == 720 else 36) * (m - 1), 8 * (m - 1) + 2]
                                     for m in (2, 3, 4)}
    for arm, values in reports.items():
        if arm == 'ref':
            continue
        stats = dict(changed_phases=sum(bool(v[2]) for v in values), pixels=sum(v[2] for v in values),
                     maximum=max(v[3] for v in values), above_one=sum(v[4] for v in values))
        if host:
            require(not stats['pixels'], 'host disagreement')
        else:
            for factor in (0, 2, 3, 4):
                timed = {'gpu_ms': []}
                if desc:
                    timed['cpu_us'] = []
                for r in range(1, rounds - 1):
                    for i, mult in factors.items():
                        if factor and mult != factor:
                            continue
                        pos, stamps = clock[r, i, arm]
                        if desc:
                            timed['cpu_us'].append((*stamps[:2], pos))
                            timed['gpu_ms'].append((*stamps[2:], pos))
                        else:
                            baseline, ordinary = clock[r, i, 'ref']
                            timed['gpu_ms'].append((ordinary[0], stamps[0], int(pos < baseline)))
                stats[str(factor or 'all')] = {unit: timing(group) for unit, group in timed.items()}
        result[arm] = stats
    return result


def load(path, mode, driver, height):
    with path.open() as f:
        rows = list(csv.DictReader(f))
    report = validate(rows, mode, driver, height)
    if driver == 'host':
        sealed = json.loads((HERE / 'software.json').read_text())[mode][str(height)]
        require(report['digest_without_timings'] == sealed['digest_without_timings'], 'software controls')
    else:
        meta = json.loads(path.with_suffix('.json').read_text())
        payload = dict(line.split()[::-1] for line in (HERE / (mode + '.sha256')).read_text().splitlines())
        require(meta['driver'] == driver and meta['app'] == payload[f'fg-{height}'] and meta['result'] == 0, path.name)
    return report


def check(root, mode, host):
    verify_inputs()
    drivers = ('host',) if host else ('system', 'turnip')
    if not host:
        require(build.digest(root / 'SHA256SUMS') == build.digest(HERE / (mode + '.sha256')), 'device packet')
    return [load(root / f'{d}-fg-{h}.csv', mode, d, h) for d in drivers for h in (720, 1080)]


def device_receipt(root, mode):
    """Make a scrubbed, compact receipt after checking the complete schedules."""
    checked = check(root, mode, False)
    rows = []
    sources = []
    fields = 'pairs before after paired faster p90_before p90_after p90_paired ordinary_first trial_first'.split()
    for result in checked:
        driver, h = result['driver'], result['height']
        path = root / f'{driver}-fg-{h}.csv'
        arms = ARMS[1:] if mode == 'shaders' else ('descriptor',)
        for arm in arms:
            stats = result[arm]
            require(all(stats[k] == 0 for k in ('pixels', 'changed_phases', 'above_one', 'maximum')),
                    'non-identical hardware trial')
            for factor in ('all', '2', '3', '4'):
                for unit, values in stats[factor].items():
                    rows.append([driver, h, arm, factor, unit, *(values[k] for k in fields)])
        sources.append(dict(driver=driver, height=h, source=build.digest(path),
                            identity=result['digest_without_timings'], pairs=result['pairs'],
                            phases=result['phases'], rounds=result['rounds']))
    return dict(packet=build.digest(root / 'SHA256SUMS'), changed_pixels=0, sources=sources,
                columns=['driver', 'height', 'arm', 'factor', 'unit', *fields], timings=rows)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=ROUNDS)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    parser.add_argument('--recorded', action='store_true', help='also match the exact recorded phone timings')
    args = parser.parse_args()
    if args.recorded:
        require(not args.host, 'recorded means phone')
        report = device_receipt(args.root, args.mode)
        require(report == json.loads((HERE / 'hardware.json').read_text())[args.mode], 'recorded phone run')
        print('Recorded phone measurements match.')
    else:
        print(json.dumps(check(args.root, args.mode, args.host), indent=2))
