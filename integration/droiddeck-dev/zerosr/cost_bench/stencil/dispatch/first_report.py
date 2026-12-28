"""Score paired creation costs without treating a delay moved into setup as a gain."""
import argparse
import csv
import json
import math
from pathlib import Path
from statistics import median

import cache_report as cache


def scene(rows, driver, h, joined=True, packed=False, pure_transfer=False, crop=False):
    require = cache.require
    expected, version = cache.DRIVERS[driver]
    rounds = 1 if driver == 'host' else 6
    require(len(rows) == rounds * 4, 'required fresh engine starts')
    trials = {}
    anchors = {}
    setup = {}
    for i, record in enumerate(rows):
        r = {k: float(v) if k.endswith('_ms') else int(v) for k, v in record.items()}
        require(all(math.isfinite(v) and v >= 0 for v in r.values()), 'timestamp or count')
        require((r['driver'], r['height']) == (expected, h) and (version is None or version == r['version']),
                'driver or size')
        pair, rank = divmod(i, 2)
        index, reverse = divmod(pair, 2)
        first = (index + reverse) % 2
        arm = first ^ rank
        require([r[k] for k in ('round', 'transfer_first', 'trial_first', 'arm')] ==
                [index, reverse, first, arm], 'order')
        require(0 < r['setup_compile_ns'] <= r['setup_ns'], 'initial compilation')
        require(setup.setdefault(arm, r['setup_n']) == r['setup_n'], 'unstable pipeline count')
        used = set()
        # The initial middle and cleanup use packed storage in the control.
        # The variant chooses RGBA8 only for the eligible direct format.
        prepared = 'direct' if arm and joined and not packed else 'packed'
        for j in range(4):
            prefix = f'step{j}_'
            transfer = pure_transfer or (j < 2) == bool(reverse)
            path = 'packed' if transfer or packed else 'direct'
            key = (path, j % 2)
            want = 0 if key in used else int(j % 2 == 1) + 2 * int(j % 2 == 0 and path != prepared)
            used.add(key)
            require(r[prefix + 'n'] == want, 'late pipeline count')
            require(r[prefix + 'ms'] > 0 and 0 <= r[prefix + 'compile_ns'] <= r[prefix + 'ns'], 'step time')
            require(bool(r[prefix + 'compile_ns']) == bool(want), 'compilation accounting')
            n = 1 if j % 2 == 0 else 3
            expected_calls = (8 * n + 2 if joined else (32 if h == 720 else 36) * n) + 4 * int(crop)
            require(r[prefix + 'calls'] == expected_calls, 'descriptor route')
            crc = r[prefix + 'crc']
            require(anchors.setdefault((reverse, j), crc) == crc, 'output fingerprint')
        r['through_middle_ns'] = r['setup_ns'] + r['step0_ns']
        r['through_phases_ns'] = r['through_middle_ns'] + r['step1_ns']
        r['through_switch_ns'] = r['through_phases_ns'] + r['step2_ns'] + r['step3_ns']
        trials[reverse, index, arm] = r
    require(setup[0] - setup[1] == int(joined and not crop), 'expected crop only for packed input')
    result = dict(driver=driver, height=h, rounds=rounds, setup=[setup[0], setup[1]])
    for reverse in (0, 1):
        rows = [(trials[reverse, i, 0], trials[reverse, i, 1]) for i in range(rounds)]
        report = {}
        for name in ('setup', 'step0', 'step1', 'step2', 'step3', 'through_middle', 'through_phases',
                     'through_switch'):
            k = name + '_ns'
            delta = [(b[k] - a[k]) / 1e6 for a, b in rows]
            data = dict(paired_ms=round(median(delta), 6), faster=sum(dt < 0 for dt in delta))
            for arm in (0, 1):
                data[('control', 'candidate')[arm]] = round(median(pair[arm][k] for pair in rows) / 1e6, 6)
            if rounds > 1:
                data['by_order'] = [round(median(delta[off::2]), 6) for off in (reverse, 1-reverse)]
            report[name] = data
        result[('direct', 'transfer')[reverse]] = report
    return result


def analyze(root, host):
    if not host:
        manifest = root / 'SHA256SUMS'
        cache.require(cache.digest(manifest) == cache.MANIFEST, 'unexpected packet')
        hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    result = []
    for driver in (('host',) if host else ('system', 'turnip')):
        for h in (720, 1080):
            path = root / f'{driver}-step-{h}.csv'
            if not host:
                meta = json.loads(path.with_suffix('.json').read_text())
                cache.require(meta['app'] == hashes[f'step-{h}'] and meta['result'] == 0
                              and meta['driver'] == driver, 'target executable')
            with path.open() as f:
                report = scene(list(csv.DictReader(f)), driver, h)
            report['sha256'] = cache.digest(path)
            result.append(report)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host), indent=2))
