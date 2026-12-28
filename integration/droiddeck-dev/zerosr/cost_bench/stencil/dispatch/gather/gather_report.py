"""Validate the rejected integer tile separately from the grouped gather control."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path

from gather_probe import ARMS, build, receipt, require
from strike_report import DRIVERS, halo_report, host_match, rw1
from halo_report import scores


def negative(rows, height, kind, refs):
    """Keep all differences, and enforce agreement between the two affected arms."""
    controls, times = [], {}
    fingerprint = hashlib.sha256()
    changed = high = maximum = phases = 0
    for i in range(0, len(rows), 4):
        chunk = rows[i:i + 4]
        require(len(chunk) == 4, 'missing comparison')
        by_name = {row['arm']: row for row in chunk}
        require(set(by_name) == set(ARMS), 'missing arm')
        base = by_name['duo']
        controls.append(dict(base, slot='0'))
        for slot, row in enumerate(chunk):
            require(list(row) == scores.FIELDS['shaders'] and all(row.values()), 'fields')
            require(all(row[k] == base[k] for k in list(base)[:9] + ['crcA', 'crcB', 'ref']), 'control input')
            name = halo_report.order(int(row['id']), int(row['round']), slot, ARMS)
            require(row['arm'] == name and int(row['slot']) == slot, 'order')
            target = by_name['tile'] if name == 'pair' else base if name == 'late' else row
            require(all(row[k] == target[k] for k in ('result', 'changed', 'high', 'maximum')), 'unrelated change')
            crc, n, m, v = (int(row[k]) for k in ('result', 'changed', 'maximum', 'high'))
            require(0 <= crc < 2**32 and 0 <= v <= n and 0 <= m <= 255 and bool(n) == bool(m),
                    'difference counters')
            ms = float(row['ms'])
            require(math.isfinite(ms) and ms > 0 and
                    times.setdefault((row['id'], row['round'], name), ms) == ms, 'timestamp')
            if name == 'tile':
                changed += n
                high += v
                maximum = max(maximum, m)
                phases += int(n > 0)
            fingerprint.update((','.join(v for k, v in row.items() if k != 'ms') + '\n').encode())
    result = halo_report.score(controls, 'host', height, kind, arms=('duo',), rw1=refs)
    result.update(changed_phases=phases, changed_pixels=changed, maximum_byte=maximum, high=high,
                  all_arms=fingerprint.hexdigest())
    return result


def cell(path, driver, height, kind='synthetic', mode=None, *, integer=False):
    with path.open() as stream:
        rows = list(csv.DictReader(stream))
    refs = rw1(driver) if kind == 'rw1' else None
    require(driver == 'host' or not integer, 'integer control is host only')
    if integer:
        result = negative(rows, height, kind, refs)
    else:
        result = halo_report.score(rows, driver, height, kind, arms=ARMS, rw1=refs, periods=True)
    mask = '05' if mode in ('PACKED', 'TRANSFER') else '0b'
    lines = path.with_suffix('.err').read_text().splitlines()
    num, version = DRIVERS[driver]
    require(lines and lines[0].startswith(f'driver={num} ' + (f'version={version} ' if version else '')), 'driver')
    require(lines[1:] == [name + ' stages=' + mask for name in ARMS], 'shader or diagnostics')
    if driver != 'host':
        result['sha256'] = build.digest(path)
    elif kind == 'edge' and height in (173, 137):
        result['width'] = 811 if height == 173 else 1609
    else:
        host_match(rows, height, kind, mode, control='duo')
    if mode is not None:
        result['mode'] = mode
    return result


def analyze(root, host=False, integer=False):
    receipt(integer)
    result = []
    if host:
        prefix = 'tile' if integer else 'safe'
        for h, key in ((720, 80), (1080, 67)):
            result.append(cell(root / f'{prefix}-audit-{h}.csv', 'host', h, integer=integer))
            result.append(cell(root / f'{prefix}-real-{h}.csv', 'host', h,
                               'real' if h == 720 else 'rw1', integer=integer))
            for mode in ('DIRECT', 'COMPAT', 'PACKED', 'TRANSFER'):
                name = root / f'{prefix}-edge-{h}-GPU_{mode}.csv'
                result.append(cell(name, 'host', key, 'edge', mode, integer=integer))
            if not integer:
                result.append(cell(root / f'safe-odd-{h}-GPU_DIRECT.csv', 'host', 173 if h == 720 else 137,
                                   'edge', 'DIRECT'))
    else:
        from gather_probe import PACKET
        manifest = root / 'SHA256SUMS'
        require(not integer and build.digest(manifest) == PACKET, 'packet identity')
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
    parser.add_argument('--integer', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.host, args.integer), indent=2))
