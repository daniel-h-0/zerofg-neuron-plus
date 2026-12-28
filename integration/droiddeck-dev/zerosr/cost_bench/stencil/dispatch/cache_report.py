"""Validate paired first-use observations and report medians without pooling drivers."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
from statistics import median

MANIFEST = '4cec0fc7ff860360f0ef026dbdb491fb1a337062aec4ac4075f630a183c1189d'
DRIVERS = {'host': (13, None), 'system': (8, 2150252597), 'turnip': (18, 109457507)}
MODES = ('off', 'empty', 'restored', 'abort', 'restored_abort')
STEPS = ('create', 'resize', 'prepare', 'middle', 'phases')


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def score(rows, driver, height):
    host = driver == 'host'
    rounds = 1 if host else 5
    expected, version = DRIVERS[driver]
    require(len(rows) == 1 + rounds * 5, 'incomplete rounds')
    pairs = set()
    summary = {}
    for i, r in enumerate(rows, start=-1):
        n = {k: float(v) if k.startswith('gpu_') else int(v) for k, v in r.items()}
        require(all(math.isfinite(v) and v >= 0 for k, v in n.items() if k not in ('round', 'rank')),
                'invalid measurement')
        require(n['driver'] == expected and n['height'] == height and (host or n['version'] == version),
                'unexpected driver or size')
        require(n['joined'] == int(not host), 'wrong descriptor path')
        require(n['gpu_mid'] > 0 and n['gpu_phases'] > 0, 'missing timestamps')
        pairs.add((n['middle_crc'], n['phases_crc']))
        index, rank = (-1, -1) if i < 0 else divmod(i, 5)
        mode = 1 if i < 0 else (rank + 2 * index) % 5
        require((n['round'], n['rank'], n['mode']) == (index, rank, mode), 'trial order')
        require(bool(n['prepare_ns']) == (mode >= 3), 'prepare order')
        if mode != 1:
            require(n['persisted'] == int(rows[0]['persisted']), 'seed changed')
        require(n['loaded'] == int(mode in (2, 4) and n['persisted'] > 0), 'cache load')
        if n['persisted']:
            require(56 <= n['persisted'] <= 4194304 + 24, 'file bounds')
        for step in STEPS:
            count = n[step + '_pipelines']
            require(0 <= n[step + '_compile_ns'] <= n[step + '_ns'], 'pipeline duration')
            require(n[step + '_cached'] == (count if mode in (1, 2, 4) else 0), 'cache callback')
            if not step == 'prepare':
                require(n[step + '_ns'] > 0, 'empty timing')
        require(sum(n[s + '_pipelines'] for s in STEPS) > 3, 'missing initial pipelines')
        if mode >= 3:
            require(n['middle_pipelines'] == n['phases_pipelines'] == 0, 'late pipeline')
        else:
            require(n['middle_pipelines'] == 2 and n['phases_pipelines'] == 1, 'lazy pass count')
        if i < 0:
            continue
        n['startup_ns'] = n['create_ns'] + n['resize_ns']
        n['combined_ns'] = sum(n[step + '_ns'] for step in STEPS)
        n['driver_ns'] = sum(n[step + '_compile_ns'] for step in STEPS)
        summary.setdefault(MODES[mode], []).append(n)
    require(len(pairs) == 1, 'different generated outputs')
    first = rows[0]
    result = dict(driver=driver, height=height, rounds=rounds, version=int(first['version']),
                  fingerprint=list(pairs.pop()), persisted=int(first['persisted']), median_ms={})
    for mode in MODES:
        values = summary[mode]
        result['median_ms'][mode] = {
            key.removesuffix('_ns'): round(median(r[key] for r in values) / (1e6 if key.endswith('_ns') else 1), 6)
            for key in ('startup_ns', 'prepare_ns', 'middle_ns', 'phases_ns', 'combined_ns',
                        'driver_ns', 'save_ns', 'gpu_mid', 'gpu_phases')
        }
    return result


def analyze(root, host):
    if not host:
        manifest = root / 'SHA256SUMS'
        require(digest(manifest) == MANIFEST, 'cache probe packet')
        hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    result = []
    for driver in (('host',) if host else ('system', 'turnip')):
        for height in (720, 1080):
            path = root / f'{driver}-fg-{height}.csv'
            if not host:
                meta = json.loads(path.with_suffix('.json').read_text())
                require(meta['app'] == hashes[f'fg-{height}'] and meta['result'] == 0
                        and meta['driver'] == driver, 'target executable')
            with path.open() as f:
                report = score(list(csv.DictReader(f)), driver, height)
            report['sha256'] = digest(path)
            result.append(report)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host), indent=2))
