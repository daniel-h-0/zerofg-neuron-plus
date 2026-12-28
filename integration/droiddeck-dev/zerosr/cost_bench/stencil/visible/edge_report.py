"""Check paired edge-quality trials against prior ordinary frames and ordered GPU timings."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path

from rim_probe import COST, HERE, PACKET, build, require
from subset import IDS
from cache_report import DRIVERS
from scores import timing

METRICS = ('moved', 'fixed', 'added', 'delta', 'adj')
FIELDS = ('driver height id round start factor phase left right truth ordinary candidate '
          'moved fixed added delta adj maximum pos0 ms0 pos1 ms1 pos2 ms2 pos3 ms3').split()


def controls(driver, height):
    name = 'system' if driver == 'host' else driver
    folder = 'witness' if height == 720 else 'evidence'
    if height == 720:
        with (HERE.parent / 'witness/inputs.csv').open() as f:
            clips = list(dict.fromkeys(r['clip'] for r in csv.DictReader(f)))
    data = {}
    with (HERE.parent / folder / f'{name}-fg-{height}.csv').open() as f:
        for row in csv.DictReader(f):
            if row['round'] != '0':
                continue
            factor = int(row['factor'])
            if height == 720:
                clip = int(row['clip'])
                if clip not in IDS:
                    continue
                label = clips[clip]
                index = IDS.index(clip) * 8 + int(row['pair'])
                start = int(row['start'])
            else:
                label = row['case']
                index = int(row['id'])
                start = index % 3 * factor if index < 15 else 0
            checks = tuple(int(row[k]) for k in ('crcA', 'crcB', 'crcGT', 'crc0'))
            data[index, int(row['phase'])] = (label, start, factor, checks)
    require(len(data) == (112 if height == 720 else 105), 'phase controls')
    return data


def quality(items):
    return dict(phases=len(items), better=sum(r['delta'] < 0 for r in items),
                worse=sum(r['delta'] > 0 for r in items), changed=sum(bool(r['moved']) for r in items),
                maximum=max(r['maximum'] for r in items), **{k: sum(r[k] for r in items) for k in METRICS})


def schedule(data, h, rounds):
    for clip in range(len(IDS) if h == 720 else 1):
        for repeat in range(rounds):
            for index, phase in data:
                if h != 720 or clip == index // 8:
                    yield index, repeat, phase


def score(rows, driver, h, *, profile=None):
    data = controls(driver, h)
    host = driver == 'host'
    rounds = 1 if host else 4
    require(len(rows) == len(data) * rounds, 'missing measurements')
    result, times, labels, factors = {}, {}, {}, {}
    checksum = hashlib.sha256()
    for row, (index, repeat, phase) in zip(rows, schedule(data, h, rounds), strict=True):
        require(list(row) == FIELDS, 'columns')
        value = {k: float(v) if k.startswith('ms') else int(v) for k, v in row.items()}
        label, start, n, check = data[index, phase]
        require(tuple(value[k] for k in FIELDS[:7]) == (DRIVERS[driver][0], h, index, repeat, start, n, phase),
                'wrong phase, trial or driver')
        require(tuple(value[k] for k in FIELDS[7:10]) == check[:3], 'input or truth')
        require(host or value['ordinary'] == check[3], 'changed ordinary output')
        require(all(0 <= value[k] < 2**32 for k in ('ordinary', 'candidate')), 'invalid output')
        stats = {k: value[k] for k in FIELDS[10:18]}
        require(result.setdefault((index, phase), stats) == stats, 'changing quality')
        moved = stats['moved']
        require(0 <= moved <= h * (h * 16 // 9) and min(stats['fixed'], stats['added']) >= 0 and
                stats['fixed'] + stats['added'] <= moved and abs(stats['delta']) <= 765 * moved and
                (phase > 1 or stats['adj'] == 0), 'impossible score')
        require(0 <= stats['maximum'] <= 255 and bool(moved) == bool(stats['maximum']) ==
                (stats['ordinary'] != stats['candidate']), 'change flags')
        for slot in range(4):
            arm = (index + 1 + (3 - slot if repeat % 2 else slot)) % 4
            ms = value[f'ms{arm}']
            require(value[f'pos{arm}'] == slot and math.isfinite(ms) and ms > 0, 'timing or order')
            require(times.setdefault((index, repeat, arm), (slot, ms)) == (slot, ms), 'per-pair timing')
        labels[index], factors[index] = label, n
        checksum.update((','.join(str(v) for k, v in row.items() if not k.startswith('ms')) + '\n').encode())
    report = dict(driver=driver, height=h, pairs=len(labels), rounds=rounds, quality=quality(list(result.values())),
                  digest_without_timings=checksum.hexdigest())
    report['scenes'] = {name: quality([v for (i, _), v in result.items() if labels[i] == name])
                        for name in dict.fromkeys(labels.values())}
    if profile is not None:
        if not host:
            report.update(profile(times, labels, factors))
    elif not host:
        for before, after in ((0, 1), (0, 2), (2, 3)):
            costs = {}
            for group in ('all', 2, 3, 4):
                samples = []
                for i, n in factors.items():
                    if group not in ('all', n):
                        continue
                    for r in (1, 2):
                        a, x = times[i, r, before]
                        b, y = times[i, r, after]
                        samples.append((x, y, int(b < a)))
                costs[str(group)] = timing(samples)
            report[COST[before] + '_to_' + COST[after]] = costs
    return report


def analyze(root, host=False, *, packet=PACKET, prefix='edge', names=COST, profile=None):
    if not host:
        manifest = root / 'SHA256SUMS'
        require(build.digest(manifest) == packet, 'packet')
        hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    result = []
    for driver in (('host',) if host else ('system', 'turnip')):
        for h in (720, 1080):
            path = root / (f'{prefix}-host-{h}.csv' if host else f'{driver}-fg-{h}.csv')
            lines = path.with_suffix('.err').read_text().splitlines()
            number, version = DRIVERS[driver]
            require(lines[0].startswith(f'driver={number} ' + (f'version={version} ' if version else '')) and
                    lines[1:] == [k + ' stages=0b' for k in names], 'driver, stage or diagnostics')
            with path.open() as stream:
                r = score(list(csv.DictReader(stream)), driver, h, profile=profile)
            if not host:
                meta = json.loads(path.with_suffix('.json').read_text())
                require(meta['driver'] == driver and meta['app'] == hashes[f'fg-{h}'] and
                        meta['result'] == 0, 'application identity')
                r['sha256'] = build.digest(path)
            result.append(r)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host), indent=2))
