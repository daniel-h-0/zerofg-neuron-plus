"""Check startup order, both persistent cache files, migration, pixels and warm frames."""
import argparse
import csv
import json
from pathlib import Path
from statistics import median

from quiet_probe import HERE, MANIFEST, pins, require
from cache_report import DRIVERS, digest
from fg_report import files
from policy_report import NAMES, observe, order, score


def sequence(i, driver):
    if i == 9:
        return ('lean',)
    pair = ('base', 'lean')
    return pair[::-1] if (i + int(driver == 'turnip')) % 2 else pair


def process(path, target, driver, h, slot, arm, mode, state, pids, hashes):
    lines = path.with_suffix('.err').read_text().splitlines()
    require(len(lines) == 2 and lines[0].startswith(f'driver={DRIVERS[target][0]} '), 'diagnostics')
    saved, ns, peer = files(lines[1], state, driver, mode)
    require(56 <= saved <= 4194304 + 24, 'file size')
    with path.open() as handle:
        rows = list(csv.DictReader(handle))
    require(rows and int(rows[0]['pid']) > 0 and int(rows[0]['pid']) not in pids, 'process reuse')
    pids.add(int(rows[0]['pid']))
    if target != 'host':
        meta = json.loads(path.with_suffix('.json').read_text())
        require(meta['app'] == hashes[f'{arm}-{h}'] and meta['driver'] == driver and
                meta['slot'] == slot and meta['result'] == 0, 'target executable or order')
    return (rows, saved, ns), peer


def comparisons(base, lean, samples):
    # One vote per process. A single warm launch includes two cycles of each factor.
    paired = {}
    for mode in NAMES:
        x, y = base[mode]['combined_trials'], lean[mode]['combined_trials']
        deltas = [round(b - a, 6) for a, b in zip(x, y, strict=True)]
        paired[mode] = dict(trials=deltas, median=median(deltas))
    hot = {}
    for k in (2, 3, 4):
        def collect(rows, field):
            return [float(r[field]) for r in rows[2:] if int(r['factor']) == k]

        hot[str(k)] = {}
        for field in ('record_ns', 'gpu_ms'):
            controls, trials = [], []
            for (a, *_), (b, *_) in zip(samples['base'][1:], samples['lean'][1:], strict=True):
                controls.append(median(collect(a, field)))
                trials.append(median(collect(b, field)))
            delta = [y - x for x, y in zip(controls, trials, strict=True)]
            hot[str(k)][field] = dict(launches=len(delta), base=median(controls), lean=median(trials),
                                      paired=round(median(delta), 7), faster=sum(d < 0 for d in delta))
    return dict(combined_ms=paired, warm=hot)


def analyze(root, host=False):
    return compare(root, host, pins(), MANIFEST)


def compare(root, host, hashes, manifest):
    if not host:
        require(digest(root / 'SHA256SUMS') == manifest, 'packet')
        legacy = HERE.parent / 'policy-results.json'
        require(digest(legacy) == 'b029e9351a6144522d9a0de39af4612e0e76da474f400c9ccc77849be3f7083c',
                'earlier controls')
        expected = {(r['driver'], r['height']): r['fingerprints'] for r in json.loads(legacy.read_text())}
    pids, results = set(), []
    for h in (720, 1080):
        drivers = ('system', 'turnip') if h == 720 else ('turnip', 'system')
        arms = ('base', 'lean')
        launch = {d: {k: [] for k in arms} for d in drivers}
        signatures = {d: {} for d in drivers}
        siblings = {d: {} for d in drivers}
        shared = {k: {} for k in arms}
        migration = {}
        for i in ([1, 2, 0, 9] if host else range(-1, 10)):
            mode = 2 if i == 9 else i if host else order(i)
            state = {k: {} for k in arms} if not host and i >= 0 and mode == 1 else shared
            for driver in drivers:
                target = 'host' if host else driver
                for slot, arm in enumerate(sequence(i, driver)):
                    name = f'{driver}-{h}-{i}.csv'
                    if host:
                        source = 'whole' if arm == 'base' else 'lean'
                        path = root / f'quiet-{source}-results' / name
                    else:
                        path = root / f'{arm}-{name}'
                    folder = state['base' if i == 9 else arm]
                    before = folder.get(driver, (0, 0))[0]
                    sample, sibling = process(path, target, driver, h, slot, arm, mode, folder, pids, hashes)
                    label = f'{arm}-{i}'
                    siblings[driver][label] = sibling
                    if not host:
                        signatures[driver][label] = [digest(path), digest(path.with_suffix('.err'))]
                    if i == 9:
                        migration[driver] = (sample, before)
                    else:
                        launch[driver][arm].append(sample)
        for driver in drivers:
            target = 'host' if host else driver
            samples = launch[driver]
            base = score(samples['base'], target, h)
            lean = score(samples['lean'], target, h, expected_setup=12)
            pixels = base['fingerprints']
            require(lean['fingerprints'] == pixels and (host or expected[driver, h] == pixels), 'different output')
            (rows, saved, ns), before = migration[driver]
            migrated = observe(rows, target, h, 2, before, dict(enumerate(pixels)), 12, ns)
            summary = dict(driver=target, folder=driver, height=h, fingerprints=pixels,
                           base_files=base['files'], lean_files=lean['files'], peer_bytes=siblings[driver],
                           migration=dict(before=before, saved=saved))
            if not host:
                summary.update(base=base, lean=lean, paired=comparisons(base, lean, samples),
                               migration_ms=round(migrated['combined'], 6), signatures=signatures[driver])
            results.append(summary)
    require(len(pids) == (28 if host else 84), 'process count')
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host), indent=2))
