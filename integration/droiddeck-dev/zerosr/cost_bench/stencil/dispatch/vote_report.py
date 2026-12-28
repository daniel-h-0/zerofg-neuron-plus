"""Validate the shader sweep and paired whole-pixel replay against pre-existing frames."""
import argparse
import csv
import json
from pathlib import Path

from cache_report import DRIVERS, require, digest
import halo_report
from vote_probe import ARMS, PAIR, HERE, MANIFEST, HOLDOUT, verify


def rw1(driver):
    refs = HERE / 'whole-refs.json'
    require(digest(refs) == 'f076c5091bd55c57aba9a0cb2a7e55c7f5cc595ebf3ad1be9de4f31a2984b947', 'RW1 outputs')
    name = 'system' if driver == 'host' else driver
    control = json.loads(refs.read_text())[name]
    summaries = json.loads((HERE.parent / 'ink/device.json').read_text())
    require([r['sha256'] for r in summaries if r['driver'] == name and r['height'] == 1080] == [control['receipt']],
            'different independent recording')
    scenes = json.loads((HERE.parent / 'ink/clip-1080.json').read_text())['scenes']
    trials = []
    for label, source in scenes.items():
        for n, gap in ((2, 1), (4, 2), (3, 3)):
            trials.extend((label, source, t, n, gap) for t in range(0, 6, gap))
    for label in ('unknown_sequence', 'discontinuous'):
        trials.extend((label, next(iter(scenes.values())), t, 2, 1) for t in range(6))
    controls = {}
    for i, (label, source, t, n, gap) in enumerate(trials):
        for phase in range(1, n):
            original = control['checksums'][len(controls)]
            controls[i, phase] = (t // gap, t, n, label, str(source['frames'][t]),
                                  str(source['frames'][t + gap]), str(original))
    require(len(controls) == len(control['checksums']) == 69, 'phase count')
    return controls


def cell(path, driver, h, kind, arms, packed=False):
    with path.open() as stream:
        before = rw1(driver) if kind == 'rw1' else None
        result = halo_report.score(list(csv.DictReader(stream)), driver, h, kind, arms=arms, rw1=before)
    logs = path.with_suffix('.err').read_text().splitlines()
    num, version = DRIVERS[driver]
    require(logs and logs[0].startswith(f'driver={num} ' + (f'version={version} ' if version else '')), 'driver')
    stages = '05' if packed else '0b'
    require(logs[1:] == [f'{name} stages={stages}' for name in arms], 'Vulkan diagnostics or shader')
    if driver != 'host':
        result['sha256'] = digest(path)
    return result


def analyze(root, host=False, holdout=False):
    verify()
    expected = HOLDOUT if holdout else MANIFEST
    arms = PAIR if holdout else ARMS
    if host and not holdout:
        rows = [cell(root / f'vote-host-{h}.csv', 'host', h, 'synthetic', arms) for h in (720, 1080)]
        return rows + [cell(root / 'vote-real-720.csv', 'host', 720, 'real', arms)]
    if host:
        rows = []
        for h, key in ((720, 80), (1080, 67)):
            kind = 'real' if h == 720 else 'rw1'
            rows.append(cell(root / f'whole-host-{h}.csv', 'host', h, kind, arms))
            for mode in ('DIRECT', 'COMPAT', 'PACKED', 'TRANSFER'):
                name = root / f'whole-edge-{h}-GPU_{mode}.csv'
                result = cell(name, 'host', key, 'edge', arms, mode in ('PACKED', 'TRANSFER'))
                result.update(mode=mode, width=66 if key == 80 else 97)
                rows.append(result)
        return rows
    manifest = root / 'SHA256SUMS'
    require(digest(manifest) == expected, 'packet identity')
    hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
    rows = []
    for driver in ('system', 'turnip'):
        for h in (720, 1080):
            path = root / f'{driver}-fg-{h}.csv'
            meta = json.loads(path.with_suffix('.json').read_text())
            require(meta['result'] == 0 and meta['app'] == hashes[f'fg-{h}'] and
                    meta['driver'] == driver, 'application identity')
            kind = ('real' if h == 720 else 'rw1') if holdout else 'synthetic'
            rows.append(cell(path, driver, h, kind, arms))
    return rows


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    parser.add_argument('--holdout', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host, args.holdout), indent=2))
