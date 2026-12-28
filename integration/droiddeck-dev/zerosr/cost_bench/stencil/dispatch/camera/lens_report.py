"""Verify image identity and host-only vote equality, then compare complete pair costs."""
import argparse
import csv
import hashlib
import json
from pathlib import Path

from lens_probe import ARMS, HERE, PACKET, build, receipt, require
import halo_report
from vote_probe import ARMS as VOTE_ARMS, PAIR
from vote_report import DRIVERS


def historical_digest(rows, labels, control='whole'):
    # Validate all fields first in halo_report. Recreate the older reports'
    # labels and slot order exclusively for their original host checksums.
    digest = hashlib.sha256()
    for row in rows:
        if row['arm'] != control:
            continue
        for slot in range(len(labels)):
            label = halo_report.order(int(row['id']), int(row['round']), slot, labels)
            signed = dict(row, slot=str(slot), arm=label)
            digest.update((','.join(v for k, v in signed.items() if k != 'ms') + '\n').encode())
    return digest.hexdigest()


def audit(lines, height):
    require(len(lines) == 53, 'missing vote capture')
    full_count = 0
    for i, line in enumerate(lines):
        fields = line.split()
        require(fields[:3] == ['camera', str(i), '0'] and len(fields) == 7, 'capture order')
        full, winner, excluded, crc = map(int, fields[3:])
        require(full == int(i >= 15 or i % 3 == 0), 'unexpected fresh cut')
        require(excluded == (162 if height == 720 else 328) * full, 'overlap bound')
        require(0 <= winner < 2**32 and (not winner or (~winner & 1023) < 625), 'winner')
        require(0 <= crc < 2**32, 'score checksum')
        full_count += full
    return dict(winners=len(lines), full_sets=full_count, votes=625 * full_count,
                digest=hashlib.sha256(('\n'.join(lines) + '\n').encode()).hexdigest())


def host_match(rows, height, kind, mode, control='whole'):
    if kind == 'synthetic':
        prior = HERE.parent / 'vote-software.json'
        expected = '4cca1fe5902e581622bb8ccbab276a877ccfdb00afcd77662917ed87a9a006b4'
        labels = VOTE_ARMS
    else:
        prior = HERE.parent / 'whole-software.json'
        expected = 'f22e04046757091ff8674b11fa74dfe834585a89d5778cc305386f3c66c31db8'
        labels = PAIR
    require(build.digest(prior) == expected, 'invalid host reference')
    target = [r for r in json.loads(prior.read_text())
              if r['height'] == height and r['kind'] == kind and r.get('mode') == mode]
    require(len(target) == 1 and target[0]['digest_without_timings'] == historical_digest(rows, labels, control),
            'different historical output')


def cell(path, driver, height, kind, mode=None):
    with path.open() as stream:
        rows = list(csv.DictReader(stream))
    result = halo_report.score(rows, driver, height, kind, arms=ARMS, periods=True)
    logs = path.with_suffix('.err').read_text().splitlines()
    num, version = DRIVERS[driver]
    require(logs and logs[0].startswith(f'driver={num} ' + (f'version={version} ' if version else '')), 'driver')
    if driver == 'host' and kind == 'synthetic':
        result['audit'] = audit(logs[1:-len(ARMS)], height)
        logs = logs[:1] + logs[-len(ARMS):]
    require(logs[1:] == [f'{name} stages=01' for name in ARMS], 'Vulkan diagnostics or shader')
    if driver == 'host':
        host_match(rows, height, kind, mode)
    else:
        result['sha256'] = build.digest(path)
    if mode is not None:
        result.update(mode=mode, width=66 if height == 80 else 97)
    return result


def analyze(root, host=False):
    receipt()
    result = []
    if host:
        for h, key in ((720, 80), (1080, 67)):
            result.append(cell(root / f'lens-audit-{h}.csv', 'host', h, 'synthetic'))
            for mode in ('DIRECT', 'COMPAT', 'PACKED', 'TRANSFER'):
                name = root / f'lens-edge-{h}-GPU_{mode}.csv'
                result.append(cell(name, 'host', key, 'edge', mode))
    else:
        manifest = root / 'SHA256SUMS'
        require(build.digest(manifest) == PACKET, 'packet identity')
        hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
        for driver in ('system', 'turnip'):
            for h in (720, 1080):
                path = root / f'{driver}-fg-{h}.csv'
                meta = json.loads(path.with_suffix('.json').read_text())
                require(meta['result'] == 0 and meta['app'] == hashes[f'fg-{h}'] and
                        meta['driver'] == driver, 'application identity')
                result.append(cell(path, driver, h, 'synthetic'))
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host), indent=2))
