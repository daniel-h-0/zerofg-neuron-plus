"""Compare complete restored-cache startup and recording across both driver orders."""
import argparse
import json
from pathlib import Path
from statistics import median

from pool_probe import HERE, MANIFEST, pins
from quiet_report import digest, process
from policy_report import observe, require


def sequence(period, backend):
    if period == -1:
        return ('base',)
    reverse = (period in (1, 2)) != (backend == 'turnip')
    return ('lean', 'base') if reverse else ('base', 'lean')


def paired(samples):
    result = {}
    for field in samples[0]['base']:
        left = [s['base'][field] for s in samples]
        right = [s['lean'][field] for s in samples]
        delta = [round(y - x, 8) for x, y in zip(left, right, strict=True)]
        require(len(delta) == 4, 'incomplete ABBA')
        values = dict(before=median(left), after=median(right), paired=round(median(delta), 8),
                      trials=delta, faster=sum(d < 0 for d in delta))
        for arm in ('base', 'lean'):
            group = [d for d, s in zip(delta, samples, strict=True) if next(iter(s)) == arm]
            require(len(group) == 2, 'unbalanced order')
            values[arm + '_first'] = round(median(group), 8)
        result[field] = values
    return result


def measure(rows, driver, h, mode, before, anchors, ns):
    stats = observe(rows, driver, h, mode, before, anchors, 12, ns)
    result = {key + '_ms': stats[key] for key in ('setup', 'combined', 'teardown')}
    for factor in (0, 2, 3, 4):
        group = [r for r in rows[2:] if not factor or int(r['factor']) == factor]
        label = 'x' + str(factor) if factor else 'all'
        result[label + '_record_ns'] = median(int(r['record_ns']) for r in group)
        result[label + '_gpu_ms'] = median(float(r['gpu_ms']) for r in group)
    return result


def qualifying(rows):
    """Restored setup must win in both order splits, with no pooled recording loss per cell."""
    cells = {(d, h) for d in ('system', 'turnip') for h in (720, 1080)}
    require(len(rows) == 4 and {(r['driver'], r['height']) for r in rows} == cells, 'driver coverage')
    costs = [r['paired'] for r in rows]
    return all(max(c[metric][field] for field in ('paired', 'base_first', 'lean_first')) < 0
               for c in costs for metric in ('setup_ms', 'combined_ms')) and all(
                   c['all_record_ns']['paired'] <= 0 for c in costs)


def analyze(root):
    manifest = root / 'SHA256SUMS'
    require(digest(manifest) == MANIFEST, 'packet')
    hashes = pins()
    legacy = HERE.parent / 'quiet-device.json'
    require(digest(legacy) == 'c5a2597102ec50a1befcbabfba7b7b2f2359fa4500169c3c3ae5bc5edd2f006c',
            'reference frames')
    expected = {(r['driver'], r['height']): r['fingerprints'] for r in json.loads(legacy.read_text())}
    pids, result = set(), []
    for h in (720, 1080):
        drivers = ('system', 'turnip') if h == 720 else ('turnip', 'system')
        state = {}
        paired_samples = {d: [] for d in drivers}
        files = {d: {} for d in drivers}
        for period in range(-1, 4):
            mode = 1 if period < 0 else 2
            for driver in drivers:
                pair = {}
                for slot, arm in enumerate(sequence(period, driver)):
                    path = root / f'{arm}-{driver}-{h}-{period}.csv'
                    before = state.get(driver, (0, 0))[0]
                    sample, other = process(path, driver, driver, h, slot, arm, mode, state, pids, hashes)
                    rows, saved, ns = sample
                    anchors = dict(enumerate(expected[driver, h]))
                    pair[arm] = measure(rows, driver, h, mode, before, anchors, ns)
                    files[driver][f'{arm}-{period}'] = dict(csv=digest(path), log=digest(path.with_suffix('.err')),
                                                            saved=saved, peer=other)
                if period >= 0:
                    paired_samples[driver].append(pair)
        for driver in drivers:
            result.append(dict(driver=driver, height=h, checksums=expected[driver, h],
                               files=files[driver], paired=paired(paired_samples[driver])))
    require(len(pids) == 36, 'process count')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    print(json.dumps(analyze(parser.parse_args().root), indent=2))
