"""Require every patch vector and output phase before comparing complete pair costs."""
import argparse
import csv
import hashlib
import json
from pathlib import Path

from strike_probe import ARMS, PACKET, build, receipt, require
from lens_report import host_match
from vote_report import DRIVERS, rw1
import halo_report


def audit(lines, rows, height):
    levels, vectors = {80: (2, 176), 67: (2, 240), 720: (4, 9176), 1080: (4, 5102)}[height]
    pairs = [r for r in rows if r['slot'] == '0' and r['phase'] == '1']
    require(len(lines) == len(pairs) and len(lines) > 0, 'missing patch capture')
    for row, line in zip(pairs, lines, strict=True):
        fields = line.split()
        require(len(fields) == 9 and fields[:3] == ['patch', row['id'], row['round']], 'patch order')
        n, count, crc, *changed = map(int, fields[3:])
        require(n == levels and count == vectors and 0 <= crc < 2**32, 'vector count or checksum')
        require(not any(changed), 'different patch vectors')
    return dict(pairs=len(lines), levels=levels, vectors=len(lines) * vectors,
                digest=hashlib.sha256(('\n'.join(lines) + '\n').encode()).hexdigest())


def cell(path, driver, height, kind='synthetic', mode=None):
    with path.open() as stream:
        rows = list(csv.DictReader(stream))
    refs = rw1(driver) if kind == 'rw1' else None
    result = halo_report.score(rows, driver, height, kind, arms=ARMS, rw1=refs, periods=True)
    logs = path.with_suffix('.err').read_text().splitlines()
    num, version = DRIVERS[driver]
    require(logs and logs[0].startswith(f'driver={num} ' + (f'version={version} ' if version else '')), 'driver')
    mask = '00' if mode == 'COMPAT' else '01'
    require(logs[-len(ARMS):] == [f'{name} stages={mask}' for name in ARMS], 'shader selection')
    lines = logs[1:-len(ARMS)]
    if driver == 'host':
        result['audit'] = audit(lines, rows, height)
        host_match(rows, height, kind, mode, control='duo')
    else:
        require(not lines, 'unexpected diagnostics or capture')
        result['sha256'] = build.digest(path)
    if mode is not None:
        result.update(mode=mode, width=66 if height == 80 else 97)
    return result


def analyze(root, host=False):
    receipt()
    result = []
    if host:
        for h, key in ((720, 80), (1080, 67)):
            result.append(cell(root / f'strike-audit-{h}.csv', 'host', h))
            result.append(cell(root / f'strike-real-{h}.csv', 'host', h, 'real' if h == 720 else 'rw1'))
            for mode in ('DIRECT', 'COMPAT', 'PACKED', 'TRANSFER'):
                name = root / f'strike-edge-{h}-GPU_{mode}.csv'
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
                result.append(cell(path, driver, h))
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host), indent=2))
