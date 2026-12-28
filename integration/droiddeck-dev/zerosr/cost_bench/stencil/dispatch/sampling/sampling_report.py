"""Check every phase and preserve the failed predecoded-color control."""
import argparse
import csv
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'gather'))
from gather_report import ARMS as NEGATIVE, DRIVERS, build, halo_report, host_match, negative, require, rw1

ARMS = {'box': ('duo', 'open', 'rgb', 'stream'), 'loop': ('duo', 'open', 'fixed', 'both'),
        'shade': ('duo', 'quad', 'axis', 'both')}


def cell(path, driver, height, study, kind='synthetic', mode=None):
    with path.open() as stream:
        rows = list(csv.DictReader(stream))
    refs = rw1(driver) if kind == 'rw1' else None
    arms = ARMS[study]
    if study == 'box':
        require(driver == 'host', 'failed control is software only')
        # The first pair must match exactly, while both later arms must
        # match each other, including every changed byte counter. Map to
        # the existing four-arm parser without changing order or values.
        aliases = dict(zip(arms, NEGATIVE, strict=True))
        remapped = [dict(row, arm=aliases[row['arm']]) for row in rows]
        result = negative(remapped, height, kind, refs)
    else:
        result = halo_report.score(rows, driver, height, kind, arms=arms, rw1=refs, periods=True)
    packed = mode in ('PACKED', 'TRANSFER')
    mask = ('05' if packed else '0b') if study == 'shade' else ('01' if packed else '03')
    lines = path.with_suffix('.err').read_text().splitlines()
    num, version = DRIVERS[driver]
    require(lines and lines[0].startswith(f'driver={num} ' + (f'version={version} ' if version else '')), 'driver')
    require(lines[1:] == [name + ' stages=' + mask for name in arms], 'shader or diagnostics')
    if driver != 'host':
        result['sha256'] = build.digest(path)
    elif kind == 'edge' and height in (173, 137):
        result['width'] = 811 if height == 173 else 1609
    else:
        host_match(rows, height, kind, mode, control='duo')
    if mode is not None:
        result['mode'] = mode
    return result


def analyze(root, study, host=True, basic=False):
    results = []
    if host:
        for h, small in ((720, 80), (1080, 67)):
            results.append(cell(root / f'{study}-audit-{h}.csv', 'host', h, study))
            results.append(cell(root / f'{study}-real-{h}.csv', 'host', h, study,
                                'real' if h == 720 else 'rw1'))
            if basic or study == 'box':
                continue
            for mode in ('DIRECT', 'COMPAT', 'PACKED', 'TRANSFER'):
                path = root / f'{study}-edge-{h}-GPU_{mode}.csv'
                results.append(cell(path, 'host', small, study, 'edge', mode))
            path = root / f'{study}-odd-{h}-GPU_DIRECT.csv'
            results.append(cell(path, 'host', 173 if h == 720 else 137, study, 'edge', 'DIRECT'))
    else:
        from sampling_probe import packet
        manifest = root / 'SHA256SUMS'
        require(not basic and build.digest(manifest) == packet(study), 'measured packet')
        hashes = dict(line.split()[::-1] for line in manifest.read_text().splitlines())
        for driver in ('system', 'turnip'):
            for h in (720, 1080):
                path = root / f'{driver}-fg-{h}.csv'
                meta = json.loads(path.with_suffix('.json').read_text())
                require(meta['result'] == 0 and meta['app'] == hashes[f'fg-{h}'] and
                        meta['driver'] == driver, 'application identity')
                results.append(cell(path, driver, h, study))
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('study', choices=ARMS)
    parser.add_argument('root', type=Path)
    parser.add_argument('--host', action='store_true')
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.study, args.host), indent=2))
