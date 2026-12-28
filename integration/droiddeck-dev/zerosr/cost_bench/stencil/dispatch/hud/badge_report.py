"""Verify all routes and compare GPU pair costs with Whole across four passes."""
import argparse
import csv
import hashlib
import json
from pathlib import Path

from badge_probe import ARMS, HERE, PACKET, build, receipt, require
import halo_report
from vote_report import DRIVERS, rw1


def historical_digest(rows):
    # The original two arms had equal checksums. Recover that report's
    # canonical field order only for its previously pinned digest. Validate
    # this test's actual four arms and their slots first, in halo_report.
    digest = hashlib.sha256()
    for row in rows:
        if row['arm'] != 'whole':
            continue
        for slot in range(2):
            label = halo_report.order(int(row['id']), int(row['round']), slot, ('joined', 'whole'))
            signed = dict(row, slot=str(slot), arm=label)
            digest.update((','.join(v for k, v in signed.items() if k != 'ms') + '\n').encode())
    return digest.hexdigest()


def cell(path, driver, height, kind, mode=None):
    with path.open() as stream:
        rows = list(csv.DictReader(stream))
    refs = rw1(driver) if kind == 'rw1' else None
    result = halo_report.score(rows, driver, height, kind, arms=ARMS, rw1=refs, periods=True)
    logs = path.with_suffix('.err').read_text().splitlines()
    num, version = DRIVERS[driver]
    expect = '15' if mode in ('PACKED', 'TRANSFER') else '3b'
    require(logs and logs[0].startswith(f'driver={num} ' + (f'version={version} ' if version else '')), 'driver')
    require(logs[1:] == [f'{name} stages={expect}' for name in ARMS], 'Vulkan diagnostics or shader')
    if driver == 'host':
        prior = HERE.parent / 'whole-software.json'
        require(build.digest(prior) == 'f22e04046757091ff8674b11fa74dfe834585a89d5778cc305386f3c66c31db8',
                'invalid host reference')
        target = [r for r in json.loads(prior.read_text()) if r['height'] == height and r.get('mode') == mode]
        require(len(target) == 1 and target[0]['digest_without_timings'] == historical_digest(rows),
                'different historical output')
    else:
        result['sha256'] = build.digest(path)
    if mode is not None:
        result.update(mode=mode, width=66 if height == 80 else 97)
    return result


def analyze(root, host=False):
    receipt()
    result = []
    if host:
        for h, key, kind in ((720, 80, 'real'), (1080, 67, 'rw1')):
            result.append(cell(root / f'badge-host-{h}.csv', 'host', h, kind))
            for mode in ('DIRECT', 'COMPAT', 'PACKED', 'TRANSFER'):
                name = root / f'badge-edge-{h}-GPU_{mode}.csv'
                result.append(cell(name, 'host', key, 'edge', mode))
    else:
        manifest = root / 'SHA256SUMS'
        require(build.digest(manifest) == PACKET, 'packet identity')
        hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
        for driver in ('system', 'turnip'):
            for h, kind in ((720, 'real'), (1080, 'rw1')):
                path = root / f'{driver}-fg-{h}.csv'
                meta = json.loads(path.with_suffix('.json').read_text())
                require(meta['result'] == 0 and meta['app'] == hashes[f'fg-{h}'] and
                        meta['driver'] == driver, 'application identity')
                result.append(cell(path, driver, h, kind))
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host), indent=2))
