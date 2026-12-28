"""Validate full GPU frames and summarize paired device times once per source pair."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
from statistics import median

import scores
from cache_report import DRIVERS, digest, require

MANIFEST = '425b86a6c5ed368823ae1b06024f3b56e7ccc9aaca8b1a652f6dccdb2b585626'
ARMS = ('joined', 'quad', 'skip', 'tight')


def order(i, r, slot, arms=ARMS):
    n = len(arms)
    k = n-1-slot if r & 1 else slot
    return arms[(i+1+k+(r//2 if n > 2 else 0)) % n]


def edges():
    for i in range(18):
        n = 2+(i//3) % 3
        for phase in range(1, n):
            yield (i, phase), (i % 3, (i % 3)*n, n, None, None, None, None)


def score(rows, driver, h, kind='synthetic', *, arms=ARMS, rw1=None, periods=False):
    host = driver == 'host'
    rounds = 1 if host and kind != 'edge' else 4
    require(kind in ('edge', 'real', 'synthetic', 'rw1'), 'unknown workload')
    require(host or kind != 'edge', 'unexpected hardware workload')
    require((kind == 'rw1') == (rw1 is not None), 'unexpected controls')
    mode = 'shaders' if kind == 'real' else 'descriptor'
    controls = rw1 if rw1 is not None else (dict(edges()) if kind == 'edge' else scores.reference(mode, driver, h))
    require(len(controls) > 0 and len(rows) == len(controls) * len(arms) * rounds, 'missing rows')
    measurements, saved, anchors, factors = {}, {}, {}, {}
    fingerprint = hashlib.sha256()
    source = iter(rows)
    for r, i, phase in scores.ordered_schedule(mode, h, controls, rounds):
        pair, start, factor, _, left, right, original = controls[i, phase]
        factors[i] = factor
        for slot in range(len(arms)):
            row = next(source)
            require(list(row) == scores.FIELDS['shaders'] and all(row.values()), 'fields')
            require(tuple(int(row[k]) for k in ('driver', 'height', 'id', 'round', 'pair', 'start',
                                                'factor', 'phase', 'abandon', 'slot')) ==
                    (DRIVERS[driver][0], h, i, r, pair, start, factor, phase, int(r == 3), slot), 'order')
            arm = order(i, r, slot, arms)
            require(row['arm'] == arm, 'arm')
            require(all(0 <= int(row[k]) < 2**32 for k in ('crcA', 'crcB', 'ref', 'result')), 'checksum')
            inputs = (row['crcA'], row['crcB'])
            require(anchors.setdefault(i, inputs) == inputs, 'inconsistent input')
            if left is not None:
                require(inputs == (left, right), 'different inputs')
            if not host:
                require(row['ref'] == original, 'changed reference')
            require(all(row[k] == '0' for k in ('changed', 'maximum', 'high')) and
                    row['ref'] == row['result'], 'different pixels')
            require(saved.setdefault((i, phase), row['ref']) == row['ref'], 'changed output')
            ms = float(row['ms'])
            require(math.isfinite(ms) and ms > 0, 'GPU timestamp')
            require(measurements.setdefault((i, r, arm), (slot, ms)) == (slot, ms), 'changed pair time')
            fingerprint.update((','.join(v for k, v in row.items() if k != 'ms') + '\n').encode())
    result = dict(driver=driver, height=h, kind=kind, rounds=rounds, pairs=len(factors),
                  phases=len(controls), digest_without_timings=fingerprint.hexdigest())
    if not host:
        for arm in arms[1:]:
            result[arm] = {}
            groups = {'all': list(factors)}
            for n in (2, 3, 4):
                groups[str(n)] = [i for i, factor in factors.items() if factor == n]
            if kind in ('real', 'rw1'):
                for i in factors:
                    label = f'clip_{i//8:02d}' if kind == 'real' else controls[i, 1][3]
                    groups.setdefault(label, []).append(i)
            for label, group in groups.items():
                warm, balanced = [], []
                for i in group:
                    trials = []
                    for r in range(4):
                        first, before = measurements[i, r, arms[0]]
                        second, after = measurements[i, r, arm]
                        trials.append(after - before)
                        if r in (1, 2):
                            warm.append((before, after, int(second < first)))
                    balanced.append(sum(trials) / 4)
                entry = scores.timing(warm)
                entry['four_round_paired'] = round(median(balanced), 6)
                entry['four_round_faster'] = sum(d < 0 for d in balanced)
                if periods:
                    for r, phase in ((0, 'first'), (3, 'retry')):
                        pairs = []
                        for i in group:
                            first, before = measurements[i, r, arms[0]]
                            second, after = measurements[i, r, arm]
                            pairs.append((before, after, int(second < first)))
                        entry[phase] = scores.timing(pairs)['paired']
                result[arm][label] = entry
    return result


def cell(path, driver, h, kind='synthetic'):
    with path.open() as stream:
        result = score(list(csv.DictReader(stream)), driver, h, kind)
    logs = path.with_suffix('.err').read_text().splitlines()
    num, version = DRIVERS[driver]
    require(logs[0].startswith(f'driver={num} ' + (f'version={version} ' if version else '')), 'driver')
    require(logs[1:] == [name+' stages=01' for name in ARMS], 'Vulkan diagnostics or shader')
    if driver != 'host':
        result['sha256'] = digest(path)
    return result


def analyze(root, host):
    if host:
        rows = [cell(root / 'halo-real-720.csv', 'host', 720, 'real')]
        for h, key in [(720, 80), (1080, 67)]:
            rows.append(cell(root / f'halo-host-{h}.csv', 'host', h))
            for mode in ('DIRECT', 'COMPAT', 'PACKED', 'TRANSFER'):
                path = root / f'halo-edge-{h}-GPU_{mode}.csv'
                result = cell(path, 'host', key, 'edge')
                result.update(mode=mode, width=66 if key == 80 else 97)
                rows.append(result)
        return rows
    manifest = root / 'SHA256SUMS'
    require(digest(manifest) == MANIFEST, 'packet identity')
    hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    rows = []
    for driver in ('system', 'turnip'):
        for h in (720, 1080):
            path = root / f'{driver}-fg-{h}.csv'
            meta = json.loads(path.with_suffix('.json').read_text())
            require(meta['result'] == 0 and meta['app'] == hashes[f'fg-{h}'] and
                    meta['driver'] == driver, 'application identity')
            rows.append(cell(path, driver, h))
    return rows


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host), indent=2))
