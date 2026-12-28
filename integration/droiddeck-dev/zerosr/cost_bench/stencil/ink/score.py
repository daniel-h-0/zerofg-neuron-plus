"""Check exact identities and compare the uniform-motion experiment with its paired control."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
from statistics import median

from study import HERE, PACKET, build, inputs, require

ICD = {'system': 8, 'turnip': 18, 'host': 13}
VARIABLE = {'round', 'ms0', 'ms1', 'first', 'discarded'}


def schedule(scenes):
    pairs = []
    for name in scenes:
        for factor, gap in ((2, 1), (4, 2), (3, 3)):
            for t in range(0, 6, gap):
                pairs.append((name, t, factor, gap, 0))
    for broken in (1, 2):
        for t in range(6):
            pairs.append((next(iter(scenes)), t, 2, 1, broken))
    for index, (name, start, factor, gap, broken) in enumerate(pairs):
        scene = scenes[name]
        left, top, right, bottom = scene['crop']
        for phase in range(1, factor):
            tick = 2 * start + 2 * phase * gap // factor
            yield dict(id=index, case=name, broken=broken, start=start + 14, gap=gap, factor=factor, phase=phase,
                       tick=tick + 28, crcA=scene['frames'][start], crcB=scene['frames'][start + gap],
                       crcGT=scene['targets'][tick - 1], area=(right - left) * (bottom - top))


def read(path, driver, height):
    hashes = inputs()
    if driver != 'host':
        require(build.digest(path.parent / 'SHA256SUMS') == PACKET, 'hardware manifest')
        meta = json.loads(path.with_suffix('.json').read_text())
        require(meta['app'] == hashes[f'fg-{height}'] and meta['driver'] == driver and meta['result'] == 0,
                'hardware session')
    provenance = json.loads((HERE / f'clip-{height}.json').read_text())
    require(provenance['packet'] == hashes[f'clip-{height}.gz'], 'scene bytes')
    plan = list(schedule(provenance['scenes']))
    n = len(plan)
    with path.open() as f:
        rows = list(csv.DictReader(f))
    require(len(rows) == 4 * n, 'incomplete rounds')
    for i, row in enumerate(rows):
        round_id, index = divmod(i, n)
        for k, v in row.items():
            if k != 'case':
                row[k] = float(v) if k in ('ms0', 'ms1') else int(v)
                require(math.isfinite(row[k]) and row[k] >= 0, 'negative count')
        expected = dict(plan[index], driver=ICD[driver], height=height, round=round_id,
                        first=(round_id + plan[index]['id']) % 2, discarded=int(round_id == 3))
        require(all(row[k] == v for k, v in expected.items()), 'bad order, source or target')
        require(row['ms0'] > 0 and row['ms1'] > 0, 'missing GPU time')
        require(row['alpha'] == row['outside'] == 0, 'changed beyond paired measurement')
        if row['broken'] or row['start'] == 14 or '_clean_' in row['case']:
            require(not row['changed'], 'failed negative control')
        require(row['fixed'] - row['added'] == row['severe0'] - row['severe1'], 'severe pixel mismatch')
        require(row['changed'] == row['bars'] + row['hud'] + row['other'], 'region accounting')
        require(bool(row['changed']) == (row['crc0'] != row['crc1']), 'output identity')
        require(all(row[key] == rows[index][key] for key in row.keys() - VARIABLE), 'replay drift')
    return rows


def quality(group):
    fields = ('changed', 'fixed', 'added', 'worse', 'bars', 'hud', 'hud_added', 'hud_worse', 'other',
              'rgb0', 'rgb1', 'severe0', 'severe1')
    return dict(phases=len(group), peak=max(r['peak'] for r in group),
                **{k: sum(r[k] for r in group) for k in fields})


def timing(rows):
    # One timestamp pair surrounds the whole batch, even for ×4. A change
    # in any emitted phase qualifies the pair as active.
    pairs = {}
    for r in rows:
        if r['round'] not in (1, 2):
            continue
        values = (r['ms0'], r['ms1'], r['first'], '_clean_' in r['case'])
        entry = pairs.setdefault((r['round'], r['id']), [values, False])
        require(entry[0] == values, 'contradictory timings')
        entry[1] |= bool(r['changed'])
    groups = {}
    for (a, b, first, clean), changed in pairs.values():
        labels = ['all', 'active' if changed else 'inactive']
        if clean:
            labels.append('clean')
        for label in labels:
            groups.setdefault(label, []).append((b - a, first))
    result = {}
    for label, samples in groups.items():
        times = sorted(dt for dt, _ in samples)
        result[label] = dict(batches=len(times), median=round(median(times), 6),
                             p90=round(times[math.ceil(len(times) * .9) - 1], 6),
                             by_order=[round(median(dt for dt, o in samples if o == idx), 6) for idx in (0, 1)])
    return result


def compare(root, host=False):
    results = []
    for name in (('host',) if host else ('system', 'turnip')):
        for h in (720, 1080):
            path = root / f'{name}-fg-{h}.csv'
            rows = read(path, name, h)
            first = [r for r in rows if r['round'] == 0]
            canonical = json.dumps([{k: v for k, v in r.items() if k not in VARIABLE} for r in first],
                                   sort_keys=True).encode()
            report = dict(driver=name, height=h, rows=len(rows), sha256=build.digest(path),
                          measurements=hashlib.sha256(canonical).hexdigest(), all=quality(first))
            report['factor'] = {str(k): quality([r for r in first if r['factor'] == k]) for k in (2, 3, 4)}
            if not host:
                report['delta_ms'] = timing(rows)
            results.append(report)
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(compare(args.root, args.host), indent=2))
