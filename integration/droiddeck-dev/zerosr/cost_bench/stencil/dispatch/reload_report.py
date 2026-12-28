"""Score fresh-process restores, balancing the first renderer and first recording separately."""
import argparse
import csv
import json
import math
from pathlib import Path
import re
from statistics import median

from cache_report import DRIVERS, digest, require

MANIFEST = '5bb6948cd16805dfc09b537979e8139f5c1bc3bd739e83abaf8dbd0af331475b'


def metrics(values):
    """Preserve arm-first order alongside paired medians. Negative favors the cache policy."""
    diffs = [b - a for _, a, b in values]
    result = dict(count=len(values), off=round(median(a for _, a, _ in values), 6),
                  system=round(median(b for _, _, b in values), 6), faster=sum(d < 0 for d in diffs),
                  paired_ms=round(median(diffs), 6))
    for arm, key in enumerate(('off_first_ms', 'system_first_ms')):
        group = [b - a for first, a, b in values if first == arm]
        if group:
            result[key] = round(median(group), 6)
    return result


def score(processes, driver, height):
    host = driver == 'host'
    selected = driver != 'turnip'
    identifier, version = DRIVERS[driver]
    copies, steady = (2, 3) if host else (4, 12)
    require(len(processes) == copies + 1, 'process count')
    pids, anchors, sizes = set(), {}, []
    setup, combined, records = [], [], [[], []]
    gpu, cpu = {k: [] for k in (2, 3, 4)}, {k: [] for k in (2, 3, 4)}
    report = dict(driver=driver, height=height)
    for index, (rows, saved) in enumerate(processes, start=-1):
        seed = index == -1
        require((56 <= saved <= 4194304 + 24) if selected else saved == 0, 'cache file bounds')
        require(len(rows) == (4 if seed else 4 + 2 * steady), 'frame count')
        pid = int(rows[0]['pid'])
        require(pid > 0 and pid not in pids, 'fresh process')
        pids.add(pid)
        order = 0 if seed else index % 2
        times = [None, None]
        totals = [0, 0]
        for i in range(len(rows) // 2):
            group = {}
            first = order ^ (i % 2)
            factor = (2 if i == 0 else 4) if i < 2 else 2 + (i - 2) % 3
            for rank, raw in enumerate(rows[2*i:2*i+2]):
                arm = first ^ rank
                r = {key: (float(v) if key == 'gpu_ms' else int(v)) for key, v in raw.items()}
                require(r['pid'] == pid and r['height'] == height and r['driver'] == identifier and
                        (version is None or r['version'] == version), 'driver or process')
                require([r[k] for k in ('round', 'frame', 'factor', 'rank', 'arm')] ==
                        [index, i, factor, rank, arm], 'order')
                require(r['before'] == (0 if seed else sizes[-1]) and
                        r['loaded'] == int(selected and not seed), 'persistence')
                require(r['setup_n'] == 14 and r['setup_ns'] > 0 and r['record_ns'] > 0 and
                        math.isfinite(r['gpu_ms']) and r['gpu_ms'] > 0, 'timing or pipeline count')
                require(r['compile_n'] == (2, 1, 0)[min(i, 2)] and
                        r['cached'] == (r['compile_n'] if selected and arm else 0), 'late creation')
                if i == 0:
                    times[arm] = r['setup_ns'] / 1e6
                require(times[arm] == r['setup_ns'] / 1e6, 'changed setup time')
                require(anchors.setdefault(i, r['crc']) == r['crc'], 'output')
                if i < 2:
                    totals[arm] += r['record_ns'] / 1e6
                group[arm] = r
            call = (first, group[0]['record_ns'] / 1e6, group[1]['record_ns'] / 1e6)
            if i >= 2:
                cpu[factor].append(call)
                gpu[factor].append((first, group[0]['gpu_ms'], group[1]['gpu_ms']))
            elif not seed:
                records[i].append(call)
        sizes.append(saved)
        trial = (order, times[0] + totals[0], times[1] + totals[1])
        if seed:
            report['empty_ms'] = metrics([trial])
        else:
            setup.append((order, *times))
            combined.append(trial)
    report.update(file_bytes=sizes, reload_ms=metrics(combined), setup_ms=metrics(setup),
                  first_x2_ms=metrics(records[0]), first_x4_ms=metrics(records[1]),
                  steady_gpu_ms={k: metrics(v) for k, v in gpu.items()},
                  steady_record_ms={k: metrics(v) for k, v in cpu.items()})
    return report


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
            captures, signatures = [], []
            for i in range(-1, 2 if host else 4):
                name = f'{height}/{i}' if host else f'{driver}-{height}-{i}'
                path = root / (name + '.csv')
                if not host:
                    meta = json.loads(path.with_suffix('.json').read_text())
                    require(meta['app'] == hashes[f'fg-{height}'] and meta['driver'] == driver
                            and meta['result'] == 0, 'target program')
                stderr = path.with_suffix('.err').read_text().splitlines()
                require(len(stderr) == 2 and stderr[0].startswith(f'driver={DRIVERS[driver][0]} ') and
                        re.fullmatch(r'saved=[0-9]+', stderr[1]), 'driver or validation output')
                with path.open() as data:
                    captures.append((list(csv.DictReader(data)), int(stderr[1][6:])))
                signatures.append([digest(path), digest(path.with_suffix('.err'))])
            row = score(captures, driver, height)
            if not host:
                require([int(r['crc']) for r in captures[0][0][::2]] == earlier[driver, height],
                        'changed initial output against the previous probe')
            row['sha256'] = signatures
            results.append(row)
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host), indent=2))
