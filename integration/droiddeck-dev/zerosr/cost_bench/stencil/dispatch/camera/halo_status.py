"""Compare the original halo timing control to deliberately enabled dispatches."""
import argparse
import csv
import hashlib
import json
from pathlib import Path

from scope_report import HERE, build, halo_report, parse, require

HISTORICAL = '775b606b0cb2c840b08ce3b44d49e0ae70b072e6dfd00ff05d422da80c1acab6'


def split(schedule, factor, enabled):
    phases = [phase for phase, stage, *_ in schedule if stage == 13]
    require(phases == (list(range(1, factor)) if enabled else []), 'unexpected halo dispatch')
    return tuple(entry for entry in schedule if entry[1] != 13), len(phases)


def cell(root, original):
    h, kind = original['height'], original['kind']
    suffix = {67: 1080, 80: 720}.get(h, h)
    key = 'real' if kind == 'real' else str(suffix)
    if 'mode' in original:
        key += '-GPU_' + original['mode']
    result = dict(kind=kind, height=h, route=original.get('mode', 'DIRECT'))
    shapes, crc = {}, {}
    for enabled, label in enumerate(('normal', 'enabled')):
        path = root / f'halo-{label}-{key}.csv'
        with path.open() as handle:
            rows = list(csv.DictReader(handle))
        entry = halo_report.score(rows, 'host', h, kind)
        lines = path.with_suffix('.err').read_text().splitlines()
        require(lines[0].startswith('driver=13 ') and lines[-4:] ==
                [name + ' stages=01' for name in halo_report.ARMS], 'Vulkan diagnostics or module')
        unique = entry['phases']
        if not enabled:
            require(entry['digest_without_timings'] == original['digest_without_timings'],
                    'historical reference')
        outputs = {(row['id'], row['phase']): row['ref'] for row in rows}
        require(len(outputs) == unique, 'phase count')
        if enabled:
            require(crc.keys() == outputs.keys(), 'different output schedule')
            result['different_phases'] = sum(crc[k] != v for k, v in outputs.items())
        else:
            crc = outputs
            result['phases'] = unique
        pairs = (row for row in rows if row['phase'] == '1')
        digest = hashlib.sha256()
        total = 0
        for line, row in zip(lines[1:-4], pairs, strict=True):
            _, schedule, _ = parse(line, row)
            shape, count = split(schedule, int(row['factor']), enabled)
            require(shapes.setdefault(row['id'], shape) == shape, 'dispatch drift')
            total += count
            digest.update((repr(schedule) + '\n').encode())
        require(total == enabled * len(rows), 'incomplete halo coverage')
        result[label] = dict(dispatches=total, all_arm_phases=len(rows),
                             schedule_sha256=digest.hexdigest(), output_sha256=entry['digest_without_timings'])
    return result


def analyze(root):
    controls = HERE.parent / 'halo-software.json'
    require(build.digest(controls) == HISTORICAL, 'changed software receipt')
    return [cell(root, entry) for entry in json.loads(controls.read_text())]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    print(json.dumps(analyze(parser.parse_args().root), indent=2))
