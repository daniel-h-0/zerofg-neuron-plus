"""Compare the original all-effects cache policy against no application cache after process restart."""
import argparse
import csv
import json
import math
from pathlib import Path
import re
from statistics import median

from cache_report import DRIVERS, digest, require

MANIFEST = 'e89aabf4b8be0822afe0345c812126c8663b9f18928b5612c47db0a040af1402'
NAMES = ('off', 'empty', 'restored')


def order(index):
    return 1 if index < 0 else (index % 3 + index // 3) % 3


def observe(rows, driver, h, mode, prior, anchors, expected_setup, close_ns):
    """Validate one launch against its own input cache and the established frame sequence."""
    require(len(rows) == (5 if driver == 'host' else 8), 'frame count')
    require(expected_setup in (12, 14), 'unsupported setup count')
    identifier, version = DRIVERS[driver]
    pid = int(rows[0]['pid'])
    setup = int(rows[0]['setup_ns'])
    summary = dict(setup=setup / 1e6, teardown=close_ns / 1e6)
    hot = {2: [], 3: [], 4: []}
    for j, raw in enumerate(rows):
        n = {k: float(v) if k == 'gpu_ms' else int(v) for k, v in raw.items()}
        factor = (2, 4)[j] if j < 2 else 2 + (j - 2) % 3
        require(n['driver'] == identifier and n['height'] == h and n['pid'] == pid and
                (version is None or n['version'] == version), 'driver or process')
        require([n[k] for k in ('mode', 'frame', 'factor')] == [mode, j, factor], 'sequence')
        require(n['setup_n'] == expected_setup and n['setup_ns'] == setup and setup > 0, 'setup')
        require(n['before'] == (0 if mode == 1 else prior) and n['loaded'] == int(mode == 2), 'restore')
        require(n['compile_n'] == (2, 1, 0)[min(j, 2)] and
                n['cached'] == (n['compile_n'] if mode else 0), 'late creation')
        require(n['record_ns'] > 0 and n['gpu_ms'] > 0 and math.isfinite(n['gpu_ms']), 'timing')
        require(0 <= n['crc'] < 2**32 and anchors.setdefault(j, n['crc']) == n['crc'], 'pixels')
        if j < 2:
            summary[f'first_x{factor}'] = n['record_ns'] / 1e6
        else:
            hot[factor].append(n['gpu_ms'])
    summary['combined'] = summary['setup'] + summary['first_x2'] + summary['first_x4']
    for factor, times in hot.items():
        summary[f'hot_x{factor}'] = median(times)
    return summary


def score(samples, driver, h, *, expected_setup=14):
    host = driver == 'host'
    positions = [1, 2, 0] if host else list(range(-1, 9))
    require(len(samples) == len(positions), 'process count')
    pids, anchors, groups, bytes_out = set(), {}, {}, []
    prior = 0
    for i, (rows, saved, close_ns) in zip(positions, samples, strict=True):
        mode = i if host else order(i)
        require(len(rows) == (5 if host else 8), 'frame count')
        require(56 <= saved <= 4194304 + 24 and close_ns > 0, 'file or timing')
        pid = int(rows[0]['pid'])
        require(pid > 0 and pid not in pids, 'process reuse')
        pids.add(pid)
        summary = observe(rows, driver, h, mode, prior, anchors, expected_setup, close_ns)
        if mode == 0:
            require(saved == prior, 'off mutated cache')
        if host or i < 0 or mode == 2:
            prior = saved
        bytes_out.append(saved)
        if host or i >= 0:
            groups.setdefault(NAMES[mode], []).append(summary)
    result = dict(driver=driver, height=h, files=bytes_out, fingerprints=list(anchors.values()))
    for mode in NAMES:
        group = groups[mode]
        require(len(group) == (1 if host else 3), 'mode count')
        result[mode] = {k: round(median(item[k] for item in group), 6) for k in group[0]}
        result[mode]['combined_trials'] = [round(item['combined'], 6) for item in group]
    return result


def analyze(root, host=False):
    if not host:
        manifest = root / 'SHA256SUMS'
        require(digest(manifest) == MANIFEST, 'packet identity')
        hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
        control = Path(__file__).with_name('cache-results.json')
        require(digest(control) == 'bc51a144bdeba4127486f6f10fa07d5a9e6cecd65a502cfc2e56068c809fa371',
                'control identity')
        earlier = {(r['driver'], r['height']): r['fingerprint'] for r in json.loads(control.read_text())}
    results = []
    for driver in (('host',) if host else ('system', 'turnip')):
        for height in (720, 1080):
            samples, signatures = [], []
            for i in ([1, 2, 0] if host else range(-1, 9)):
                name = f'{height}/{i}' if host else f'{driver}-{height}-{i}'
                path = root / (name + '.csv')
                if not host:
                    meta = json.loads(path.with_suffix('.json').read_text())
                    require(meta['app'] == hashes[f'fg-{height}'] and meta['driver'] == driver
                            and meta['result'] == 0, 'target executable')
                err = path.with_suffix('.err')
                logs = err.read_text().splitlines()
                require(len(logs) == 2 and logs[0].startswith(f'driver={DRIVERS[driver][0]} '), 'diagnostics')
                match = re.fullmatch(r'saved=(\d+) ns=(\d+)', logs[1])
                require(match, 'teardown')
                with path.open() as data:
                    samples.append((list(csv.DictReader(data)), *map(int, match.groups())))
                signatures.append([digest(path), digest(err)])
            row = score(samples, driver, height)
            if not host:
                require(row['fingerprints'][:2] == earlier[driver, height], 'prior probe output')
            row['sha256'] = signatures
            results.append(row)
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host), indent=2))
